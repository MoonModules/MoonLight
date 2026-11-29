#pragma once

#include "core/util/ScratchBuffer.h"

#include <cstddef>
#include <cstdint>

namespace mm {

class MoonModule;

/// Pure-core streaming container demuxer for embedded-friendly video files.
///
/// Streams forward-only from a ByteSource (FsReadStream or memory buffer) and supports raw Motion-JPEG (.mjpeg/.mjpg), RIFF AVI (.avi) with MJPEG tracks, and binary P6 Netpbm (.ppm) test fixtures.
///
/// All dynamic storage lives in two ScratchBuffers bound to `owner` and is released on `close()`.
class VideoDemux {
public:
    /// Pull-based byte source matching GifDecoder::ByteSource.
    struct ByteSource {
        /// Read callback filling up to `maxLen` bytes into `dst`; returns byte count or negative on error.
        int (*read)(void* ctx, uint8_t* dst, size_t maxLen) = nullptr;
        /// Opaque caller context pointer passed to `read`.
        void* ctx = nullptr;
    };

    /// Supported container types.
    enum class Format : uint8_t { Unknown, Ppm, Mjpeg, Avi };

    /// Result of attempting to read the next video frame.
    enum class FrameStatus : uint8_t { Ok, EndOfFile, Error };

    /// How the frame is delivered in `Frame`.
    enum class FramePayload : uint8_t { None, RgbReady, JpegBytes };

    /// One demuxed video frame.
    struct Frame {
        /// Delivery mode indicating whether pixels are in `rgbDst` or `jpeg`.
        FramePayload payload = FramePayload::None;
        /// Pointer to compressed JPEG bytes when `payload == FramePayload::JpegBytes`.
        const uint8_t* jpeg = nullptr;
        /// Byte length of `jpeg`.
        size_t jpegLen = 0;
        /// Frame width in pixels.
        uint16_t width = 0;
        /// Frame height in pixels.
        uint16_t height = 0;
        /// Frame display duration in milliseconds.
        uint32_t delayMs = 40;
    };

    /// Infer container format from a file path extension.
    static Format formatFromPath(const char* path);

    /// Construct a VideoDemux bound to `owner` for ScratchBuffer accounting.
    explicit VideoDemux(MoonModule& owner);

    /// Open `src` as `format`, parsing any container header and allocating scratch buffers.
    bool open(ByteSource src, Format format);

    /// Read the next frame, writing PPM pixels directly into `rgbDst` or returning JPEG bytes in `out.jpeg`.
    FrameStatus readNextFrame(uint8_t* rgbDst, uint16_t dstW, uint16_t dstH, Frame& out);

    /// Release all buffers and reset parser state.
    void close();

    /// Return true when a container stream is open.
    bool isOpen() const { return open_; }
    /// Return the active container format.
    Format format() const { return format_; }
    /// Return the container's coded frame width in pixels.
    uint16_t width() const { return width_; }
    /// Return the container's coded frame height in pixels.
    uint16_t height() const { return height_; }
    /// Return the container's native frame rate (frames per second).
    uint8_t nativeFps() const { return nativeFps_; }
    /// Return the number of frames read since open().
    uint32_t frameCount() const { return frameCount_; }
    /// Return the last demux error message, or nullptr when healthy.
    const char* error() const { return error_; }
    /// Return total bytes held by the demuxer's scratch buffers.
    size_t workspaceBytes() const { return work_.bytes() + frame_.bytes(); }

private:
    static constexpr size_t kReadBufBytes = 2048;
    static constexpr size_t kMaxJpegBytes = 131072;
    static constexpr uint16_t kMaxPpmSide = 1024;

    uint8_t* readBuf() { return work_.data(); }

    bool fail(const char* msg);
    bool refillReadBuf();
    int readByte();
    bool readExact(uint8_t* dst, size_t n);
    bool skipBytes(uint64_t n);
    bool skipTo(uint64_t targetPos);
    bool readU32Be(uint32_t& out);
    bool readU32Le(uint32_t& out);
    bool ensureFrameCap(size_t needed);

    bool readPpmToken(char* buf, size_t cap);
    bool readPpmU16(uint16_t& out);
    bool parsePpmDimensions(uint16_t& w, uint16_t& h);
    FrameStatus readPpmFrame(uint8_t* rgbDst, uint16_t dstW, uint16_t dstH, Frame& out);
    bool readPpmPixels(uint8_t* rgbDst, uint16_t dstW, uint16_t dstH, uint16_t srcW, uint16_t srcH);

    bool appendFrameByte(uint8_t b, size_t& len);
    bool appendFrameBytes(const uint8_t* src, size_t n, size_t& len);
    bool findJpegSoi();
    bool copyJpegMarkerPayload(uint8_t marker, size_t& len);
    int readJpegMarkerAfterFf(size_t& len);
    int stepMjpegScan(size_t& len, bool& inScan);
    FrameStatus readMjpegFrame(Frame& out);

    bool readAviChunkHead(uint32_t& id, uint32_t& sz, uint64_t& nextPos);
    bool readAviRiffEnd(uint64_t& riffEnd);
    bool handleAviTopList(uint32_t sz, bool& foundMovi);
    bool handleAviHdrlChunk(uint32_t id, uint32_t sz);
    bool handleAviStrlChunk(uint32_t id, uint32_t sz, bool& isVideoTrack, bool& codecOk);
    bool parseAviHeader();
    bool parseAviHdrl(uint64_t endPos);
    bool parseAviAvih();
    bool parseAviStrl(uint64_t endPos);
    bool parseAviStrh(bool& isVideoTrack, bool& codecOk);
    bool parseAviStrf(bool& codecOk);
    FrameStatus readAviVideoPayload(uint32_t sz, Frame& out);
    FrameStatus readAviFrame(Frame& out);
    static bool isMjpegFourcc(uint32_t fourcc);

    ByteSource src_{};
    ScratchBuffer<uint8_t> work_;   ///< [0..kReadBufBytes) read cache
    ScratchBuffer<uint8_t> frame_;  ///< JPEG frame bytes or PPM scanline scratch

    size_t readPos_ = 0;
    size_t readLen_ = 0;
    uint64_t streamPos_ = 0;
    uint64_t containerEnd_ = 0;
    uint32_t frameCount_ = 0;
    uint32_t frameDelayMs_ = 40;
    uint16_t width_ = 0;
    uint16_t height_ = 0;
    uint8_t nativeFps_ = 25;
    Format format_ = Format::Unknown;
    bool open_ = false;
    const char* error_ = nullptr;
};

}  // namespace mm
