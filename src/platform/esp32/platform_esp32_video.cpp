/// ESP32 JPEG frame decoding for local MJPEG / AVI / MJPEG-MP4 video files.
///
/// Uses silicon ROM TJpgDec (`rom/tjpgd.h`) on ESP32-S3 / ESP32 / C3 / C5 / C6 / S31 (zero flash cost,
/// ~3.5 KB work RAM, native 1/1..1/8 DCT downscaling directly into the RGB888 destination buffer with no
/// full-frame intermediate allocation), and the hardware JPEG engine (`driver/jpeg_decode.h`) on ESP32-P4.
#include "platform/platform_heap.h"
#include "platform/platform_video.h"

#include "sdkconfig.h"

#include <cstring>

#if defined(CONFIG_IDF_TARGET_ESP32) || defined(CONFIG_IDF_TARGET_ESP32S3) || defined(CONFIG_IDF_TARGET_ESP32C3) \
    || defined(CONFIG_IDF_TARGET_ESP32C5) || defined(CONFIG_IDF_TARGET_ESP32C6) || defined(CONFIG_IDF_TARGET_ESP32C61) \
    || defined(CONFIG_IDF_TARGET_ESP32S31)
#define MM_HAS_ROM_TJPGD 1
#if defined(CONFIG_IDF_TARGET_ESP32S3)
#include "esp32s3/rom/tjpgd.h"
#elif defined(CONFIG_IDF_TARGET_ESP32)
#include "esp32/rom/tjpgd.h"
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
#include "esp32c3/rom/tjpgd.h"
#elif defined(CONFIG_IDF_TARGET_ESP32C5)
#include "esp32c5/rom/tjpgd.h"
#elif defined(CONFIG_IDF_TARGET_ESP32C6)
#include "esp32c6/rom/tjpgd.h"
#elif defined(CONFIG_IDF_TARGET_ESP32C61)
#include "esp32c61/rom/tjpgd.h"
#elif defined(CONFIG_IDF_TARGET_ESP32S31)
#include "esp32s31/rom/tjpgd.h"
#endif
#elif defined(CONFIG_IDF_TARGET_ESP32P4)
#define MM_HAS_P4_HW_JPEG 1
#include "driver/jpeg_decode.h"
#include "platform/esp32/platform_esp32_heap.h"
#include "platform/usbvideo_frames.h"
#endif

