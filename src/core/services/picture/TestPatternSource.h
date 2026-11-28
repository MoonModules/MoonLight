#pragma once

#include "core/services/picture/PictureSource.h"

#include <cstdint>

namespace mm {

/// Built-in Philips PM5544 test card drawn synchronously at prepare time.
class TestPatternSource final : public PictureSource {
public:
    bool runsInTask() const override { return false; }
    bool isLive() const override { return false; }

    bool open(PictureSourceHost& host) override;
    void close(PictureSourceHost& /*host*/) override {}

    /// Draw the PM5544 test card into `rgb` (`w` x `h` x 3, top row first).
    static void draw(uint8_t* rgb, uint16_t w, uint16_t h);
};

static_assert(sizeof(TestPatternSource) <= PictureSource::kMaxInlineBytes,
              "TestPatternSource exceeds PictureSource::kMaxInlineBytes");

}  // namespace mm
