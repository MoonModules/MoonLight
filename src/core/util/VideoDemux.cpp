/// Pure-core streaming container demuxer for raw MJPEG and AVI (MJPEG).
#include "core/util/VideoDemux.h"

#include <cstring>

namespace mm {

namespace {

constexpr uint32_t fourcc(char a, char b, char c, char d) {
    return (static_cast<uint32_t>(static_cast<uint8_t>(a)) << 24)
         | (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 16)
         | (static_cast<uint32_t>(static_cast<uint8_t>(c)) << 8)
         | static_cast<uint32_t>(static_cast<uint8_t>(d));
}

uint16_t readU16BeBuf(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

uint32_t readU32BeBuf(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16)
         | (static_cast<uint32_t>(p[2]) << 8) | p[3];
}

uint32_t readU32LeBuf(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

char toLowerAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

bool endsWithCi(const char* s, const char* suffix) {
    if (!s || !suffix) return false;
    const size_t sl = std::strlen(s);
    const size_t xl = std::strlen(suffix);
    if (sl < xl) return false;
    const char* t = s + (sl - xl);
    for (size_t i = 0; i < xl; i++) {
        if (toLowerAscii(t[i]) != toLowerAscii(suffix[i])) return false;
    }
    return true;
}

uint8_t clampFps(uint32_t fps) {
    if (fps < 1u) return 1u;
    if (fps > 60u) return 60u;
    return static_cast<uint8_t>(fps);
}

uint32_t delayFromFps(uint8_t fps) {
    return fps > 0 ? (1000u + fps / 2u) / fps : 40u;
}

bool isAviVideoChunk(uint32_t id) {
    const uint8_t c2 = static_cast<uint8_t>((id >> 8) & 0xFFu);
    const uint8_t c3 = static_cast<uint8_t>(id & 0xFFu);
    return (c2 == 'd' || c2 == 'D') && (c3 == 'c' || c3 == 'C' || c3 == 'b' || c3 == 'B');
}

bool markerHasLength(uint8_t m) {
    if (m == 0x00 || m == 0x01 || m == 0xD8 || m == 0xD9) return false;
    return !(m >= 0xD0 && m <= 0xD7);
}

}  // namespace

VideoDemux::VideoDemux(MoonModule& owner)
    : work_(owner), frame_(owner) {}

VideoDemux::Format VideoDemux::formatFromPath(const char* path) {
    if (endsWithCi(path, ".mjpeg") || endsWithCi(path, ".mjpg")) return Format::Mjpeg;
    if (endsWithCi(path, ".avi")) return Format::Avi;
    return Format::Unknown;
}

bool VideoDemux::isMjpegFourcc(uint32_t f) {
    return f == fourcc('M', 'J', 'P', 'G') || f == fourcc('m', 'j', 'p', 'g')
        || f == fourcc('J', 'P', 'E', 'G') || f == fourcc('j', 'p', 'e', 'g')
        || f == fourcc('D', 'M', 'B', '1') || f == fourcc('d', 'm', 'b', '1')
        || f == fourcc('m', 'j', 'p', 'a') || f == fourcc('m', 'j', 'p', 'b');
}

bool VideoDemux::fail(const char* msg) {
    error_ = msg;
    return false;
}

void VideoDemux::close() {
    work_.resize(0);
    frame_.resize(0);
    src_ = {};
    readPos_ = 0;
    readLen_ = 0;
    streamPos_ = 0;
    containerEnd_ = 0;
    frameCount_ = 0;
    frameDelayMs_ = 40;
    width_ = 0;
    height_ = 0;
    nativeFps_ = 25;
    format_ = Format::Unknown;
    open_ = false;
    error_ = nullptr;
}

int VideoDemux::readByte() {
    if (readPos_ >= readLen_) {
        if (!src_.read || work_.bytes() < kReadBufBytes) return -1;
        const int n = src_.read(src_.ctx, readBuf(), kReadBufBytes);
        if (n <= 0) return -1;
        readPos_ = 0;
        readLen_ = static_cast<size_t>(n);
    }
    streamPos_++;
    return readBuf()[readPos_++];
}

bool VideoDemux::readExact(uint8_t* dst, size_t n) {
    size_t got = 0;
    while (got < n) {
        if (readPos_ < readLen_) {
            const size_t avail = readLen_ - readPos_;
            const size_t take = (n - got < avail) ? (n - got) : avail;
            std::memcpy(dst + got, readBuf() + readPos_, take);
            readPos_ += take;
            streamPos_ += take;
            got += take;
            continue;
        }
        if (!src_.read) return false;
        const size_t rem = n - got;
        if (rem >= kReadBufBytes) {
            const int r = src_.read(src_.ctx, dst + got, rem);
            if (r <= 0) return false;
            got += static_cast<size_t>(r);
            streamPos_ += static_cast<size_t>(r);
            continue;
        }
        if (!refillReadBuf()) return false;
    }
    return true;
}

bool VideoDemux::refillReadBuf() {
    if (!src_.read || work_.bytes() < kReadBufBytes) return false;
    const int r = src_.read(src_.ctx, readBuf(), kReadBufBytes);
    if (r <= 0) return false;
    readPos_ = 0;
    readLen_ = static_cast<size_t>(r);
    return true;
}

bool VideoDemux::skipBytes(uint64_t n) {
    while (n > 0) {
        if (readPos_ >= readLen_ && !refillReadBuf()) return false;
        const uint64_t avail = readLen_ - readPos_;
        const uint64_t take = n < avail ? n : avail;
        readPos_ += static_cast<size_t>(take);
        streamPos_ += take;
        n -= take;
    }
    return true;
}

bool VideoDemux::skipTo(uint64_t targetPos) {
    if (targetPos <= streamPos_) return true;
    return skipBytes(targetPos - streamPos_);
}

bool VideoDemux::readU32Be(uint32_t& out) {
    uint8_t b[4];
    if (!readExact(b, 4)) return false;
    out = readU32BeBuf(b);
    return true;
}

bool VideoDemux::readU32Le(uint32_t& out) {
    uint8_t b[4];
    if (!readExact(b, 4)) return false;
    out = readU32LeBuf(b);
    return true;
}

bool VideoDemux::ensureFrameCap(size_t needed) {
    if (needed > kMaxJpegBytes) return fail("JPEG frame exceeds 128 KB limit");
    if (needed <= frame_.bytes()) return true;
    size_t next = frame_.bytes() ? frame_.bytes() : 8192u;
    while (next < needed) next *= 2u;
    if (next > kMaxJpegBytes) next = kMaxJpegBytes;
    return frame_.ensure(next) ? true : fail("out of memory for video frame");
}

bool VideoDemux::open(ByteSource src, Format format) {
    close();
    if (!src.read) return fail("no byte source");
    if (format == Format::Unknown) return fail("unsupported video format");
    if (!work_.resize(kReadBufBytes)) return fail("out of memory");

    src_ = src;
    format_ = format;
    nativeFps_ = 25;
    frameDelayMs_ = 40;

    bool ok = true;
    if (format == Format::Avi) ok = parseAviHeader();

    if (!ok) {
        const char* savedErr = error_;
        close();
        error_ = savedErr;
        return false;
    }
    open_ = true;
    return true;
}

// --- Raw MJPEG reader ---------------------------------------------------------------------------

bool VideoDemux::appendFrameByte(uint8_t b, size_t& len) {
    if (!ensureFrameCap(len + 1u)) return false;
    frame_.data()[len++] = b;
    return true;
}

bool VideoDemux::appendFrameBytes(const uint8_t* src, size_t n, size_t& len) {
    if (!ensureFrameCap(len + n)) return false;
    std::memcpy(frame_.data() + len, src, n);
    len += n;
    return true;
}

bool VideoDemux::findJpegSoi() {
    int prev = -1;
    for (;;) {
        const int b = readByte();
        if (b < 0) return false;
        if (prev == 0xFF && b == 0xD8) return true;
        prev = b;
    }
}

// Returns: 0 = copied, -1 = EOF, -2 = Error.
int VideoDemux::copyJpegMarkerPayload(uint8_t marker, size_t& len) {
    if (!markerHasLength(marker)) return 0;
    uint8_t segLenBytes[2];
    if (!readExact(segLenBytes, 2)) return -1;
    const uint16_t segLen = readU16BeBuf(segLenBytes);
    if (segLen < 2) { fail("corrupt JPEG segment"); return -2; }
    if (!appendFrameBytes(segLenBytes, 2, len)) return -2;
    const size_t body = static_cast<size_t>(segLen - 2u);
    if (!ensureFrameCap(len + body)) return -2;
    if (body > 0 && !readExact(frame_.data() + len, body)) return -1;
    len += body;
    return 0;
}

int VideoDemux::readJpegMarkerAfterFf(size_t& len) {
    int m = readByte();
    while (m == 0xFF) {
        if (!appendFrameByte(0xFF, len)) return -2;
        m = readByte();
    }
    if (m < 0) return -1;
    if (!appendFrameByte(static_cast<uint8_t>(m), len)) return -2;
    return m;
}

// Returns: 1 = EOI reached, 0 = continue, -1 = EOF, -2 = Error.
int VideoDemux::stepMjpegScan(size_t& len, bool& inScan) {
    const int b = readByte();
    if (b < 0) return -1;
    if (!appendFrameByte(static_cast<uint8_t>(b), len)) return -2;
    if (b != 0xFF) return 0;
    const int m = readJpegMarkerAfterFf(len);
    if (m < 0) return m;
    if (m == 0xD9) return 1;
    if (m == 0xDA || !inScan) {
        const int rc = copyJpegMarkerPayload(static_cast<uint8_t>(m), len);
        if (rc < 0) return rc;   // a source that ends inside a segment is the end of the clip, as it is between two bytes
        if (m == 0xDA) inScan = true;
    }
    return 0;
}

VideoDemux::FrameStatus VideoDemux::readMjpegFrame(Frame& out) {
    if (!findJpegSoi()) return FrameStatus::EndOfFile;
    size_t len = 0;
    const uint8_t soi[2] = {0xFF, 0xD8};
    if (!appendFrameBytes(soi, 2, len)) return FrameStatus::Error;

    bool inScan = false;
    for (;;) {
        const int rc = stepMjpegScan(len, inScan);
        if (rc == 1) break;
        if (rc == -1) return FrameStatus::EndOfFile;
        if (rc < 0) return FrameStatus::Error;
    }
    frameCount_++;
    out = Frame{FramePayload::JpegBytes, frame_.data(), len, width_, height_, frameDelayMs_};
    return FrameStatus::Ok;
}

// --- RIFF AVI reader ----------------------------------------------------------------------------

bool VideoDemux::readAviChunkHead(uint32_t& id, uint32_t& sz, uint64_t& nextPos) {
    if (!readU32Be(id) || !readU32Le(sz)) return false;
    nextPos = streamPos_ + static_cast<uint64_t>(sz) + (sz & 1u);
    return true;
}

bool VideoDemux::parseAviStrh(bool& isVideoTrack, bool& codecOk) {
    uint8_t hdr[8];
    if (!readExact(hdr, 8)) return fail("truncated AVI strh");
    if (readU32BeBuf(hdr) != fourcc('v', 'i', 'd', 's')) return true;
    isVideoTrack = true;
    if (isMjpegFourcc(readU32BeBuf(hdr + 4))) codecOk = true;
    return true;
}

bool VideoDemux::parseAviStrf(bool& codecOk) {
    uint8_t bmi[20];
    if (!readExact(bmi, 20)) return fail("truncated AVI strf");
    if (isMjpegFourcc(readU32BeBuf(bmi + 16))) {
        codecOk = true;
        return true;
    }
    return codecOk ? true : fail("AVI video codec is not MJPEG");
}

bool VideoDemux::handleAviStrlChunk(uint32_t id, uint32_t sz, bool& isVideoTrack, bool& codecOk) {
    if (id == fourcc('s', 't', 'r', 'h') && sz >= 8) return parseAviStrh(isVideoTrack, codecOk);
    if (isVideoTrack && id == fourcc('s', 't', 'r', 'f') && sz >= 20) return parseAviStrf(codecOk);
    return true;
}

bool VideoDemux::parseAviStrl(uint64_t endPos) {
    bool isVideoTrack = false;
    bool codecOk = false;
    while (streamPos_ + 8 <= endPos) {
        uint32_t id = 0, sz = 0;
        uint64_t nextPos = 0;
        if (!readAviChunkHead(id, sz, nextPos)) return fail("truncated AVI strl");
        if (!handleAviStrlChunk(id, sz, isVideoTrack, codecOk)) return false;
        if (!skipTo(nextPos)) return fail("truncated AVI chunk");
    }
    return (!isVideoTrack || codecOk) ? true : fail("AVI video codec is not MJPEG");
}

bool VideoDemux::parseAviAvih() {
    uint8_t avih[40];
    if (!readExact(avih, 40)) return fail("truncated AVI avih");
    const uint32_t usPerFrame = readU32LeBuf(avih);
    if (usPerFrame > 0) {
        nativeFps_ = clampFps((1000000u + usPerFrame / 2u) / usPerFrame);
        frameDelayMs_ = delayFromFps(nativeFps_);
    }
    width_ = static_cast<uint16_t>(readU32LeBuf(avih + 32));
    height_ = static_cast<uint16_t>(readU32LeBuf(avih + 36));
    return true;
}

bool VideoDemux::handleAviHdrlChunk(uint32_t id, uint32_t sz) {
    if (id == fourcc('a', 'v', 'i', 'h') && sz >= 40) return parseAviAvih();
    if (id != fourcc('L', 'I', 'S', 'T') || sz < 4) return true;
    uint32_t listType = 0;
    if (!readU32Be(listType)) return fail("truncated AVI list");
    return listType == fourcc('s', 't', 'r', 'l') ? parseAviStrl(streamPos_ + sz - 4u) : true;
}

bool VideoDemux::parseAviHdrl(uint64_t endPos) {
    while (streamPos_ + 8 <= endPos) {
        uint32_t id = 0, sz = 0;
        uint64_t nextPos = 0;
        if (!readAviChunkHead(id, sz, nextPos)) return fail("truncated AVI hdrl");
        if (!handleAviHdrlChunk(id, sz)) return false;
        if (!skipTo(nextPos)) return fail("truncated AVI hdrl tail");
    }
    return true;
}

bool VideoDemux::handleAviTopList(uint32_t sz, bool& foundMovi) {
    uint32_t listType = 0;
    if (!readU32Be(listType)) return fail("truncated AVI list");
    const uint64_t listEnd = streamPos_ + sz - 4u;
    if (listType == fourcc('m', 'o', 'v', 'i')) {
        containerEnd_ = listEnd;
        foundMovi = true;
        return true;
    }
    return listType == fourcc('h', 'd', 'r', 'l') ? parseAviHdrl(listEnd) : true;
}

bool VideoDemux::readAviRiffEnd(uint64_t& riffEnd) {
    uint32_t riff = 0, riffSize = 0, form = 0;
    if (!readU32Be(riff) || !readU32Le(riffSize) || !readU32Be(form)) return fail("invalid AVI header");
    if (riff != fourcc('R', 'I', 'F', 'F') || form != fourcc('A', 'V', 'I', ' ')) return fail("not a RIFF AVI file");
    riffEnd = 8u + static_cast<uint64_t>(riffSize);
    return true;
}

bool VideoDemux::parseAviHeader() {
    uint64_t riffEnd = 0;
    if (!readAviRiffEnd(riffEnd)) return false;

    while (streamPos_ + 8 <= riffEnd) {
        uint32_t id = 0, sz = 0;
        uint64_t chunkEnd = 0;
        if (!readAviChunkHead(id, sz, chunkEnd)) return fail("truncated AVI container");
        if (id == fourcc('L', 'I', 'S', 'T') && sz >= 4) {
            bool foundMovi = false;
            if (!handleAviTopList(sz, foundMovi)) return false;
            if (foundMovi) return true;
        }
        if (!skipTo(chunkEnd)) return fail("truncated AVI skip");
    }
    return fail("AVI missing movi stream");
}

VideoDemux::FrameStatus VideoDemux::readAviVideoPayload(uint32_t sz, Frame& out) {
    if (!ensureFrameCap(sz)) return FrameStatus::Error;
    if (!readExact(frame_.data(), sz)) return FrameStatus::EndOfFile;
    if ((sz & 1u) != 0 && !skipBytes(1)) return FrameStatus::EndOfFile;
    frameCount_++;
    out = Frame{FramePayload::JpegBytes, frame_.data(), sz, width_, height_, frameDelayMs_};
    return FrameStatus::Ok;
}

VideoDemux::FrameStatus VideoDemux::readAviFrame(Frame& out) {
    while (streamPos_ + 8 <= containerEnd_) {
        uint32_t id = 0, sz = 0;
        uint64_t nextPos = 0;
        if (!readAviChunkHead(id, sz, nextPos)) return FrameStatus::EndOfFile;
        if (id == fourcc('L', 'I', 'S', 'T') && sz >= 4) {
            uint32_t rec = 0;
            if (!readU32Be(rec)) return FrameStatus::EndOfFile;
            if (rec == fourcc('r', 'e', 'c', ' ')) continue;
        } else if (isAviVideoChunk(id) && sz > 0) {
            return readAviVideoPayload(sz, out);
        }
        if (!skipTo(nextPos)) return FrameStatus::EndOfFile;
    }
    return FrameStatus::EndOfFile;
}

VideoDemux::FrameStatus VideoDemux::readNextFrame(Frame& out) {
    out = Frame{};
    if (!open_) return FrameStatus::Error;
    if (format_ == Format::Mjpeg) return readMjpegFrame(out);
    if (format_ == Format::Avi) return readAviFrame(out);
    return FrameStatus::Error;
}

}  // namespace mm