namespace mm::platform {

// Embedded targets have no ffmpeg subprocess; VideoSource uses pure-core VideoDemux + jpegDecodeRgb.
bool videoFileDecoderAvailable() { return false; }
bool videoFileOpen(VideoFileHandle&, const char*, uint16_t, uint16_t, uint8_t&) { return false; }
VideoFrameStatus videoFileReadFrame(VideoFileHandle&, uint8_t*, size_t) { return VideoFrameStatus::Error; }
void videoFileClose(VideoFileHandle&) {}
const char* videoFileLastError() { return nullptr; }

#if defined(MM_HAS_ROM_TJPGD)

namespace {

constexpr size_t kTjpgdWorkBytes = 3584;

struct TjpgdSession {
    const uint8_t* src = nullptr;
    size_t srcLen = 0;
    size_t srcPos = 0;
    uint8_t* dst = nullptr;
    uint16_t dstW = 0;
    uint16_t dstH = 0;
    uint16_t decW = 0;
    uint16_t decH = 0;
};

UINT tjpgdInput(JDEC* jd, BYTE* buf, UINT nbyte) {
    auto* s = static_cast<TjpgdSession*>(jd->device);
    const size_t avail = s->srcLen - s->srcPos;
    const size_t take = static_cast<size_t>(nbyte) < avail ? static_cast<size_t>(nbyte) : avail;
    if (buf && take > 0) std::memcpy(buf, s->src + s->srcPos, take);
    s->srcPos += take;
    return static_cast<UINT>(take);
}

uint16_t mapRangeStart(uint32_t decCoord, uint16_t dstSize, uint16_t decSize) {
    const uint32_t v = (decCoord * dstSize + decSize - 1u) / decSize;
    return v < dstSize ? static_cast<uint16_t>(v) : dstSize;
}

UINT tjpgdOutput(JDEC* jd, void* bitmap, JRECT* rect) {
    auto* s = static_cast<TjpgdSession*>(jd->device);
    const auto* rgb = static_cast<const uint8_t*>(bitmap);
    const uint16_t rw = static_cast<uint16_t>(rect->right - rect->left + 1u);

    const uint16_t oyLo = mapRangeStart(rect->top, s->dstH, s->decH);
    const uint16_t oyHi = mapRangeStart(static_cast<uint32_t>(rect->bottom) + 1u, s->dstH, s->decH);
    const uint16_t oxLo = mapRangeStart(rect->left, s->dstW, s->decW);
    const uint16_t oxHi = mapRangeStart(static_cast<uint32_t>(rect->right) + 1u, s->dstW, s->decW);

    for (uint16_t oy = oyLo; oy < oyHi; oy++) {
        uint32_t sy = (static_cast<uint32_t>(oy) * s->decH) / s->dstH;
        if (sy < rect->top) sy = rect->top;
        if (sy > rect->bottom) sy = rect->bottom;
        const uint8_t* srcRow = rgb + static_cast<size_t>(sy - rect->top) * rw * 3u;
        uint8_t* dstRow = s->dst + static_cast<size_t>(oy) * s->dstW * 3u;
        for (uint16_t ox = oxLo; ox < oxHi; ox++) {
            uint32_t sx = (static_cast<uint32_t>(ox) * s->decW) / s->dstW;
            if (sx < rect->left) sx = rect->left;
            if (sx > rect->right) sx = rect->right;
            const uint8_t* px = srcRow + static_cast<size_t>(sx - rect->left) * 3u;
            uint8_t* out = dstRow + static_cast<size_t>(ox) * 3u;
            out[0] = px[0];
            out[1] = px[1];
            out[2] = px[2];
        }
    }
    return 1;
}

uint8_t pickTjpgdScale(uint16_t srcW, uint16_t srcH, uint16_t dstW, uint16_t dstH) {
    uint8_t scale = 0;
    while (scale < 3 && (srcW >> (scale + 1)) >= dstW && (srcH >> (scale + 1)) >= dstH) {
        scale++;
    }
    return scale;
}

bool validJpegRequest(const uint8_t* jpeg, size_t jpegLen, const uint8_t* dst, uint16_t maxW, uint16_t maxH) {
    return jpeg && jpegLen >= 4 && dst && maxW > 0 && maxH > 0;
}

}  // namespace

bool jpegDecoderAvailable() { return true; }

bool jpegDecodeRgb(const uint8_t* jpeg, size_t jpegLen,
                   uint8_t* dst, uint16_t maxW, uint16_t maxH,
                   uint16_t& outW, uint16_t& outH) {
    if (!validJpegRequest(jpeg, jpegLen, dst, maxW, maxH)) return false;
    void* pool = platform::alloc(kTjpgdWorkBytes);
    if (!pool) return false;

    TjpgdSession session{jpeg, jpegLen, 0, dst, maxW, maxH, 0, 0};
    JDEC jdec{};
    const JRESULT prep = jd_prepare(&jdec, &tjpgdInput, pool, kTjpgdWorkBytes, &session);
    if (prep != JDR_OK || jdec.width == 0 || jdec.height == 0) {
        platform::free(pool);
        return false;
    }
    const uint8_t scale = pickTjpgdScale(static_cast<uint16_t>(jdec.width),
                                         static_cast<uint16_t>(jdec.height), maxW, maxH);
    const uint16_t decW = static_cast<uint16_t>(jdec.width >> scale);
    const uint16_t decH = static_cast<uint16_t>(jdec.height >> scale);
    session.decW = decW ? decW : 1;
    session.decH = decH ? decH : 1;

    const JRESULT dec = jd_decomp(&jdec, &tjpgdOutput, scale);
    platform::free(pool);
    if (dec != JDR_OK) return false;
    outW = maxW;
    outH = maxH;
    return true;
}

#elif defined(MM_HAS_P4_HW_JPEG)

bool jpegDecoderAvailable() { return true; }

bool jpegDecodeRgb(const uint8_t* jpeg, size_t jpegLen,
                   uint8_t* dst, uint16_t maxW, uint16_t maxH,
                   uint16_t& outW, uint16_t& outH) {
    usbvideo::JpegShape shape{};
    if (!usbvideo::jpegShape(jpeg, jpegLen, shape)) return false;

    jpeg_decode_engine_cfg_t engCfg = {};
    engCfg.timeout_ms = 200;
    jpeg_decoder_handle_t eng = nullptr;
    if (jpeg_new_decoder_engine(&engCfg, &eng) != ESP_OK) return false;

    jpeg_decode_memory_alloc_cfg_t inCfg = {};
    inCfg.buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER;
    size_t inCap = 0;
    auto* inBuf = static_cast<uint8_t*>(adoptCaps(jpeg_alloc_decoder_mem(jpegLen, &inCfg, &inCap)));

    const uint32_t padW = usbvideo::alignUp(shape.width, shape.mcuW);
    const uint32_t padH = usbvideo::alignUp(shape.height, shape.mcuH);
    jpeg_decode_memory_alloc_cfg_t outCfg = {};
    outCfg.buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER;
    size_t outCap = 0;
    auto* rgbBuf = static_cast<uint8_t*>(adoptCaps(jpeg_alloc_decoder_mem(padW * padH * 3u, &outCfg, &outCap)));

    bool ok = false;
    if (inBuf && rgbBuf) {
        std::memcpy(inBuf, jpeg, jpegLen);
        jpeg_decode_cfg_t decCfg = {};
        decCfg.output_format = JPEG_DECODE_OUT_FORMAT_RGB888;
        decCfg.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_RGB;
        uint32_t outSize = 0;
        if (jpeg_decoder_process(eng, &decCfg, inBuf, static_cast<uint32_t>(jpegLen),
                                 rgbBuf, static_cast<uint32_t>(outCap), &outSize) == ESP_OK) {
            const size_t stride = usbvideo::strideFor(shape.width, shape.height, shape.mcuW, shape.mcuH, outSize);
            if (stride > 0) {
                usbvideo::areaAverage(rgbBuf, stride, shape.width, shape.height, Sink{dst, maxW, maxH, 0});
                outW = maxW;
                outH = maxH;
                ok = true;
            }
        }
    }
    freeCaps(inBuf);
    freeCaps(rgbBuf);
    jpeg_del_decoder_engine(eng);
    return ok;
}

#else

bool jpegDecoderAvailable() { return false; }
bool jpegDecodeRgb(const uint8_t*, size_t, uint8_t*, uint16_t, uint16_t, uint16_t&, uint16_t&) { return false; }

#endif

}  // namespace mm::platform
