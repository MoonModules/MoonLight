/// Host video file decoder: spawns ffmpeg to decode MP4/WebM/MKV/MOV/AVI/MJPEG to raw RGB24 frames,
/// matching MoonLight's no-SDK rule (same subprocess pattern as encoderStart in platform_host.cpp).
#include "platform/platform_fs.h"
#include "platform/platform_video.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace mm::platform {

namespace {

std::atomic<uint8_t> g_testMode{static_cast<uint8_t>(VideoFileTestMode::Off)};
std::atomic<bool> g_testJpegFill{false};
std::atomic<uint8_t> g_testJpegR{0};
std::atomic<uint8_t> g_testJpegG{0};
std::atomic<uint8_t> g_testJpegB{0};
thread_local const char* g_lastError = nullptr;

struct HostVideoImpl {
#ifdef _WIN32
    HANDLE process = nullptr;
    HANDLE stdoutRd = nullptr;
#else
    pid_t pid = -1;
    int stdoutFd = -1;
#endif
};

// Mirror platform_host.cpp's toFsPath() so MoonLight API paths resolve identically and never escape fsRootPath().
bool resolveApiPath(const char* apiPath, std::string& out) {
    if (!apiPath || !apiPath[0]) return false;
    const char* rootStr = fsRootPath();
    if (!rootStr || !rootStr[0]) return false;
    const char* p = apiPath;
    while (*p == '/') p++;
    if (!sdCardMounted() && isSdPath(p)) return false;
    const std::filesystem::path rootNormal = std::filesystem::path(rootStr).lexically_normal();
    const std::filesystem::path candidate = (rootNormal / p).lexically_normal();
    auto [r, c] = std::mismatch(rootNormal.begin(), rootNormal.end(), candidate.begin(), candidate.end());
    if (r != rootNormal.end()) return false;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(candidate, ec)) return false;
    out = candidate.string();
    return true;
}

#ifndef _WIN32
void setCloexec(int fd) {
    if (fd >= 0) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
}

bool binaryOnPath(const char* name) {
    const char* pathEnv = std::getenv("PATH");
    if (!pathEnv) return false;
    const char* cur = pathEnv;
    while (*cur) {
        const char* colon = std::strchr(cur, ':');
        const size_t dirLen = colon ? static_cast<size_t>(colon - cur) : std::strlen(cur);
        std::string full(cur, dirLen);
        if (!full.empty() && full.back() != '/') full.push_back('/');
        full += name;
        if (::access(full.c_str(), X_OK) == 0) return true;
        if (!colon) break;
        cur = colon + 1;
    }
    return false;
}

uint8_t parseRationalFps(const char* text) {
    if (!text) return 0;
    while (*text && !std::isdigit(static_cast<unsigned char>(*text))) text++;
    if (!*text) return 0;
    char* end = nullptr;
    const unsigned long num = std::strtoul(text, &end, 10);
    const unsigned long den = (end && *end == '/') ? std::strtoul(end + 1, nullptr, 10) : 1u;
    if (num == 0 || den == 0) return 0;
    const unsigned long fps = (num + den / 2u) / den;
    return static_cast<uint8_t>(std::clamp<unsigned long>(fps, 1u, 60u));
}

