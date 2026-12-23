/// Streaming GIF87a and GIF89a decoder: header parsing, extensions, disposal methods and 12-bit LZW.
#include "core/util/GifDecoder.h"

#include <cstring>

namespace mm {

namespace {

inline uint16_t readU16Le(const uint8_t* p) {
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

bool validGifMagic(const uint8_t* hdr) {
    return std::memcmp(hdr, "GIF87a", 6) == 0 || std::memcmp(hdr, "GIF89a", 6) == 0;
}

}  // namespace

GifDecoder::GifDecoder(MoonModule& owner)
    : work_(owner), prevCanvas_(owner) {}

void GifDecoder::close() {
    resetStream();
    work_.resize(0);
    prevCanvas_.resize(0);
}

void GifDecoder::resetStream() {
    open_ = false;
    src_ = {};
    readPos_ = readLen_ = 0;
    screenW_ = screenH_ = 0;
    gctSize_ = 0;
    bgRgb_[0] = bgRgb_[1] = bgRgb_[2] = 0;
    loopCount_ = 0;
    hasLoopExt_ = false;
    frameCount_ = 0;
    readFailed_ = false;
    prevDisposal_ = kDisposeNone;
    prevHadTrans_ = false;
    prevLeft_ = prevTop_ = prevW_ = prevH_ = 0;
}

bool GifDecoder::fail(const char* msg) {
    error_ = msg;
    return false;
}

int GifDecoder::readByte() {
    if (readPos_ >= readLen_ && !refillReadBuf()) return -1;
    return readBuf()[readPos_++];
}

bool GifDecoder::refillReadBuf() {
    if (!src_.read || !work_) return false;
    const int got = src_.read(src_.ctx, readBuf(), kReadBufBytes);
    if (got < 0) readFailed_ = true;   // a failed read, which the end of the stream (0) is told apart from
    if (got <= 0) return false;
    readPos_ = 0;
    readLen_ = static_cast<size_t>(got);
    return true;
}

bool GifDecoder::readExact(uint8_t* dst, size_t n) {
    size_t filled = 0;
    while (filled < n) {
        if (readPos_ >= readLen_ && !refillReadBuf()) return false;
        const size_t avail = readLen_ - readPos_;
        const size_t take = (n - filled) < avail ? (n - filled) : avail;
        std::memcpy(dst + filled, readBuf() + readPos_, take);
        readPos_ += take;
        filled += take;
    }
    return true;
}

bool GifDecoder::skipBytes(size_t n) {
    while (n > 0) {
        if (readPos_ >= readLen_ && !refillReadBuf()) return false;
        const size_t avail = readLen_ - readPos_;
        const size_t drop = n < avail ? n : avail;
        readPos_ += drop;
        n -= drop;
    }
    return true;
}

bool GifDecoder::skipSubBlocks() {
    for (;;) {
        const int sz = readByte();
        if (sz < 0) return false;
        if (sz == 0) return true;
        if (!skipBytes(static_cast<size_t>(sz))) return false;
    }
}

bool GifDecoder::readGlobalPalette(uint8_t packed, uint8_t bgIdx) {
    if ((packed & 0x80u) == 0) return true;
    gctSize_ = static_cast<uint16_t>(1u << ((packed & 0x07u) + 1u));
    if (!readExact(gctBuf(), static_cast<size_t>(gctSize_) * 3u)) return fail("GIF global palette truncated");
    if (bgIdx < gctSize_) {
        const uint8_t* bg = gctBuf() + static_cast<size_t>(bgIdx) * 3u;
        bgRgb_[0] = bg[0];
        bgRgb_[1] = bg[1];
        bgRgb_[2] = bg[2];
    }
    return true;
}

bool GifDecoder::open(ByteSource src, uint16_t maxWidth, uint16_t maxHeight) {
    resetStream();   // the workspace stays: a loop opens the same file again, and a free and an allocation per loop fragment the heap
    error_ = nullptr;
    if (!src.read) return fail("no GIF byte source");
    src_ = src;
    if (!work_.resize(kWorkBytes)) return fail("out of memory for GIF decoder");
    std::memset(gctBuf(), 0, kPaletteBytes * 2u);

    uint8_t hdr[13];
    if (!readExact(hdr, sizeof(hdr))) { close(); return fail("GIF header truncated"); }
    if (!validGifMagic(hdr)) { close(); return fail("not a GIF file"); }
    const uint16_t w = readU16Le(hdr + 6);
    const uint16_t h = readU16Le(hdr + 8);
    if (w == 0 || h == 0) { close(); return fail("empty GIF dimensions"); }
    if (w > maxWidth || h > maxHeight) { close(); return fail("GIF exceeds maximum size"); }

    screenW_ = w;
    screenH_ = h;
    if (!readGlobalPalette(hdr[10], hdr[11])) { close(); return false; }
    open_ = true;
    return true;
}

bool GifDecoder::parseGraphicControl(GceState& gce) {
    const int sz = readByte();
    if (sz < 0) return false;
    if (sz >= 4) {
        uint8_t body[4];
        if (!readExact(body, sizeof(body))) return false;
        gce.disposal = static_cast<uint8_t>((body[0] >> 2) & 0x07u);
        gce.hasTrans = (body[0] & 0x01u) != 0;
        gce.delayMs = static_cast<uint32_t>(readU16Le(body + 1)) * 10u;
        gce.hasDelay = true;
        gce.transIndex = body[3];
        if (sz > 4 && !skipBytes(static_cast<size_t>(sz - 4))) return false;
    } else if (sz > 0 && !skipBytes(static_cast<size_t>(sz))) {
        return false;
    }
    return skipSubBlocks();
}

bool GifDecoder::parseNetscapeLoopSubBlocks() {
    const int subSz = readByte();
    if (subSz < 0) return false;
    if (subSz == 0) return true;
    if (subSz >= 3) {
        uint8_t sub[3];
        if (!readExact(sub, sizeof(sub))) return false;
        if (sub[0] == 1) {
            loopCount_ = readU16Le(sub + 1);
            hasLoopExt_ = true;
        }
        if (subSz > 3 && !skipBytes(static_cast<size_t>(subSz - 3))) return false;
    } else if (!skipBytes(static_cast<size_t>(subSz))) {
        return false;
    }
    return skipSubBlocks();
}

bool GifDecoder::parseApplicationExtension() {
    const int sz = readByte();
    if (sz < 0) return false;
    if (sz != 11) {
        if (sz > 0 && !skipBytes(static_cast<size_t>(sz))) return false;
        return skipSubBlocks();
    }
    uint8_t app[11];
    if (!readExact(app, sizeof(app))) return false;
    const bool isLoop = std::memcmp(app, "NETSCAPE2.0", 11) == 0
                     || std::memcmp(app, "ANIMEXTS1.0", 11) == 0;
    return isLoop ? parseNetscapeLoopSubBlocks() : skipSubBlocks();
}

bool GifDecoder::parseExtension(GceState& gce) {
    const int label = readByte();
    if (label < 0) return false;
    if (label == 0xF9) return parseGraphicControl(gce);
    if (label == 0xFF) return parseApplicationExtension();
    if (label == 0x01) {   // Plain Text is the graphic its control extension applied to (GIF89a section 23), so the control goes with it
        if (!skipSubBlocks()) return false;
        gce = {};
        return true;
    }
    return skipSubBlocks();
}

void GifDecoder::fillCanvasRect(CanvasView cv, const uint8_t rgb[3]) const {
    const uint32_t xEnd = static_cast<uint32_t>(prevLeft_) + prevW_;
    const uint32_t yEnd = static_cast<uint32_t>(prevTop_) + prevH_;
    const uint32_t maxX = xEnd < cv.w ? xEnd : cv.w;
    const uint32_t maxY = yEnd < cv.h ? yEnd : cv.h;
    if (prevLeft_ >= maxX) return;   // a rectangle wholly beside the canvas: the row pointer below would point past it
    for (uint32_t y = prevTop_; y < maxY; y++) {
        uint8_t* row = cv.rgb + (static_cast<size_t>(y) * cv.w + prevLeft_) * 3u;
        for (uint32_t x = prevLeft_; x < maxX; x++, row += 3) {
            row[0] = rgb[0];
            row[1] = rgb[1];
            row[2] = rgb[2];
        }
    }
}

void GifDecoder::applyPreviousDisposal(CanvasView cv) {
    if (prevDisposal_ == kDisposeBg) {
        const uint8_t black[3] = {0, 0, 0};
        fillCanvasRect(cv, prevHadTrans_ ? black : bgRgb_);
    } else if (prevDisposal_ == kDisposePrev) {
        const size_t canvasBytes = static_cast<size_t>(cv.w) * cv.h * 3u;
        if (prevCanvas_.bytes() == canvasBytes) std::memcpy(cv.rgb, prevCanvas_.data(), canvasBytes);
    }
    prevDisposal_ = kDisposeNone;
}

bool GifDecoder::readLzwCode(SubBlockReader& sb, uint8_t codeSize, uint16_t& codeOut) {
    while (sb.bitCount < codeSize) {
        if (sb.subRemain == 0) {
            if (sb.ended) return false;
            const int len = readByte();
            if (len < 0) return false;
            if (len == 0) { sb.ended = true; return false; }
            sb.subRemain = static_cast<uint8_t>(len);
        }
        const int b = readByte();
        if (b < 0) return false;
        sb.subRemain--;
        sb.bitBuf |= static_cast<uint32_t>(b) << sb.bitCount;
        sb.bitCount = static_cast<uint8_t>(sb.bitCount + 8u);
    }
    const uint32_t mask = (1u << codeSize) - 1u;
    codeOut = static_cast<uint16_t>(sb.bitBuf & mask);
    sb.bitBuf >>= codeSize;
    sb.bitCount = static_cast<uint8_t>(sb.bitCount - codeSize);
    return true;
}

bool GifDecoder::drainSubBlocks(SubBlockReader& sb) {
    if (sb.ended) return true;
    if (sb.subRemain > 0) {
        if (!skipBytes(sb.subRemain)) return false;
        sb.subRemain = 0;
    }
    sb.ended = true;
    return skipSubBlocks();
}

void GifDecoder::advancePixel(PixelCursor& cur) {
    cur.x++;
    if (cur.x < cur.imgW) return;
    cur.x = 0;
    if (!cur.interlaced) {
        cur.y++;
        if (cur.y >= cur.imgH) cur.done = true;
        return;
    }
    static constexpr uint8_t kPassStart[4] = {0, 4, 2, 1};
    static constexpr uint8_t kPassStep[4]  = {8, 8, 4, 2};
    const uint32_t nextY = static_cast<uint32_t>(cur.y) + kPassStep[cur.pass];
    if (nextY < cur.imgH) { cur.y = static_cast<uint16_t>(nextY); return; }
    while (++cur.pass < 4) {
        if (kPassStart[cur.pass] < cur.imgH) { cur.y = kPassStart[cur.pass]; return; }
    }
    cur.done = true;
}

void GifDecoder::writePixel(PixelCursor& cur, uint8_t colorIdx, PaletteView pal,
                            const GceState& gce, CanvasView cv) {
    if (cur.done) return;
    if (!gce.hasTrans || colorIdx != gce.transIndex) {
        const uint32_t px = static_cast<uint32_t>(cur.left) + cur.x;
        const uint32_t py = static_cast<uint32_t>(cur.top) + cur.y;
        if (px < cv.w && py < cv.h) {
            uint8_t* dst = cv.rgb + (static_cast<size_t>(py) * cv.w + px) * 3u;
            if (colorIdx < pal.count) {
                const uint8_t* c = pal.rgb + static_cast<size_t>(colorIdx) * 3u;
                dst[0] = c[0]; dst[1] = c[1]; dst[2] = c[2];
            } else {
                dst[0] = dst[1] = dst[2] = 0;
            }
        }
    }
    advancePixel(cur);
}

bool GifDecoder::prepareImageHeader(const GceState& gce, CanvasView cv, PixelCursor& cur, PaletteView& pal) {
    uint8_t desc[9];
    if (!readExact(desc, sizeof(desc))) return fail("GIF image descriptor truncated");
    cur = {readU16Le(desc), readU16Le(desc + 2), readU16Le(desc + 4), readU16Le(desc + 6),
           0, 0, 0, (desc[8] & 0x40u) != 0, false};
    if (cur.imgW == 0 || cur.imgH == 0) return fail("GIF frame has zero size");

    pal = {gctBuf(), gctSize_};
    if (desc[8] & 0x80u) {
        pal.count = static_cast<uint16_t>(1u << ((desc[8] & 0x07u) + 1u));
        if (!readExact(lctBuf(), static_cast<size_t>(pal.count) * 3u)) return fail("GIF local palette truncated");
        pal.rgb = lctBuf();
    }

    if (gce.disposal == kDisposePrev) {
        const size_t canvasBytes = static_cast<size_t>(cv.w) * cv.h * 3u;
        if (!prevCanvas_.resize(canvasBytes)) return fail("out of memory for GIF disposal buffer");
        std::memcpy(prevCanvas_.data(), cv.rgb, canvasBytes);
    }
    return true;
}

bool GifDecoder::expandLzwCode(uint16_t code, LzwState& lzw, uint16_t& stackLen) {
    if (code > lzw.nextCode || (code == lzw.nextCode && lzw.prevCode == kNoCode)) {
        return fail("corrupt GIF LZW stream");
    }
    uint8_t* stack = lzwStack();
    const uint16_t* prefix = lzwPrefix();
    const uint8_t* suffix = lzwSuffix();
    stackLen = 0;
    if (code == lzw.nextCode) {
        stack[stackLen++] = lzw.firstChar;
        code = lzw.prevCode;
    }
    while (code >= lzw.clearCode) {
        if (stackLen >= kMaxCodes) return fail("GIF LZW stack overflow");
        stack[stackLen++] = suffix[code];
        code = prefix[code];
    }
    lzw.firstChar = static_cast<uint8_t>(code);
    if (stackLen >= kMaxCodes) return fail("GIF LZW stack overflow");
    stack[stackLen++] = lzw.firstChar;
    return true;
}

void GifDecoder::addLzwEntry(LzwState& lzw) {
    if (lzw.prevCode == kNoCode || lzw.nextCode >= kMaxCodes) return;
    lzwPrefix()[lzw.nextCode] = lzw.prevCode;
    lzwSuffix()[lzw.nextCode] = lzw.firstChar;
    lzw.nextCode++;
    if (lzw.nextCode == static_cast<uint16_t>(1u << lzw.codeSize) && lzw.codeSize < 12) {
        lzw.codeSize++;
    }
}

bool GifDecoder::decodeLzwStream(const GceState& gce, CanvasView cv, PixelCursor& cur, PaletteView pal) {
    const int minBitsRaw = readByte();
    if (minBitsRaw < 2 || minBitsRaw > 8) return fail("invalid GIF LZW code size");

    LzwState lzw{};
    lzw.minCodeSize = static_cast<uint8_t>(minBitsRaw);
    lzw.clearCode = static_cast<uint16_t>(1u << lzw.minCodeSize);
    lzw.eoiCode = static_cast<uint16_t>(lzw.clearCode + 1u);
    lzw.codeSize = static_cast<uint8_t>(lzw.minCodeSize + 1u);
    lzw.nextCode = static_cast<uint16_t>(lzw.eoiCode + 1u);

    SubBlockReader sb{};
    const uint8_t* stack = lzwStack();

    uint16_t code = 0;
    while (readLzwCode(sb, lzw.codeSize, code)) {
        if (code == lzw.clearCode) {
            lzw.codeSize = static_cast<uint8_t>(lzw.minCodeSize + 1u);
            lzw.nextCode = static_cast<uint16_t>(lzw.eoiCode + 1u);
            lzw.prevCode = kNoCode;
            continue;
        }
        if (code == lzw.eoiCode) break;

        uint16_t stackLen = 0;
        if (!expandLzwCode(code, lzw, stackLen)) return false;
        while (stackLen > 0) writePixel(cur, stack[--stackLen], pal, gce, cv);
        addLzwEntry(lzw);
        lzw.prevCode = code;
    }
    return drainSubBlocks(sb) ? true : fail("GIF image data truncated");
}

bool GifDecoder::decodeImage(const GceState& gce, CanvasView cv) {
    if (frameCount_ > 0) applyPreviousDisposal(cv);
    PixelCursor cur{};
    PaletteView pal{};
    if (!prepareImageHeader(gce, cv, cur, pal)) return false;
    if (!decodeLzwStream(gce, cv, cur, pal)) return false;

    prevDisposal_ = gce.disposal;
    prevHadTrans_ = gce.hasTrans;
    prevLeft_ = cur.left;
    prevTop_ = cur.top;
    prevW_ = cur.imgW;
    prevH_ = cur.imgH;
    return true;
}

GifDecoder::FrameStatus GifDecoder::handleBlock(int block, GceState& gce, CanvasView cv, FrameInfo& out, bool& done) {
    done = true;
    if (block == 0x3B) return FrameStatus::EndOfFile;
    if (block == 0x00) { done = false; return FrameStatus::Ok; }
    if (block == 0x21) {
        if (!parseExtension(gce)) { error_ = "GIF extension truncated"; return FrameStatus::Error; }
        done = false;
        return FrameStatus::Ok;
    }
    if (block != 0x2C) { error_ = "unexpected GIF block"; return FrameStatus::Error; }
    if (!decodeImage(gce, cv)) return FrameStatus::Error;
    frameCount_++;
    out = {screenW_, screenH_, gce.delayMs, gce.hasDelay};
    return FrameStatus::Ok;
}

GifDecoder::FrameStatus GifDecoder::decodeNextFrame(uint8_t* canvasRgb, uint16_t canvasW, uint16_t canvasH, FrameInfo& out) {
    out = {};
    if (!open_ || !canvasRgb || !canvasW || !canvasH) {
        error_ = "GIF decoder not open";
        return FrameStatus::Error;
    }
    const CanvasView cv{canvasRgb, canvasW, canvasH};

    GceState gce{};
    for (;;) {
        const int block = readByte();
        if (block < 0) {
            if (readFailed_) { error_ = "GIF read failed"; return FrameStatus::Error; }
            if (frameCount_ > 0) return FrameStatus::EndOfFile;
            error_ = "GIF stream ended before first frame";
            return FrameStatus::Error;
        }
        bool done = false;
        const FrameStatus st = handleBlock(block, gce, cv, out, done);
        if (done) return st;
    }
}

}  // namespace mm
