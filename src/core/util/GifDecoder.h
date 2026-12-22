#pragma once

#include "core/util/ScratchBuffer.h"

#include <cstddef>
#include <cstdint>

namespace mm {

class MoonModule;

/// Streaming GIF87a and GIF89a decoder writing RGB888 frames directly into a caller canvas.
///
/// Working memory (LZW tables, palettes and stream read buffer, 18 KB total) lives in a single ScratchBuffer tied to the owning module, so an idle decoder holds zero bytes and allocations land in PSRAM first when available.
class GifDecoder {
public:
    /// Pull-based byte source so the decoder reads from FsReadStream or an in-memory buffer alike.
    struct ByteSource {
        /// Read callback filling up to `maxLen` bytes into `dst`; returns byte count or negative on error.
        int (*read)(void* ctx, uint8_t* dst, size_t maxLen) = nullptr;
        /// Opaque caller context pointer passed to `read`.
        void* ctx = nullptr;
    };

    /// Result of decoding one frame.
    enum class FrameStatus : uint8_t { Ok, EndOfFile, Error };

    /// Metadata of a decoded frame.
    struct FrameInfo {
        uint16_t width = 0;      ///< logical screen width in pixels
        uint16_t height = 0;     ///< logical screen height in pixels
        uint32_t delayMs = 0;    ///< frame delay in milliseconds (0 when unspecified)
        bool hasDelay = false;   ///< true when a Graphic Control Extension supplied the delay
    };

    /// Bind the decoder's scratch memory to `owner`, which frees it on release.
    explicit GifDecoder(MoonModule& owner);

    /// Open a GIF stream, validate its header and size (1..maxWidth, 1..maxHeight), and allocate workspace, keeping the workspace already held.
    bool open(ByteSource src, uint16_t maxWidth, uint16_t maxHeight);

    /// Decode the next image frame directly onto `canvasRgb` (`canvasW` x `canvasH` x 3, top row first).
    FrameStatus decodeNextFrame(uint8_t* canvasRgb, uint16_t canvasW, uint16_t canvasH, FrameInfo& out);

    /// Release all workspace buffers and reset stream state.
    void close();

    /// Return true when a GIF stream is open.
    bool isOpen() const { return open_; }
    /// Return the logical screen width in pixels.
    uint16_t width() const { return screenW_; }
    /// Return the logical screen height in pixels.
    uint16_t height() const { return screenH_; }
    /// Loop count from NETSCAPE2.0 / ANIMEXTS1.0: 0 means infinite; valid when `hasLoopExtension()`.
    uint16_t loopCount() const { return loopCount_; }
    /// Return true when a NETSCAPE2.0 or ANIMEXTS1.0 loop extension was parsed.
    bool hasLoopExtension() const { return hasLoopExt_; }
    /// Return the number of frames decoded since open().
    uint32_t frameCount() const { return frameCount_; }
    /// Return the last decode error message, or nullptr when healthy.
    const char* error() const { return error_; }
    /// Total bytes held across the decoder's scratch buffers (zero when closed).
    size_t workspaceBytes() const { return work_.bytes() + prevCanvas_.bytes(); }
    /// The workspace an open takes, so a caller checks it fits before opening.
    static constexpr size_t workspaceNeed() { return kWorkBytes; }

private:
    static constexpr uint16_t kMaxCodes = 4096;
    static constexpr uint16_t kNoCode = 0xFFFF;
    static constexpr size_t kPaletteSlots = 256;
    static constexpr size_t kPaletteBytes = kPaletteSlots * 3;
    static constexpr size_t kReadBufBytes = 512;

    static constexpr size_t kOffPrefix  = 0;
    static constexpr size_t kOffSuffix  = kOffPrefix + kMaxCodes * sizeof(uint16_t);
    static constexpr size_t kOffStack   = kOffSuffix + kMaxCodes;
    static constexpr size_t kOffGct     = kOffStack + kMaxCodes;
    static constexpr size_t kOffLct     = kOffGct + kPaletteBytes;
    static constexpr size_t kOffReadBuf = kOffLct + kPaletteBytes;
    static constexpr size_t kWorkBytes  = kOffReadBuf + kReadBufBytes;

    enum Disposal : uint8_t { kDisposeNone = 0, kDisposeKeep = 1, kDisposeBg = 2, kDisposePrev = 3 };