bool writeAllFd(int fd, const uint8_t* src, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        const ssize_t n = ::write(fd, src + sent, len - sent);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

size_t readExactFd(int fd, uint8_t* dst, size_t len, bool& ioError) {
    size_t got = 0;
    while (got < len) {
        const ssize_t n = ::read(fd, dst + got, len - got);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { ioError = true; return got; }
        if (n == 0) return got;
        got += static_cast<size_t>(n);
    }
    return got;
}

uint8_t probeFpsPosix(const std::string& osPath) {
    int fds[2];
    if (::pipe(fds) != 0) return 25;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclose(&fa, fds[0]);
    posix_spawn_file_actions_addclose(&fa, fds[1]);

    const char* argv[] = {
        "ffprobe", "-v", "error", "-select_streams", "v:0",
        "-show_entries", "stream=avg_frame_rate,r_frame_rate",
        "-of", "default=noprint_wrappers=1:nokey=1",
        osPath.c_str(), nullptr
    };
    pid_t pid = -1;
    const int rc = ::posix_spawnp(&pid, "ffprobe", &fa, nullptr, const_cast<char* const*>(argv), environ);
    posix_spawn_file_actions_destroy(&fa);
    ::close(fds[1]);
    if (rc != 0) {
        ::close(fds[0]);
        return 25;
    }
    char out[128] = {};
    bool ioErr = false;
    readExactFd(fds[0], reinterpret_cast<uint8_t*>(out), sizeof(out) - 1, ioErr);
    ::close(fds[0]);
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    const uint8_t fps = parseRationalFps(out);
    return fps > 0 ? fps : 25;
}

bool spawnFfmpegPosix(HostVideoImpl& impl, const std::string& osPath, uint16_t w, uint16_t h, uint8_t fps) {
    int fds[2];
    if (::pipe(fds) != 0) return false;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclose(&fa, fds[0]);
    posix_spawn_file_actions_addclose(&fa, fds[1]);

    char scaleArg[64], fpsArg[16];
    std::snprintf(scaleArg, sizeof(scaleArg), "scale=%u:%u:flags=area",
                  static_cast<unsigned>(w), static_cast<unsigned>(h));
    std::snprintf(fpsArg, sizeof(fpsArg), "%u", static_cast<unsigned>(fps));

    const char* argv[] = {
        "ffmpeg", "-hide_banner", "-loglevel", "error",
        "-i", osPath.c_str(),
        "-an", "-sn", "-dn",
        "-r", fpsArg,
        "-vf", scaleArg,
        "-pix_fmt", "rgb24",
        "-f", "rawvideo", "-", nullptr
    };
    pid_t pid = -1;
    const int rc = ::posix_spawnp(&pid, "ffmpeg", &fa, nullptr, const_cast<char* const*>(argv), environ);
    posix_spawn_file_actions_destroy(&fa);
    ::close(fds[1]);
    if (rc != 0) {
        ::close(fds[0]);
        return false;
    }
    ::signal(SIGPIPE, SIG_IGN);
    setCloexec(fds[0]);
    impl.pid = pid;
    impl.stdoutFd = fds[0];
    return true;
}

bool decodeJpegWithFfmpegPosix(const uint8_t* jpeg, size_t jpegLen,
                               uint8_t* dst, uint16_t w, uint16_t h) {
    int inPipe[2], outPipe[2];
    if (::pipe(inPipe) != 0) return false;
    if (::pipe(outPipe) != 0) { ::close(inPipe[0]); ::close(inPipe[1]); return false; }

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, inPipe[0], 0);
    posix_spawn_file_actions_adddup2(&fa, outPipe[1], 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclose(&fa, inPipe[0]);
    posix_spawn_file_actions_addclose(&fa, inPipe[1]);
    posix_spawn_file_actions_addclose(&fa, outPipe[0]);
    posix_spawn_file_actions_addclose(&fa, outPipe[1]);

    char scaleArg[64];
    std::snprintf(scaleArg, sizeof(scaleArg), "scale=%u:%u:flags=area",
                  static_cast<unsigned>(w), static_cast<unsigned>(h));
    const char* argv[] = {
        "ffmpeg", "-hide_banner", "-loglevel", "error",
        "-f", "mjpeg", "-i", "pipe:0",
        "-frames:v", "1", "-vf", scaleArg,
        "-pix_fmt", "rgb24", "-f", "rawvideo", "pipe:1", nullptr
    };
    pid_t pid = -1;
    const int rc = ::posix_spawnp(&pid, "ffmpeg", &fa, nullptr, const_cast<char* const*>(argv), environ);
    posix_spawn_file_actions_destroy(&fa);
    ::close(inPipe[0]);
    ::close(outPipe[1]);
    if (rc != 0) {
        ::close(inPipe[1]);
        ::close(outPipe[0]);
        return false;
    }
    ::signal(SIGPIPE, SIG_IGN);
    writeAllFd(inPipe[1], jpeg, jpegLen);
    ::close(inPipe[1]);

    const size_t want = static_cast<size_t>(w) * h * 3u;
    bool ioErr = false;
    const size_t got = readExactFd(outPipe[0], dst, want, ioErr);
    ::close(outPipe[0]);
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return !ioErr && got == want;
}
#else
bool binaryOnPath(const char* name) {
    char buf[MAX_PATH];
    return SearchPathA(nullptr, name, ".exe", MAX_PATH, buf, nullptr) != 0;
}

bool spawnFfmpegWin(HostVideoImpl& impl, const std::string& osPath, uint16_t w, uint16_t h, uint8_t fps) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    std::string cmd = "ffmpeg -hide_banner -loglevel error -i \"" + osPath + "\" -an -sn -dn -r "
        + std::to_string(fps) + " -vf scale=" + std::to_string(w) + ":" + std::to_string(h)
        + ":flags=area -pix_fmt rgb24 -f rawvideo -";

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{};
    std::vector<char> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back('\0');
    const BOOL ok = CreateProcessA(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        return false;
    }
    CloseHandle(pi.hThread);
    impl.process = pi.hProcess;
    impl.stdoutRd = rd;
    return true;
}
#endif

bool validJpegHeader(const uint8_t* jpeg, size_t jpegLen, const uint8_t* dst, uint16_t maxW, uint16_t maxH) {
    return jpeg && jpegLen >= 4 && jpeg[0] == 0xFF && jpeg[1] == 0xD8 && dst && maxW > 0 && maxH > 0;
}

void fillTestJpeg(uint8_t* dst, uint16_t w, uint16_t h) {
    const uint8_t r = g_testJpegR.load(std::memory_order_relaxed);
    const uint8_t g = g_testJpegG.load(std::memory_order_relaxed);
    const uint8_t b = g_testJpegB.load(std::memory_order_relaxed);
    const size_t pixels = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < pixels; i++) {
        dst[i * 3u + 0u] = r;
        dst[i * 3u + 1u] = g;
        dst[i * 3u + 2u] = b;
    }
}

}  // namespace

