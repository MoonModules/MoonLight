#pragma once

#include "core/services/PictureService.h"
#include "core/services/picture/PictureSource.h"

#include <cstdint>
#include <new>

namespace mm {

/// Built-in Philips PM5544 test card drawn synchronously at prepare time.
class TestPatternSource final : public PictureSource {
public:
    /// Draws synchronously during open() rather than on a worker task.
    bool runsInTask() const override { return false; }
    /// Static test card rather than a live capture source.
    bool isLive() const MM_NONBLOCKING override { return false; }

    /// Allocate the canvas and draw the PM5544 test card into it.
    bool open(PictureSourceHost& host) override;
    /// No transient handles to close.
    void close(PictureSourceHost& /*host*/) override {}

    /// Draw the PM5544 test card into `rgb` (`w` x `h` x 3, top row first).
    static void draw(uint8_t* rgb, uint16_t w, uint16_t h);
};

static_assert(sizeof(TestPatternSource) <= PictureSource::kMaxInlineBytes,
              "TestPatternSource exceeds PictureSource::kMaxInlineBytes");

/// Self-registers the test pattern source on PictureService at static-init.
inline const bool kTestPatternSourceRegistered = PictureService::registerSource(
    "test pattern",
    [](void* storage, MoonModule&) -> PictureSource* { return new (storage) TestPatternSource(); },
    nullptr, 0);

}  // namespace mm