    struct CanvasView {
        uint8_t* rgb = nullptr;
        uint16_t w = 0;
        uint16_t h = 0;
    };

    struct PaletteView {
        const uint8_t* rgb = nullptr;
        uint16_t count = 0;
    };

    struct GceState {
        uint8_t disposal = kDisposeNone;
        bool hasTrans = false;
        uint8_t transIndex = 0;
        uint32_t delayMs = 0;
        bool hasDelay = false;
    };

    struct SubBlockReader {
        uint32_t bitBuf = 0;
        uint8_t bitCount = 0;
        uint8_t subRemain = 0;
        bool ended = false;
    };

    struct PixelCursor {
        uint16_t left = 0, top = 0, imgW = 0, imgH = 0;
        uint16_t x = 0, y = 0;
        uint8_t pass = 0;
        bool interlaced = false;
        bool done = false;
    };

    struct LzwState {
        uint16_t clearCode = 0;
        uint16_t eoiCode = 0;
        uint8_t minCodeSize = 0;
        uint8_t codeSize = 0;
        uint16_t nextCode = 0;
        uint16_t prevCode = kNoCode;
        uint8_t firstChar = 0;
    };

    uint16_t* lzwPrefix() { return reinterpret_cast<uint16_t*>(work_.data() + kOffPrefix); }
    uint8_t* lzwSuffix() { return work_.data() + kOffSuffix; }
    uint8_t* lzwStack() { return work_.data() + kOffStack; }
    uint8_t* gctBuf() { return work_.data() + kOffGct; }
    uint8_t* lctBuf() { return work_.data() + kOffLct; }
    uint8_t* readBuf() { return work_.data() + kOffReadBuf; }

    /// Forget the stream and the frame state, keeping the workspace.
    void resetStream();
    bool fail(const char* msg);
    bool refillReadBuf();
    int readByte();
    bool readExact(uint8_t* dst, size_t n);
    bool skipBytes(size_t n);
    bool skipSubBlocks();
    bool readGlobalPalette(uint8_t packed, uint8_t bgIdx);
    bool parseExtension(GceState& gce);
    bool parseGraphicControl(GceState& gce);
    bool parseApplicationExtension();
    bool parseNetscapeLoopSubBlocks();
    void fillCanvasRect(CanvasView cv, const uint8_t rgb[3]) const;
    void applyPreviousDisposal(CanvasView cv);
    bool prepareImageHeader(const GceState& gce, CanvasView cv, PixelCursor& cur, PaletteView& pal);
    bool decodeLzwStream(const GceState& gce, CanvasView cv, PixelCursor& cur, PaletteView pal);
    void addLzwEntry(LzwState& lzw);
    bool expandLzwCode(uint16_t code, LzwState& lzw, uint16_t& stackLen);
    bool decodeImage(const GceState& gce, CanvasView cv);
    FrameStatus handleBlock(int block, GceState& gce, CanvasView cv, FrameInfo& out, bool& done);
    bool readLzwCode(SubBlockReader& sb, uint8_t codeSize, uint16_t& codeOut);
    bool drainSubBlocks(SubBlockReader& sb);
    static void advancePixel(PixelCursor& cur);
    static void writePixel(PixelCursor& cur, uint8_t colorIdx, PaletteView pal, const GceState& gce, CanvasView cv);

    ByteSource src_{};
    ScratchBuffer<uint8_t> work_;         ///< single contiguous workspace (LZW + palettes + read buffer)
    ScratchBuffer<uint8_t> prevCanvas_;   ///< allocated lazily only for disposal method 3

    size_t readPos_ = 0;
    size_t readLen_ = 0;
    bool open_ = false;
    uint16_t screenW_ = 0;
    uint16_t screenH_ = 0;
    uint16_t gctSize_ = 0;
    uint8_t bgRgb_[3] = {0, 0, 0};
    uint16_t loopCount_ = 0;
    bool hasLoopExt_ = false;
    uint32_t frameCount_ = 0;
    bool readFailed_ = false;   ///< the byte source reported an error, where a stream that ends reports 0

    uint8_t prevDisposal_ = kDisposeNone;
    bool prevHadTrans_ = false;
    uint16_t prevLeft_ = 0, prevTop_ = 0, prevW_ = 0, prevH_ = 0;

    const char* error_ = nullptr;
};

}  // namespace mm
