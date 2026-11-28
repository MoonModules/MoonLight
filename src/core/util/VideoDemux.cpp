/// Pure-core streaming container demuxer for PPM, MJPEG, AVI (MJPEG), and faststart MP4.
#include "core/util/VideoDemux.h"

#include "core/util/AreaSample.h"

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

bool parseU16Ascii(const char* s, uint16_t& out) {
    if (!s || !s[0]) return false;
    uint32_t val = 0;
    for (size_t i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9') return false;
        val = val * 10u + static_cast<uint32_t>(s[i] - '0');
        if (val > 65535u) return false;
    }
    out = static_cast<uint16_t>(val);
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

bool isWhitespace(int c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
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

void scaleRgbRowToDst(const uint8_t* srcRow, uint16_t srcW, uint8_t* dstRow, uint16_t dstW) {
    if (srcW == dstW) {
        std::memcpy(dstRow, srcRow, static_cast<size_t>(dstW) * 3u);
        return;
    }
    for (uint16_t x = 0; x < dstW; x++) {
        const Span sx = cellSpan(x, dstW, srcW);
        const RGB px = areaMean(srcRow, static_cast<size_t>(srcW) * 3u, sx, Span{0, 1}, 0);
        uint8_t* out = dstRow + static_cast<size_t>(x) * 3u;
        out[0] = px.r;
        out[1] = px.g;
        out[2] = px.b;
    }
}

}  // namespace

VideoDemux::VideoDemux(MoonModule& owner)
    : owner_(owner), work_(owner), frame_(owner) {}

VideoDemux::Format VideoDemux::formatFromPath(const char* path) {
    if (endsWithCi(path, ".ppm")) return Format::Ppm;
    if (endsWithCi(path, ".mjpeg") || endsWithCi(path, ".mjpg")) return Format::Mjpeg;
    if (endsWithCi(path, ".avi")) return Format::Avi;
    if (endsWithCi(path, ".mp4") || endsWithCi(path, ".m4v")) return Format::Mp4;
    return Format::Unknown;
}

bool VideoDemux::isMjpegFourcc(uint32_t f) {
    return f == fourcc('M', 'J', 'P', 'G') || f == fourcc('m', 'j', 'p', 'g')
        || f == fourcc('J', 'P', 'E', 'G') || f == fourcc('j', 'p', 'e', 'g')
        || f == fourcc('D', 'M', 'B', '1') || f == fourcc('d', 'm', 'b', '1')
        || f == fourcc('m', 'j', 'p', 'a') || f == fourcc('m', 'j', 'p', 'b');
}

const char* VideoDemux::unsupportedMp4CodecError(uint32_t f) {
    if (f == fourcc('a', 'v', 'c', '1') || f == fourcc('a', 'v', 'c', '3')) {
        return "MP4 H.264 needs host; use MJPEG .avi/.mjpg or .gif on ESP32";
    }
    if (f == fourcc('h', 'v', 'c', '1') || f == fourcc('h', 'e', 'v', '1')) {
        return "MP4 HEVC needs host; use MJPEG .avi/.mjpg or .gif on ESP32";
    }
    if (f == fourcc('v', 'p', '0', '9') || f == fourcc('v', 'p', '0', '8')) {
        return "MP4 VP8/VP9 needs host; use MJPEG .avi/.mjpg or .gif on ESP32";
    }
    if (f == fourcc('a', 'v', '0', '1')) {
        return "MP4 AV1 needs host; use MJPEG .avi/.mjpg or .gif on ESP32";
    }
    if (f == fourcc('m', 'p', '4', 'v')) {
        return "MP4 MPEG-4 needs host; use MJPEG .avi/.mjpg or .gif on ESP32";
    }
    return "MP4 codec not MJPEG; use MJPEG .avi/.mjpg or .gif on ESP32";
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
    mp4SampleCount_ = 0;
    mp4SampleIdx_ = 0;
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
        const int r = src_.read(src_.ctx, readBuf(), kReadBufBytes);
        if (r <= 0) return false;
        readPos_ = 0;
        readLen_ = static_cast<size_t>(r);
    }
    return true;
}

