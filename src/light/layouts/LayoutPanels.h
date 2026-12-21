#pragma once

#include "core/util/ScratchBuffer.h"
#include "light/util/light_types.h"

#include <cstddef>
#include <cstdint>

namespace mm {

/// One physical panel's light span and declared or inferred grid geometry, recorded during Layouts::prepare().
struct LayoutPanel {
    nrOfLightsType start = 0;   ///< first physical light index of this panel
    nrOfLightsType count = 0;   ///< total slots (lights and gaps) in this panel
    uint16_t rowLen = 0;        ///< physical columns, declared or inferred from the first run
    uint16_t rows = 0;          ///< rows: count / rowLen when rectangular, else 0
    bool plainRows = false;     ///< declared row-major or inferred from perpendicular unit steps
    uint16_t declaredCols = 0;  ///< columns beginPanel() declared, 0 when inferred
    uint16_t declaredRows = 0;  ///< rows beginPanel() declared, 0 when inferred
};

/// Single-pass recorder used by Layouts::prepare() to measure both the bounding box and every panel's geometry.
///
/// Both `addLight` and `addGap` feed `onSlot`, so a masked corner pixel carrying its real grid position still sets the origin and row step. `onNextPanel` is a no-op on zero lights since the previous marker.
class PanelRecorder {
public:
    /// Bind the recorder to the container's ScratchBuffer, which it fills from entry 0.
    explicit PanelRecorder(ScratchBuffer<LayoutPanel>& out) : out_(out) {}

    /// Record one emitted slot (light or gap) at physical index `idx` and grid position `(x, y, z)`.
    void onSlot(nrOfLightsType idx, lengthType x, lengthType y, lengthType z) {
        growExtent(x, y, z);
        const uint32_t j = curCount_++;
        if (j == 0) {
            beginPanel(idx, x, y, z);
            return;
        }
        if (j == 1) {
            setRowAxis(x, y, z);
            return;
        }
        if (alongOk_) checkNextSlot(j, x, y, z);
    }

    /// The script promises physical row order. Logical coordinates still determine the wall bounds.
    void onBeginPanel(uint16_t cols, uint16_t rows) {
        onNextPanel();
        hasMarkers_ = true;
        declared_ = true;
        colsDeclared_ = cols;
        rowsDeclared_ = rows;
    }

    /// Close the current panel on an explicit `nextPanel()` marker; an empty run is ignored unless a declaration opened it, which a driver then names.
    void onNextPanel() {
        if (curCount_ == 0 && !declared_) return;
        hasMarkers_ = true;
        closeCurrent();
    }

    /// Flush any trailing lights after the last marker (or the whole layout when unmarked).
    void finish() {
        closeCurrent();
        if (panelCount_ == 0) out_.resize(0);
    }

    /// The bounding box of every slot seen.
    Coord3D extent() const {
        if (!anySlot_) return Coord3D{0, 0, 0};
        return Coord3D{static_cast<lengthType>(maxX_ + 1), static_cast<lengthType>(maxY_ + 1), static_cast<lengthType>(maxZ_ + 1)};
    }
    /// How many non-empty panels were recorded.
    size_t panelCount() const { return complete_ ? panelCount_ : 0; }
    /// Whether every panel record fit in the buffer.
    bool complete() const { return complete_; }
    /// Whether at least one non-empty `nextPanel()` marker was seen.
    bool hasMarkers() const { return hasMarkers_; }

private:
    /// Expand the recorded bounding box to include `(x, y, z)`.
    void growExtent(lengthType x, lengthType y, lengthType z) {
        if (x > maxX_) maxX_ = x;
        if (y > maxY_) maxY_ = y;
        if (z > maxZ_) maxZ_ = z;
        anySlot_ = true;
    }

    /// Initialize state for the first slot of a panel run.
    void beginPanel(nrOfLightsType idx, lengthType x, lengthType y, lengthType z) {
        curStart_ = idx;
        ox_ = x; oy_ = y; oz_ = z;
        rowLen_ = 0;
        alongOk_ = true;
        stepOk_ = true;
        downOk_ = false;
    }

    /// Infer the panel's primary row step vector from slot 1.
    void setRowAxis(lengthType x, lengthType y, lengthType z) {
        ux_ = x - ox_;
        uy_ = y - oy_;
        alongOk_ = (z == oz_) && unitStep(ux_, uy_);
        stepOk_ = alongOk_;
    }

