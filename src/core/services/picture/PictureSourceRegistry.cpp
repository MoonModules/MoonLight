/// Flash-resident registry of picture sources: one entry per source file, zero runtime RAM.
#include "core/services/picture/PictureSourceRegistry.h"

#include "core/services/picture/GifSource.h"
#include "core/services/picture/TestPatternSource.h"
#include "core/services/picture/UsbCaptureSource.h"
#include "core/services/picture/VideoSource.h"
#include "platform/platform_video.h"

#include <new>

namespace mm {

namespace {

bool alwaysAvailable() { return true; }
bool usbVideoAvailable() { return platform::hasUsbVideo; }

PictureSource* makeTestPattern(void* storage, MoonModule&) {
    return new (storage) TestPatternSource();
}

PictureSource* makeGif(void* storage, MoonModule& owner) {
    return new (storage) GifSource(owner);
}

PictureSource* makeUsbCapture(void* storage, MoonModule&) {
    return new (storage) UsbCaptureSource();
}

PictureSource* makeVideo(void* storage, MoonModule& owner) {
    return new (storage) VideoSource(owner);
}

constexpr PictureSourceEntry kPictureSources[kPictureSourceCount] = {
    {"test pattern", &alwaysAvailable,   &makeTestPattern},
    {"gif",          &alwaysAvailable,   &makeGif},
    {"video",        &alwaysAvailable,   &makeVideo},
    {"usb capture",  &usbVideoAvailable, &makeUsbCapture},
};

}  // namespace

const PictureSourceEntry* pictureSourceRegistry(uint8_t& count) {
    count = kPictureSourceCount;
    return kPictureSources;
}

}  // namespace mm