void setTestVideoFileMode(VideoFileTestMode mode) {
    g_testMode.store(static_cast<uint8_t>(mode), std::memory_order_relaxed);
}

void setTestJpegDecodeFill(bool enable, uint8_t r, uint8_t g, uint8_t b) {
    g_testJpegR.store(r, std::memory_order_relaxed);
    g_testJpegG.store(g, std::memory_order_relaxed);
    g_testJpegB.store(b, std::memory_order_relaxed);
    g_testJpegFill.store(enable, std::memory_order_release);
}

bool videoFileDecoderAvailable() {
    if (static_cast<VideoFileTestMode>(g_testMode.load(std::memory_order_relaxed)) == VideoFileTestMode::ForceMissing) {
        return false;
    }
    return binaryOnPath("ffmpeg");
}

const char* videoFileLastError() {
    return g_lastError;
}

bool videoFileOpen(VideoFileHandle& h, const char* apiPath, uint16_t width, uint16_t height, uint8_t& outFps) {
    videoFileClose(h);
    g_lastError = nullptr;
    if (!videoFileDecoderAvailable()) {
        g_lastError = "ffmpeg not found on PATH";
        return false;
    }
    if (width == 0 || height == 0) {
        g_lastError = "invalid video dimensions";
        return false;
    }
    std::string osPath;
    if (!resolveApiPath(apiPath, osPath)) {
        g_lastError = "video file not found";
        return false;
    }

    auto* impl = new HostVideoImpl();
#ifdef _WIN32
    outFps = 25;
    if (!spawnFfmpegWin(*impl, osPath, width, height, outFps)) {
        delete impl;
        g_lastError = "failed to launch ffmpeg";
        return false;
    }
#else
    outFps = probeFpsPosix(osPath);
    if (!spawnFfmpegPosix(*impl, osPath, width, height, outFps)) {
        delete impl;
        g_lastError = "failed to launch ffmpeg";
        return false;
    }
#endif
    h.impl = impl;
    return true;
}

VideoFrameStatus videoFileReadFrame(VideoFileHandle& h, uint8_t* dst, size_t dstBytes) {
    auto* impl = static_cast<HostVideoImpl*>(h.impl);
    if (!impl || !dst || dstBytes == 0) return VideoFrameStatus::Error;
#ifdef _WIN32
    size_t got = 0;
    while (got < dstBytes) {
        DWORD n = 0;
        if (!ReadFile(impl->stdoutRd, dst + got, static_cast<DWORD>(dstBytes - got), &n, nullptr) || n == 0) {
            return VideoFrameStatus::EndOfFile;
        }
        got += static_cast<size_t>(n);
    }
    return VideoFrameStatus::Ok;
#else
    bool ioErr = false;
    const size_t got = readExactFd(impl->stdoutFd, dst, dstBytes, ioErr);
    if (ioErr) return VideoFrameStatus::Error;
    return got == dstBytes ? VideoFrameStatus::Ok : VideoFrameStatus::EndOfFile;
#endif
}

void videoFileClose(VideoFileHandle& h) {
    auto* impl = static_cast<HostVideoImpl*>(h.impl);
    if (!impl) return;
#ifdef _WIN32
    if (impl->stdoutRd) CloseHandle(impl->stdoutRd);
    if (impl->process) {
        TerminateProcess(impl->process, 0);
        WaitForSingleObject(impl->process, 500);
        CloseHandle(impl->process);
    }
#else
    if (impl->stdoutFd >= 0) ::close(impl->stdoutFd);
    if (impl->pid > 0) {
        ::kill(impl->pid, SIGTERM);
        int status = 0;
        while (::waitpid(impl->pid, &status, 0) < 0 && errno == EINTR) {}
    }
#endif
    delete impl;
    h.impl = nullptr;
}

bool jpegDecoderAvailable() {
    if (g_testJpegFill.load(std::memory_order_acquire)) return true;
    return videoFileDecoderAvailable();
}

bool jpegDecodeRgb(const uint8_t* jpeg, size_t jpegLen,
                   uint8_t* dst, uint16_t maxW, uint16_t maxH,
                   uint16_t& outW, uint16_t& outH) {
    if (!validJpegHeader(jpeg, jpegLen, dst, maxW, maxH)) return false;
    if (g_testJpegFill.load(std::memory_order_acquire)) {
        fillTestJpeg(dst, maxW, maxH);
        outW = maxW;
        outH = maxH;
        return true;
    }
#ifndef _WIN32
    if (videoFileDecoderAvailable() && decodeJpegWithFfmpegPosix(jpeg, jpegLen, dst, maxW, maxH)) {
        outW = maxW;
        outH = maxH;
        return true;
    }
#endif
    return false;
}

}  // namespace mm::platform