    /// Advance row-length inference or verify every subsequent row's grid coordinates.
    void checkNextSlot(uint32_t j, lengthType x, lengthType y, lengthType z) {
        if (rowLen_ == 0) {
            if (isAt(x, y, z, static_cast<int32_t>(j), 0)) return;
            rowLen_ = j <= 0xFFFFu ? static_cast<uint16_t>(j) : 0;
            vx_ = x - ox_;
            vy_ = y - oy_;
            downOk_ = rowLen_ > 0 && (z == oz_) && unitStep(vx_, vy_) && (ux_ * vx_ + uy_ * vy_ == 0);
            if (!downOk_) stepOk_ = false;
            return;
        }
        if (!stepOk_) return;
        const int32_t col = static_cast<int32_t>(j % rowLen_);
        const int32_t row = static_cast<int32_t>(j / rowLen_);
        if (!isAt(x, y, z, col, row)) stepOk_ = false;
    }

    /// Whether `(x, y, z)` lands on `(col, row)` in the panel's inferred basis.
    bool isAt(lengthType x, lengthType y, lengthType z, int32_t col, int32_t row) const {
        return z == oz_ && x == ox_ + col * ux_ + row * vx_ && y == oy_ + col * uy_ + row * vy_;
    }

    /// Finalize the open panel run and append it to `out_`.
    void closeCurrent() {
        if (curCount_ == 0 && !declared_) return;
        LayoutPanel p;
        // An empty declared panel starts where the previous one ended.
        p.start = curCount_ ? curStart_ : panelCount_ ? out_[panelCount_ - 1].start + out_[panelCount_ - 1].count : 0;
        p.count = static_cast<nrOfLightsType>(curCount_);
        if (declared_) {
            // A mismatched span keeps rows 0, so a driver clocks no partial panel and its message names the declared size.
            p.declaredCols = colsDeclared_;
            p.declaredRows = rowsDeclared_;
            if (uint32_t(colsDeclared_) * rowsDeclared_ == curCount_) {
                p.rowLen = colsDeclared_;
                p.rows = rowsDeclared_;
                p.plainRows = true;
            }
            declared_ = false;
        } else if (alongOk_) finishGrid(p);
        if (complete_) {
            if (out_.ensure(panelCount_ + 1)) out_[panelCount_++] = p;
            else complete_ = false;
        }
        curCount_ = 0;
    }

    /// Compute `rowLen`, `rows`, and `plainRows` for a grid-aligned panel run.
    void finishGrid(LayoutPanel& p) const {
        if (rowLen_ == 0) {
            p.rowLen = curCount_ <= 0xFFFFu ? static_cast<uint16_t>(curCount_) : 0;
            p.rows = p.rowLen > 0 ? 1 : 0;
            p.plainRows = stepOk_ && p.rowLen > 0;
            return;
        }
        p.rowLen = rowLen_;
        if (curCount_ % rowLen_ != 0) return;
        const uint32_t r = curCount_ / rowLen_;
        p.rows = r <= 0xFFFFu ? static_cast<uint16_t>(r) : 0;
        p.plainRows = stepOk_ && downOk_ && p.rows > 0;
    }

    /// One unit step along x or y, in either direction.
    static bool unitStep(int32_t dx, int32_t dy) {
        return (dx == 0 && (dy == 1 || dy == -1)) || (dy == 0 && (dx == 1 || dx == -1));
    }

    ScratchBuffer<LayoutPanel>& out_;
    size_t panelCount_ = 0;
    bool complete_ = true;
    bool hasMarkers_ = false;
    bool anySlot_ = false;
    lengthType maxX_ = 0, maxY_ = 0, maxZ_ = 0;

    nrOfLightsType curStart_ = 0;
    uint32_t curCount_ = 0;
    int32_t ox_ = 0, oy_ = 0, oz_ = 0;
    int32_t ux_ = 0, uy_ = 0;
    int32_t vx_ = 0, vy_ = 0;
    bool declared_ = false;
    uint16_t colsDeclared_ = 0;
    uint16_t rowsDeclared_ = 0;
    uint16_t rowLen_ = 0;
    bool alongOk_ = false;
    bool stepOk_ = false;
    bool downOk_ = false;
};

} // namespace mm
