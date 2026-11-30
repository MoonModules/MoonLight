/// Host video file and JPEG decoder backed by long-lived ffmpeg processes, matching MoonLight's no-SDK rule.
#include "platform/platform_fs.h"
#include "platform/platform_video.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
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

constexpr uint8_t kHostVideoFps = 25;

std::atomic<uint8_t> g_testMode{static_cast<uint8_t>(VideoFileTestMode::Off)};
std::atomic<bool> g_testJpegFill{false};
std::atomic<uint8_t> g_testJpegR{0};
std::atomic<uint8_t> g_testJpegG{0};
std::atomic<uint8_t> g_testJpegB{0};
thread_local const char* g_lastError = nullptr;
// Held from a pipe's creation until the parent closes its write end, so a child spawned on another thread inherits no pipe but its own: a second holder of the write end would keep the reader from its end of file.
std::mutex g_spawnMutex;

struct HostVideoImpl {
#ifdef _WIN32
    HANDLE process = nullptr;
    HANDLE stdoutRd = nullptr;
#else
    pid_t pid = -1;
    int stdoutFd = -1;
#endif
};

// Mirror platform_host.cpp's toFsPath() so MoonLight API paths resolve identically and stay inside fsRootPath().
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

bool spawnPosixChild(const char* exe, const char* const* argv, int& stdoutReadFd, pid_t& outPid) {
    const std::lock_guard<std::mutex> spawning(g_spawnMutex);
    int outPipe[2] = {-1, -1};
    if (::pipe(outPipe) != 0) return false;

    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, outPipe[1], 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclose(&fa, outPipe[0]);
    posix_spawn_file_actions_addclose(&fa, outPipe[1]);

    pid_t pid = -1;
    const int rc = ::posix_spawnp(&pid, exe, &fa, nullptr, const_cast<char* const*>(argv), environ);
    posix_spawn_file_actions_destroy(&fa);
    ::close(outPipe[1]);
    if (rc != 0) {
        ::close(outPipe[0]);
        return false;
    }
    setCloexec(outPipe[0]);
    stdoutReadFd = outPipe[0];
    outPid = pid;
    return true;
}

// Whether the child exited and was reaped within `ms`, polling with WNOHANG.
bool reapedWithin(pid_t pid, int ms) {
    int status = 0;
    for (int waitedMs = 0; waitedMs < ms; waitedMs += 5) {
        const pid_t r = ::waitpid(pid, &status, WNOHANG);
        if (r == pid || (r < 0 && errno != EINTR)) return true;
        ::usleep(5000);
    }
    return false;
}

// Ask the child to end, then force it after a short bounded wait so the calling thread returns within that wait even from a wedged ffmpeg.
void stopPosixChild(pid_t& pid, int& outFd) {
    if (outFd >= 0) { ::close(outFd); outFd = -1; }
    if (pid <= 0) return;
    ::kill(pid, SIGTERM);
    if (!reapedWithin(pid, 500)) {
        ::kill(pid, SIGKILL);
        int status = 0;
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    }
    pid = -1;
}

bool spawnFfmpegPosix(HostVideoImpl& impl, const std::string& osPath,
                      uint16_t w, uint16_t h, uint8_t fps, bool loop) {
    char scaleArg[64], fpsArg[16];
    std::snprintf(scaleArg, sizeof(scaleArg), "scale=%u:%u:flags=area",
                  static_cast<unsigned>(w), static_cast<unsigned>(h));
    std::snprintf(fpsArg, sizeof(fpsArg), "%u", static_cast<unsigned>(fps));

    std::vector<const char*> argv = {"ffmpeg", "-hide_banner", "-loglevel", "error"};
    if (loop) { argv.push_back("-stream_loop"); argv.push_back("-1"); }
    argv.insert(argv.end(), {
        "-i", osPath.c_str(),
        "-an", "-sn", "-dn",
        "-r", fpsArg,
        "-vf", scaleArg,
        "-pix_fmt", "rgb24",
        "-f", "rawvideo", "-", nullptr
    });
    return spawnPosixChild("ffmpeg", argv.data(), impl.stdoutFd, impl.pid);
}
#else
bool binaryOnPath(const char* name) {
    char buf[MAX_PATH];
    return SearchPathA(nullptr, name, ".exe", MAX_PATH, buf, nullptr) != 0;
}

// As readExactFd: the bytes read, short at the end of the stream, with `ioError` set on a failed read. A pipe ffmpeg closed is the end, any other failure an error.
size_t readExactHandle(HANDLE h, uint8_t* dst, size_t len, bool& ioError) {
    size_t got = 0;
    while (got < len) {
        DWORD n = 0;
        if (!ReadFile(h, dst + got, static_cast<DWORD>(len - got), &n, nullptr)) {
            ioError = GetLastError() != ERROR_BROKEN_PIPE;
            return got;
        }
        if (n == 0) return got;
        got += static_cast<size_t>(n);
    }
    return got;
}

bool spawnFfmpegWin(HostVideoImpl& impl, const std::string& osPath,
                    uint16_t w, uint16_t h, uint8_t fps, bool loop) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    const std::lock_guard<std::mutex> spawning(g_spawnMutex);
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    std::string cmd = "ffmpeg -hide_banner -loglevel error ";
    if (loop) cmd += "-stream_loop -1 ";
    cmd += "-i \"" + osPath + "\" -an -sn -dn -r "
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

bool videoFileOpen(VideoFileHandle& h, const char* apiPath, uint16_t width, uint16_t height,
                   uint8_t& outFps, bool loop) {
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
    outFps = kHostVideoFps;
#ifdef _WIN32
    const bool ok = spawnFfmpegWin(*impl, osPath, width, height, outFps, loop);
#else
    const bool ok = spawnFfmpegPosix(*impl, osPath, width, height, outFps, loop);
#endif
    if (!ok) {
        delete impl;
        g_lastError = "failed to launch ffmpeg";
        return false;
    }
    h.impl = impl;
    return true;
}

VideoFrameStatus videoFileReadFrame(VideoFileHandle& h, uint8_t* dst, size_t dstBytes) {
    auto* impl = static_cast<HostVideoImpl*>(h.impl);
    if (!impl || !dst || dstBytes == 0) return VideoFrameStatus::Error;
    bool ioErr = false;
#ifdef _WIN32
    const size_t got = readExactHandle(impl->stdoutRd, dst, dstBytes, ioErr);
#else
    const size_t got = readExactFd(impl->stdoutFd, dst, dstBytes, ioErr);
#endif
    if (ioErr) return VideoFrameStatus::Error;
    return got == dstBytes ? VideoFrameStatus::Ok : VideoFrameStatus::EndOfFile;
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
    stopPosixChild(impl->pid, impl->stdoutFd);
#endif
    delete impl;
    h.impl = nullptr;
}

bool jpegDecoderAvailable() {
    return g_testJpegFill.load(std::memory_order_acquire);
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
    return false;   // the host plays video through ffmpeg whole files; only the test fill stands in for a JPEG decoder
}

}  // namespace mm::platform
