#pragma once

#include "core/services/picture/PictureSource.h"

#include <cstdint>

namespace mm {

/// Well-known indices in the compiled-in picture source registry.
enum PictureSourceId : uint8_t {
    kPictureSourceTestPattern = 0,
    kPictureSourceGif = 1,
    kPictureSourceVideo = 2,
    kPictureSourceUsbCapture = 3,
    kPictureSourceCount = 4,
};

/// Return the flash-resident table of all compiled picture sources and its entry count.
const PictureSourceEntry* pictureSourceRegistry(uint8_t& count);

}  // namespace mm
