/// Where a light sits on a HUB75 lane canvas, the raster a Pi output's encoder reads.

#pragma once

#include "platform/Hub75Pio.h"   // kHub75PanelsPerLaneMax: the engine's limit, which the card takes

#include <cstdint>

namespace mm {

/// A cell of a HUB75 lane canvas, the raster an encoder reads.
struct CanvasPos {
    uint16_t x = 0;   ///< the column
    uint16_t y = 0;   ///< the row
};

/// Where light `i` of a layout running panel by panel, plain rows inside each, lands: panel `k` is place `k % panelsPerLane` of lane `k / panelsPerLane`, the lanes stacked.
inline CanvasPos laneCanvasPos(uint32_t i, uint16_t rows, uint16_t cols, uint16_t panelsPerLane) {
    const uint32_t perPanel = static_cast<uint32_t>(rows) * cols;
    if (perPanel == 0 || panelsPerLane == 0) return {};
    const uint32_t panel = i / perPanel;
    const uint32_t inPanel = i % perPanel;
    CanvasPos p;
    p.x = static_cast<uint16_t>((panel % panelsPerLane) * cols + inPanel % cols);
    p.y = static_cast<uint16_t>((panel / panelsPerLane) * rows + inPanel / cols);
    return p;
}

/// The most panels in series on one lane a card takes, the engine's limit.
constexpr uint16_t kPanelsPerLaneMax = platform::kHub75PanelsPerLaneMax;

} // namespace mm
