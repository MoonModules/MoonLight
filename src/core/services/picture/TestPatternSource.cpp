/// Philips PM5544 test card picture source, extracted from PictureService into its own source file.
#include "core/services/picture/TestPatternSource.h"
#include "core/util/color.h"

namespace mm {

namespace {

int sixth(float s) {
    const int i = static_cast<int>(s * 6.0f);
    return i < 0 ? 0 : (i > 5 ? 5 : i);
}

RGB bw(bool black) { return black ? RGB{0, 0, 0} : RGB{255, 255, 255}; }
RGB topBox(float s, float t) { return bw(s > 0.30f && s < 0.70f && t > 0.04f); }
RGB shoulders(float s, float) { return bw(s < 0.30f || s > 0.75f); }
RGB steps(float s, float) { return static_cast<int>(s * 10.0f) % 2 ? RGB{0, 0, 0} : RGB{190, 190, 190}; }

RGB colorBars(float s, float) {
    // Yellow, cyan, green, magenta, red, blue: the bars at three quarters of full saturation.
    static constexpr RGB kBars[6] = {
        {190, 190, 50}, {80, 190, 190}, {80, 190, 60},
        {180, 60, 190}, {180, 40, 30}, {0, 30, 190}
    };
    return kBars[sixth(s)];
}

RGB crossLines(float s, float t) {
    const float fs = s * 12.0f;
    return bw(!(fs - static_cast<float>(static_cast<int>(fs)) < 0.06f || (t > 0.545f && t < 0.555f)));
}

RGB gratings(float s, float) {
    // Five gratings of rising frequency, the resolution wedges.
    if (s < 0.1f || s >= 0.9f) return RGB{0, 0, 0};
    const int g = static_cast<int>((s - 0.1f) / 0.16f);
    const float phase = (s - 0.1f - g * 0.16f) / 0.16f * static_cast<float>(3 + 2 * g);
    return bw(phase - static_cast<float>(static_cast<int>(phase)) >= 0.5f);
}

RGB grayRamp(float s, float) {
    static constexpr uint8_t kSteps[6] = {0, 50, 100, 150, 200, 255};
    const uint8_t v = kSteps[sixth(s)];
    return RGB{v, v, v};
}

RGB lowerBox(float s, float) { return bw(s > 0.25f && s < 0.75f); }

bool onGridLine(float g, float lineFrac) {
    return g - static_cast<float>(static_cast<int>(g < 0 ? g - 1 : g)) < lineFrac;
}

bool sideBlock(float gx, float gy, RGB& out) {
    static constexpr RGB kOuter[2][2] = {{{80, 160, 140}, {160, 160, 90}}, {{160, 80, 110}, {100, 80, 160}}};
    static constexpr RGB kInner[2] = {{70, 130, 160}, {160, 110, 80}};
    const float ax = gx < 0 ? -gx : gx;
    if (ax < 5.0f || ax >= 7.0f || gy <= -5.0f || gy >= 5.0f) return false;
    const int bottom = gy >= 0, right = gx >= 0;
    if (ax >= 6.0f) { out = kOuter[bottom][right]; return true; }
    if (gy > -3.0f && gy < 3.0f) return false;
    out = kInner[bottom];
    return true;
}

RGB cardBackground(float gx, float gy, float lineFrac) {
    RGB block;
    if (sideBlock(gx, gy, block)) return block;
    return onGridLine(gx, lineFrac) || onGridLine(gy, lineFrac) ? RGB{230, 230, 230} : RGB{128, 128, 128};
}

RGB cardCircle(float s, float t) {
    if (s > 0.47f && s < 0.53f && t > 0.38f && t < 0.72f) return RGB{0, 0, 0};
    struct Band { float until; RGB (*draw)(float s, float t); };
    static constexpr Band kBands[] = {
        {0.125f, topBox}, {0.25f, shoulders}, {0.33f, steps}, {0.50f, colorBars},
        {0.60f, crossLines}, {0.75f, gratings}, {0.82f, grayRamp}, {0.91f, lowerBox}
    };
    for (const Band& b : kBands) if (t < b.until) return b.draw(s, t);
    return (s > 0.45f && s < 0.55f) ? RGB{180, 40, 30} : RGB{190, 190, 50};
}

}  // namespace

void TestPatternSource::draw(uint8_t* rgb, uint16_t w, uint16_t h) {
    const float cx = w / 2.0f, cy = h / 2.0f;
    const float r = 0.44f * (w < h * 4 / 3 ? w * 0.75f : h);
    const float sq = 2.0f * r / 12.0f;
    const float line = sq / 12.0f > 1.0f ? sq / 12.0f : 1.0f;
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            const float px = x + 0.5f, py = y + 0.5f;
            const float dx = px - cx, dy = py - cy;
            uint8_t* out = rgb + (y * w + x) * 3;
            const RGB c = dx * dx + dy * dy <= r * r
                              ? cardCircle((dx + r) / (2 * r), (dy + r) / (2 * r))
                              : cardBackground(dx / sq, dy / sq, line / sq);
            out[0] = c.r;
            out[1] = c.g;
            out[2] = c.b;
        }
    }
}

bool TestPatternSource::open(PictureSourceHost& host) {
    const uint16_t w = host.targetWidth();
    const uint16_t h = host.targetHeight();
    if (!host.prepareBuffers(w, h, /*writerTask=*/false)) return false;
    draw(host.frontBuffer(), w, h);
    return true;
}

}  // namespace mm
