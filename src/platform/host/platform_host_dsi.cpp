/// The host stand-in for a MIPI-DSI panel: it records the frame the driver handed over, so the depth, the turn and the fit are pinned on the host.

#include "platform/platform_video.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace mm::platform {

namespace {

bool open_ = false;
DsiFormat format_ = DsiFormat::Rgb565;
std::vector<uint8_t> frame_;
uint16_t width_ = 0;
uint16_t height_ = 0;
uint8_t turn_ = 1;
bool fit_ = true;
size_t frames_ = 0;
int refuse_ = 0;
bool holdClose_ = false;

}  // namespace

bool dsiOpen(uint8_t panel, DsiFormat format, int resetPin, int backlightPin) {
    if (holdClose_) return false;
    dsiClose();
    if (panel >= kDsiPanelCount || resetPin < 0 || backlightPin < 0) return false;
    if (!dsiBusClaim(kDsiOwner)) return false;
    open_ = true;
    format_ = format;
    return true;
}

void dsiClose() {
    if (holdClose_) return;
    open_ = false;
    frame_.clear();
    width_ = height_ = 0;
    frames_ = 0;
    refuse_ = 0;
    dsiBusRelease(kDsiOwner);
}

bool dsiWrite(const uint8_t* rgb, uint16_t w, uint16_t h, uint8_t clockwiseQuarter, bool fit) MM_NONBLOCKING {
    if (!open_ || !rgb || w == 0 || h == 0) return false;
    if (refuse_ > 0) { refuse_--; return false; }
    const size_t bytes = static_cast<size_t>(w) * h * 3;
    frame_.assign(rgb, rgb + bytes);
    width_ = w;
    height_ = h;
    turn_ = clockwiseQuarter;
    fit_ = fit;
    frames_++;
    return true;
}

bool dsiUp() MM_NONBLOCKING { return open_; }

int dsiTestFormat() { return open_ ? static_cast<int>(format_) : -1; }
size_t dsiTestFrameCount() { return frames_; }
uint16_t dsiTestFrameWidth() { return width_; }
uint16_t dsiTestFrameHeight() { return height_; }
uint8_t dsiTestTurn() { return turn_; }
bool dsiTestFrameFit() { return fit_; }
const uint8_t* dsiTestFrameData() { return frame_.empty() ? nullptr : frame_.data(); }
void dsiTestHoldClose(bool hold) { holdClose_ = hold; }
void dsiTestClear() { holdClose_ = false; dsiClose(); }
void dsiTestRefuse(int n) { refuse_ = n; }

}  // namespace mm::platform