bool VideoDemux::skipBytes(uint64_t n) {
    while (n > 0) {
        if (readPos_ < readLen_) {
            const uint64_t avail = readLen_ - readPos_;
            const uint64_t take = n < avail ? n : avail;
            readPos_ += static_cast<size_t>(take);
            streamPos_ += take;
            n -= take;
            continue;
        }
        if (!src_.read || work_.bytes() < kReadBufBytes) return false;
        const int r = src_.read(src_.ctx, readBuf(), kReadBufBytes);
        if (r <= 0) return false;
        readPos_ = 0;
        readLen_ = static_cast<size_t>(r);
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

bool VideoDemux::readU64Be(uint64_t& out) {
    uint32_t hi = 0, lo = 0;
    if (!readU32Be(hi) || !readU32Be(lo)) return false;
    out = (static_cast<uint64_t>(hi) << 32) | lo;
    return true;
}

bool VideoDemux::ensureFrameCap(size_t needed) {
    if (needed > kMaxJpegBytes) return fail("JPEG frame exceeds 128 KB limit");
    if (needed <= frame_.bytes()) return true;
    size_t next = frame_.bytes() ? frame_.bytes() : 8192u;
    while (next < needed) next *= 2u;
    if (next > kMaxJpegBytes) next = kMaxJpegBytes;
    return frame_.resize(next) ? true : fail("out of memory for video frame");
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
    else if (format == Format::Mp4) ok = parseMp4Header();

    if (!ok) {
        const char* savedErr = error_;
        close();
        error_ = savedErr;
        return false;
    }
    open_ = true;
    return true;
}

// --- PPM P6 reader ------------------------------------------------------------------------------

bool VideoDemux::readPpmToken(char* buf, size_t cap) {
    int c = readByte();
    while (c >= 0) {
        if (isWhitespace(c)) { c = readByte(); continue; }
        if (c == '#') {
            while (c >= 0 && c != '\n') c = readByte();
            c = readByte();
            continue;
        }
        break;
    }
    if (c < 0) return false;
    size_t n = 0;
    while (c >= 0 && !isWhitespace(c)) {
        if (n + 1 < cap) buf[n++] = static_cast<char>(c);
        c = readByte();
    }
    buf[n] = '\0';
    return n > 0;
}

bool VideoDemux::readPpmU16(uint16_t& out) {
    char tok[16];
    return readPpmToken(tok, sizeof(tok)) && parseU16Ascii(tok, out);
}

bool VideoDemux::parsePpmDimensions(uint16_t& w, uint16_t& h) {
    uint16_t maxVal = 0;
    if (!readPpmU16(w) || !readPpmU16(h) || !readPpmU16(maxVal)) {
        return fail("invalid PPM header");
    }
    const bool ok = w > 0 && h > 0 && w <= kMaxPpmSide && h <= kMaxPpmSide && maxVal > 0 && maxVal <= 255;
    return ok ? true : fail("invalid PPM dimensions");
}

bool VideoDemux::readPpmPixels(uint8_t* rgbDst, uint16_t dstW, uint16_t dstH, uint16_t srcW, uint16_t srcH) {
    const size_t srcRowBytes = static_cast<size_t>(srcW) * 3u;
    if (frame_.bytes() < srcRowBytes && !frame_.resize(srcRowBytes)) {
        return fail("out of memory for PPM row");
    }
    uint16_t curSrcY = 0;
    for (uint16_t y = 0; y < dstH; y++) {
        const Span sy = cellSpan(y, dstH, srcH);
        const uint16_t wantY = static_cast<uint16_t>((static_cast<uint32_t>(sy.lo) + sy.hi - 1u) / 2u);
        while (curSrcY <= wantY) {
            if (!readExact(frame_.data(), srcRowBytes)) return fail("truncated PPM frame");
            curSrcY++;
        }
        scaleRgbRowToDst(frame_.data(), srcW, rgbDst + static_cast<size_t>(y) * dstW * 3u, dstW);
    }
    if (curSrcY < srcH) {
        const uint64_t remRows = static_cast<uint64_t>(srcH - curSrcY);
        if (!skipBytes(remRows * srcRowBytes)) return fail("truncated PPM tail");
    }
    return true;
}

VideoDemux::FrameStatus VideoDemux::readPpmFrame(uint8_t* rgbDst, uint16_t dstW, uint16_t dstH, Frame& out) {
    if (!rgbDst || dstW == 0 || dstH == 0) return FrameStatus::Error;
    char magic[16];
    if (!readPpmToken(magic, sizeof(magic))) return FrameStatus::EndOfFile;
    if (std::strcmp(magic, "P6") != 0) {
        fail("unsupported PPM header (need P6 binary)");
        return FrameStatus::Error;
    }
    uint16_t w = 0, h = 0;
    if (!parsePpmDimensions(w, h)) return FrameStatus::Error;
    if (!readPpmPixels(rgbDst, dstW, dstH, w, h)) return FrameStatus::Error;
    width_ = w;
    height_ = h;
    frameCount_++;
    out = Frame{FramePayload::RgbReady, nullptr, 0, dstW, dstH, frameDelayMs_};
    return FrameStatus::Ok;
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

bool VideoDemux::copyJpegMarkerPayload(uint8_t marker, size_t& len) {
    if (!markerHasLength(marker)) return true;
    uint8_t segLenBytes[2];
    if (!readExact(segLenBytes, 2)) return false;
    const uint16_t segLen = readU16BeBuf(segLenBytes);
    if (segLen < 2) return fail("corrupt JPEG segment");
    if (!appendFrameBytes(segLenBytes, 2, len)) return false;
    const size_t body = static_cast<size_t>(segLen - 2u);
    if (!ensureFrameCap(len + body)) return false;
    if (body > 0 && !readExact(frame_.data() + len, body)) return false;
    len += body;
    return true;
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
        if (!copyJpegMarkerPayload(static_cast<uint8_t>(m), len)) return -2;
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

// --- ISO-BMFF MP4 reader ------------------------------------------------------------------------

bool VideoDemux::readMp4BoxHeader(uint64_t limitEnd, uint32_t& type, uint64_t& boxEnd) {
    if (streamPos_ + 8 > limitEnd) return false;
    const uint64_t boxStart = streamPos_;
    uint32_t sz32 = 0;
    if (!readU32Be(sz32) || !readU32Be(type)) return false;
    uint64_t sz = sz32;
    if (sz == 1u) {
        if (!readU64Be(sz)) return false;
    } else if (sz == 0u) {
        boxEnd = limitEnd;
        return true;
    }
    if (sz < (streamPos_ - boxStart)) return false;
    boxEnd = boxStart + sz;
    return boxEnd <= limitEnd;
}

bool VideoDemux::readMp4CappedCount(uint32_t& count) {
    uint32_t raw = 0;
    if (!readU32Be(raw)) return false;
    count = raw > kMaxMp4Samples ? kMaxMp4Samples : raw;
    return true;
}

bool VideoDemux::parseMp4Mdhd(uint64_t boxEnd, Mp4TrackInfo& info) {
    uint8_t verFlags[4];
    if (!readExact(verFlags, 4)) return false;
    const uint64_t skip = (verFlags[0] == 1) ? 16u : 8u;
    if (streamPos_ + skip + 4u > boxEnd) return true;
    return skipBytes(skip) && readU32Be(info.timescale);
}

bool esdsHasMjpegObjectType(const uint8_t* buf, size_t len) {
    size_t i = 0;
    while (i + 2 < len) {
        const uint8_t tag = buf[i++];
        while (i < len && (buf[i] & 0x80u) != 0) i++;
        if (i >= len) return false;
        i++;   // final length byte
        if (tag == 0x03u) { i += 3u; continue; }   // ES_ID (2) + flags (1)
        if (tag == 0x04u) return i < len && buf[i] == 0x6Cu;   // 0x6C = JPEG / MJPEG
        return false;
    }
    return false;
}

bool VideoDemux::readEsdsIsMjpeg(uint64_t subEnd) {
    if (streamPos_ + 4u > subEnd || !skipBytes(4u)) return false;
    const uint64_t rem = subEnd - streamPos_;
    const size_t n = rem < 64u ? static_cast<size_t>(rem) : 64u;
    uint8_t buf[64];
    return n > 0 && readExact(buf, n) && esdsHasMjpegObjectType(buf, n);
}

bool VideoDemux::checkMp4vEsdsMjpeg(uint64_t boxEnd, Mp4TrackInfo& info) {
    if (streamPos_ + 50u > boxEnd || !skipBytes(50u)) return true;
    while (streamPos_ + 8u <= boxEnd) {
        uint32_t subType = 0;
        uint64_t subEnd = 0;
        if (!readMp4BoxHeader(boxEnd, subType, subEnd)) return true;
        if (subType == fourcc('e', 's', 'd', 's')) {
            if (readEsdsIsMjpeg(subEnd)) info.codec = fourcc('M', 'J', 'P', 'G');
            return true;
        }
        if (!skipTo(subEnd)) return true;
    }
    return true;
}

bool VideoDemux::parseMp4Stsd(uint64_t boxEnd, Mp4TrackInfo& info) {
    if (!skipBytes(4)) return false;
    uint32_t entryCount = 0;
    if (!readU32Be(entryCount) || entryCount == 0) return true;
    uint32_t entrySize = 0, codec = 0;
    if (!readU32Be(entrySize) || !readU32Be(codec)) return false;
    info.codec = codec;
    if (streamPos_ + 28 > boxEnd) return true;
    if (!skipBytes(24)) return false;
    uint8_t dims[4];
    if (!readExact(dims, 4)) return false;
    info.width = readU16BeBuf(dims);
    info.height = readU16BeBuf(dims + 2);
    if (codec == fourcc('m', 'p', '4', 'v')) return checkMp4vEsdsMjpeg(boxEnd, info);
    return true;
}

bool VideoDemux::parseMp4Stts(uint64_t boxEnd, Mp4TrackInfo& info) {
    if (!skipBytes(4)) return false;
    uint32_t count = 0;
    if (!readU32Be(count) || count == 0 || streamPos_ + 8 > boxEnd) return true;
    uint32_t sampleCount = 0;
    return readU32Be(sampleCount) && readU32Be(info.sampleDelta);
}

bool VideoDemux::parseMp4Stsz(uint64_t boxEnd, Mp4TrackInfo& info, Mp4Tables& tables) {
    if (!skipBytes(4) || !readU32Be(info.fixedSampleSize) || !readMp4CappedCount(info.sampleCount)) return false;
    if (info.fixedSampleSize > 0 || info.sampleCount == 0) return true;
    if (!tables.sizes.resize(info.sampleCount)) return fail("out of memory for MP4 stsz");
    for (uint32_t i = 0; i < info.sampleCount && streamPos_ + 4 <= boxEnd; i++) {
        if (!readU32Be(tables.sizes.data()[i])) return false;
    }
    return true;
}

bool VideoDemux::readMp4Offset(bool is64, uint32_t& out) {
    if (!is64) return readU32Be(out);
    uint64_t v64 = 0;
    if (!readU64Be(v64)) return false;
    out = static_cast<uint32_t>(v64);
    return true;
}

bool VideoDemux::parseMp4Stco(uint64_t boxEnd, bool is64, Mp4TrackInfo& info, Mp4Tables& tables) {
    if (!skipBytes(4) || !readMp4CappedCount(info.chunkCount)) return false;
    if (info.chunkCount == 0) return true;
    if (!tables.chunks.resize(info.chunkCount)) return fail("out of memory for MP4 stco");
    const uint64_t stride = is64 ? 8u : 4u;
    for (uint32_t i = 0; i < info.chunkCount; i++) {
        if (streamPos_ + stride > boxEnd || !readMp4Offset(is64, tables.chunks.data()[i])) return false;
    }
    return true;
}

bool VideoDemux::parseMp4Stsc(uint64_t boxEnd, Mp4TrackInfo& info, Mp4Tables& tables) {
    if (!skipBytes(4) || !readMp4CappedCount(info.stscCount)) return false;
    if (info.stscCount == 0) return true;
    if (!tables.stsc.resize(info.stscCount)) return fail("out of memory for MP4 stsc");
    for (uint32_t i = 0; i < info.stscCount && streamPos_ + 12 <= boxEnd; i++) {
        uint32_t firstChunk = 0, spc = 0, sdi = 0;
        if (!readU32Be(firstChunk) || !readU32Be(spc) || !readU32Be(sdi)) return false;
        tables.stsc.data()[i] = Mp4StscEntry{firstChunk, spc};
    }
    return true;
}

bool VideoDemux::dispatchMp4StblBox(uint32_t type, uint64_t boxEnd, Mp4TrackInfo& info, Mp4Tables& tables) {
    if (type == fourcc('s', 't', 's', 'd')) return parseMp4Stsd(boxEnd, info);
    if (type == fourcc('s', 't', 't', 's')) return parseMp4Stts(boxEnd, info);
    if (type == fourcc('s', 't', 's', 'z')) return parseMp4Stsz(boxEnd, info, tables);
    if (type == fourcc('s', 't', 'c', 'o')) return parseMp4Stco(boxEnd, false, info, tables);
    if (type == fourcc('c', 'o', '6', '4')) return parseMp4Stco(boxEnd, true, info, tables);
    if (type == fourcc('s', 't', 's', 'c')) return parseMp4Stsc(boxEnd, info, tables);
    return true;
}

bool VideoDemux::parseMp4Stbl(uint64_t endPos, Mp4TrackInfo& info, Mp4Tables& tables) {
    while (streamPos_ + 8 <= endPos) {
        uint32_t type = 0;
        uint64_t boxEnd = 0;
        if (!readMp4BoxHeader(endPos, type, boxEnd)) return fail("corrupt MP4 stbl");
        if (!dispatchMp4StblBox(type, boxEnd, info, tables)) return false;
        if (!skipTo(boxEnd)) return fail("truncated MP4 stbl box");
    }
    return true;
}

bool VideoDemux::parseMp4Minf(uint64_t endPos, Mp4TrackInfo& info, Mp4Tables& tables) {
    while (streamPos_ + 8 <= endPos) {
        uint32_t type = 0;
        uint64_t boxEnd = 0;
        if (!readMp4BoxHeader(endPos, type, boxEnd)) return fail("corrupt MP4 minf");
        if (type == fourcc('s', 't', 'b', 'l') && !parseMp4Stbl(boxEnd, info, tables)) return false;
        if (!skipTo(boxEnd)) return fail("truncated MP4 minf");
    }
    return true;
}

bool VideoDemux::parseMp4Hdlr(Mp4TrackInfo& info) {
    uint8_t hdlr[12];
    if (!readExact(hdlr, 12)) return fail("truncated MP4 hdlr");
    info.isVideo = (readU32BeBuf(hdlr + 8) == fourcc('v', 'i', 'd', 'e'));
    return true;
}

bool VideoDemux::dispatchMp4MdiaBox(uint32_t type, uint64_t boxEnd, Mp4TrackInfo& info, Mp4Tables& tables) {
    if (type == fourcc('m', 'd', 'h', 'd')) return parseMp4Mdhd(boxEnd, info);
    if (type == fourcc('h', 'd', 'l', 'r') && streamPos_ + 12 <= boxEnd) return parseMp4Hdlr(info);
    if (type == fourcc('m', 'i', 'n', 'f') && info.isVideo) return parseMp4Minf(boxEnd, info, tables);
    return true;
}

bool VideoDemux::parseMp4Mdia(uint64_t endPos, Mp4TrackInfo& info, Mp4Tables& tables) {
    while (streamPos_ + 8 <= endPos) {
        uint32_t type = 0;
        uint64_t boxEnd = 0;
        if (!readMp4BoxHeader(endPos, type, boxEnd)) return fail("corrupt MP4 mdia");
        if (!dispatchMp4MdiaBox(type, boxEnd, info, tables)) return false;
        if (!skipTo(boxEnd)) return fail("truncated MP4 mdia");
    }
    return true;
}

bool VideoDemux::parseMp4Trak(uint64_t endPos, Mp4TrackInfo& info, Mp4Tables& tables) {
    while (streamPos_ + 8 <= endPos) {
        uint32_t type = 0;
        uint64_t boxEnd = 0;
        if (!readMp4BoxHeader(endPos, type, boxEnd)) return fail("corrupt MP4 trak");
        if (type == fourcc('m', 'd', 'i', 'a') && !parseMp4Mdia(boxEnd, info, tables)) return false;
        if (!skipTo(boxEnd)) return fail("truncated MP4 trak");
    }
    return true;
}

void VideoDemux::appendChunkSamples(const Mp4TrackInfo& info, const Mp4Tables& tables,
                                    uint32_t chunkOffset, uint32_t perChunk, uint32_t& sampleIdx) {
    Mp4Sample* out = mp4Samples();
    const uint32_t remain = info.sampleCount - sampleIdx;
    const uint32_t take = perChunk < remain ? perChunk : remain;
    uint32_t offset = chunkOffset;
    for (uint32_t s = 0; s < take; s++) {
        const uint32_t sz = info.fixedSampleSize > 0 ? info.fixedSampleSize : tables.sizes.data()[sampleIdx];
        out[sampleIdx++] = Mp4Sample{offset, sz};
        offset += sz;
    }
}

bool VideoDemux::resizeWorkPreservingReadBuf(size_t totalBytes) {
    const size_t unread = readPos_ < readLen_ ? (readLen_ - readPos_) : 0;
    if (unread > 0) {
        if (!frame_.resize(unread)) return fail("out of memory for MP4 buffer");
        std::memcpy(frame_.data(), readBuf() + readPos_, unread);
    }
    if (!work_.resize(totalBytes)) return fail("out of memory for MP4 index");
    if (unread > 0) {
        std::memcpy(readBuf(), frame_.data(), unread);
        readPos_ = 0;
        readLen_ = unread;
        frame_.resize(0);
    }
    return true;
}

bool VideoDemux::buildMp4SampleTable(const Mp4TrackInfo& info, const Mp4Tables& tables) {
    if (info.sampleCount == 0 || info.chunkCount == 0) return fail("MP4 video track is empty");
    const size_t totalBytes = kReadBufBytes + static_cast<size_t>(info.sampleCount) * sizeof(Mp4Sample);
    if (!resizeWorkPreservingReadBuf(totalBytes)) return false;

    uint32_t sampleIdx = 0;
    uint32_t stscIdx = 0;
    for (uint32_t chunkIdx = 0; chunkIdx < info.chunkCount && sampleIdx < info.sampleCount; chunkIdx++) {
        const uint32_t chunkNum = chunkIdx + 1u;
        while (stscIdx + 1u < info.stscCount && tables.stsc.data()[stscIdx + 1u].firstChunk <= chunkNum) {
            stscIdx++;
        }
        const uint32_t perChunk = info.stscCount > 0 ? tables.stsc.data()[stscIdx].samplesPerChunk : 1u;
        appendChunkSamples(info, tables, tables.chunks.data()[chunkIdx], perChunk, sampleIdx);
    }
    mp4SampleCount_ = sampleIdx;
    mp4SampleIdx_ = 0;
    return mp4SampleCount_ > 0;
}

bool VideoDemux::consumeMp4Trak(uint64_t boxEnd, bool& foundVideo) {
    Mp4TrackInfo info{};
    Mp4Tables tables(owner_);
    if (!parseMp4Trak(boxEnd, info, tables)) return false;
    if (!info.isVideo) return true;
    foundVideo = true;
    if (!isMjpegFourcc(info.codec)) return fail(unsupportedMp4CodecError(info.codec));
    width_ = info.width;
    height_ = info.height;
    if (info.timescale > 0 && info.sampleDelta > 0) {
        nativeFps_ = clampFps((info.timescale + info.sampleDelta / 2u) / info.sampleDelta);
        frameDelayMs_ = delayFromFps(nativeFps_);
    }
    return buildMp4SampleTable(info, tables);
}

bool VideoDemux::parseMp4Moov(uint64_t endPos) {
    bool foundVideo = false;
    while (streamPos_ + 8 <= endPos) {
        uint32_t type = 0;
        uint64_t boxEnd = 0;
        if (!readMp4BoxHeader(endPos, type, boxEnd)) return fail("corrupt MP4 moov");
        if (type == fourcc('t', 'r', 'a', 'k') && !foundVideo && !consumeMp4Trak(boxEnd, foundVideo)) return false;
        if (!skipTo(boxEnd)) return fail("truncated MP4 moov");
    }
    return foundVideo ? true : fail("MP4 has no video track");
}

bool VideoDemux::parseMp4Header() {
    bool sawFtyp = false;
    for (;;) {
        uint32_t type = 0;
        uint64_t boxEnd = 0;
        if (!readMp4BoxHeader(UINT64_MAX, type, boxEnd)) {
            return fail(sawFtyp ? "MP4 missing moov atom" : "not a valid MP4 file");
        }
        if (type == fourcc('m', 'o', 'o', 'v')) return parseMp4Moov(boxEnd);
        if (type == fourcc('m', 'd', 'a', 't')) return fail("MP4 needs host or faststart MJPEG (moov before mdat)");
        if (type == fourcc('f', 't', 'y', 'p')) sawFtyp = true;
        if (!skipTo(boxEnd)) return fail("truncated MP4 box");
    }
}

VideoDemux::FrameStatus VideoDemux::readMp4Frame(Frame& out) {
    while (mp4SampleIdx_ < mp4SampleCount_) {
        const Mp4Sample s = mp4Samples()[mp4SampleIdx_++];
        if (s.size == 0) continue;
        if (s.offset < streamPos_) { fail("MP4 sample offsets out of order"); return FrameStatus::Error; }
        if (!skipTo(s.offset)) return FrameStatus::EndOfFile;
        if (!ensureFrameCap(s.size)) return FrameStatus::Error;
        if (!readExact(frame_.data(), s.size)) return FrameStatus::EndOfFile;
        frameCount_++;
        out = Frame{FramePayload::JpegBytes, frame_.data(), s.size, width_, height_, frameDelayMs_};
        return FrameStatus::Ok;
    }
    return FrameStatus::EndOfFile;
}

VideoDemux::FrameStatus VideoDemux::readNextFrame(uint8_t* rgbDst, uint16_t dstW, uint16_t dstH, Frame& out) {
    out = Frame{};
    if (!open_) return FrameStatus::Error;
    if (format_ == Format::Ppm) return readPpmFrame(rgbDst, dstW, dstH, out);
    if (format_ == Format::Mjpeg) return readMjpegFrame(out);
    if (format_ == Format::Avi) return readAviFrame(out);
    if (format_ == Format::Mp4) return readMp4Frame(out);
    return FrameStatus::Error;
}

}  // namespace mm
