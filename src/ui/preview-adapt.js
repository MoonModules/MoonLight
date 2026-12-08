// The preview's resolution controller and the table arithmetic it relies on, pure and unit-tested in
// test/js/preview-adapt.test.mjs. The controller is a function over 2-second windows. It reads ONE signal: the device's own drops counter (each 0x02
// frame reports how many frames were discarded at the source since the last delivered one). Drops
// are ground truth for "the link cannot carry frames this big at this rate", so there is nothing
// to probe and nothing to guess:
//
//   START COARSE (slow start, as TCP and ABR players do): the first request asks for 1/8 detail, a
//   frame small enough for any link, and the refine rule below walks it up while frames arrive.
//   The reached stride survives a reconnect (resumePullState). A new page or a new layout starts
//   coarse and then moves to the light count the link last carried (budgetStride), the measured
//   throughput a video player keeps rather than the quality level it reached. Full detail measures
//   the layout, not the link, so it only raises that count (nextBudget).
//   COARSEN while drops persist, or when a visible tab's window is silent (a stuck link is congestion).
//   One window with drops is a hiccup and keeps the detail; two in a row (or a window where more
//   frames were dropped than delivered) halves it.
//   REFINE after enough clean windows, one rung at a time. A refine that brings the drops back is
//   taken back, and the next attempt waits twice as long (exponential backoff, capped), the
//   abandon-fast retry-slowly rule ABR players use against oscillation.
//
// A renderer-limited device (a heavy effect at 6 fps) delivers every frame it makes: zero drops,
// full detail, correctly held. targetFps stays outside this function: it is the rate half of
// the standing request, and rate and size meet only at the device's send slot.
//
// The fourth argument of nextPullState is the coarsest stride that still keeps 576 lights (24 by 24),
// the same count for a strip, a panel or a cube. Past that the sample is a few tiles, so the rate
// falls instead. A caller that omits the argument leaves the cap at 64.

const START_STRIDE = 8;
const DETAIL_LIGHTS = 576;   // lights kept, 24 by 24; fewer and the preview stops resembling the layout

/// The lights an identity-mapped box whose largest coordinates are bx, by, bz keeps at stride `s`, exactly.
export function latticeCount(bx, by, bz, s) {
    return (Math.floor(bx / s) + 1) * (Math.floor(by / s) + 1) * (Math.floor(bz / s) + 1);
}

/// The lights a layout of `count` lights at stride `finest`, in a box whose largest coordinates are bx, by, bz, keeps at stride `s`: the box's lattice at the layout's density, exact on an identity lattice (`finest` 1).
export function countAtStride(count, finest, bx, by, bz) {
    const base = latticeCount(bx, by, bz, finest >= 1 ? finest : 1);
    return (s) => count * latticeCount(bx, by, bz, s) / base;
}

/// The lights the browser holds at most: past it an identity box draws a coarser lattice and a mapped list its coarsest-first prefix.
export const MAX_HELD_LIGHTS = 1 << 20;

/// The finest power-of-two stride whose lattice of a box with largest coordinates bx, by, bz stays within MAX_HELD_LIGHTS.
export function heldStride(bx, by, bz) {
    let s = 1;
    while (latticeCount(bx, by, bz, s) > MAX_HELD_LIGHTS) s *= 2;
    return s;
}

/// Coarsest power-of-two stride that still keeps DETAIL_LIGHTS, `countAt(s)` giving the lights at stride s. No table yet keeps the link cap.
export function detailStrideCap(countAt) {
    if (!countAt) return 64;
    let cap = 1;
    while (cap < 64 && countAt(cap * 2) >= DETAIL_LIGHTS) cap *= 2;
    return cap;
}

export function initialPullState() {
    return {
        stride: START_STRIDE,  // the detail this client requests (1 = full, halved per coarsen, cap 64)
        dropRun: 0,       // consecutive windows that saw drops
        cleanRun: 0,      // consecutive windows without drops
        refineWait: 2,    // clean windows required before the next refine try (backs off 2x)
        sinceRefine: -1,  // windows since the last refine (-1 = none pending judgment)
        request: false,   // this transition wants a new standing request announced
    };
}

/// The finest power-of-two stride up to `cap` whose frame stays within `budget` lights, `countAt(s)` giving the lights at stride s, `cap` when none does. A missing or hand-edited budget keeps `stride`.
export function budgetStride(countAt, stride, budget, cap = 64) {
    const b = Number(budget);
    if (!Number.isInteger(b) || b < 1 || !countAt || !(stride >= 1)) return stride;
    let s = 1;
    while (s < cap && countAt(s) > b) s *= 2;
    return s;
}

/// The budget after a clean window of `count` lights at `stride`: full detail measures the layout, not the link, so it only raises the budget; a coarser window is what the link carried.
export function nextBudget(budget, count, stride) {
    return stride === 1 ? Math.max(Number(budget) || 0, count) : count;
}

/// A new canvas or a new connection restarts the verdict counters and keeps the detail reached, at most the starting stride, so silence before a first layout costs no slow climb.
export function resumePullState(st) {
    return { ...initialPullState(), stride: Math.min(st.stride, START_STRIDE), refineWait: st.refineWait };
}

export function nextPullState(st, delivered, dropped, cap = 64) {
    const limit = cap >= 1 && cap <= 64 ? cap : 64;
    const s = { ...st, request: false };
    // A refine done within the last two windows is what brought back silence or drops: the next attempt waits twice as long.
    const failedRefine = s.sinceRefine >= 0 && s.sinceRefine < 2;
    // A silent window (0 delivered, 0 dropped) is a link too slow to carry even one frame: it coarsens at once, and the refine rule walks back up when frames return.
    if (delivered === 0 && dropped === 0) {
        if (failedRefine) s.refineWait = Math.min(32, s.refineWait * 2);
        s.cleanRun = 0;
        s.dropRun = 0;
        s.sinceRefine = -1;
        if (s.stride < limit) { s.stride *= 2; s.request = true; }
        return s;
    }
    // Grade the window by drop RATIO, not presence: a couple of skipped slots per window is the
    // sender's normal pacing jitter (a frame occasionally not drained by its slot), not
    // congestion, and coarsening on it made a healthy WiFi link wander (bench). HEAVY = more
    // dropped than delivered; DIRTY = a quarter or more; anything less is trace.
    const heavy = dropped >= Math.max(1, delivered);
    const dirty = dropped * 4 >= Math.max(1, delivered);
    if (dirty) {
        s.cleanRun = 0;
        s.dropRun++;
        // A failed refine is taken back at once.
        if (failedRefine || s.dropRun >= 2 || heavy) {
            if (s.stride < limit) { s.stride *= 2; s.request = true; }
            if (failedRefine) s.refineWait = Math.min(32, s.refineWait * 2);
            s.dropRun = 0;
            s.sinceRefine = -1;
        }
    } else if (dropped > 0) {
        // Trace drops: pressure exists but not enough to act on. Hold the refine clock (walking
        // finer INTO pressure would fail) without counting toward a coarsen.
        s.cleanRun = 0;
        s.dropRun = 0;
        if (s.sinceRefine >= 0) s.sinceRefine++;
    } else {
        s.dropRun = 0;
        s.cleanRun++;
        if (s.sinceRefine >= 0) s.sinceRefine++;
        if (s.sinceRefine >= 4) { s.sinceRefine = -1; s.refineWait = 2; }  // the refine held: forgiven
        if (s.stride > 1 && s.cleanRun >= s.refineWait && s.sinceRefine < 0) {
            s.stride >>= 1;
            s.cleanRun = 0;
            s.sinceRefine = 0;
            s.request = true;
        }
    }
    return s;
}

// The position side: where each light sits, and which frame color it takes at a coarser stride.

/// An identity-mapped layer's points at `stride`, as the device walks them: z, then y, then x,
/// every stride-th light of a box whose largest coordinates are bx, by, bz.
export function identityPositions(bx, by, bz, stride) {
    const s = stride >= 1 ? stride : 1;
    const pos = new Uint16Array(latticeCount(bx, by, bz, s) * 3);
    let at = 0;
    for (let z = 0; z <= bz; z += s)
        for (let y = 0; y <= by; y += s)
            for (let x = 0; x <= bx; x += s) { pos[at++] = x; pos[at++] = y; pos[at++] = z; }
    return pos;
}

/// Where lattice point `k` at stride `s` sits among the lattice points at stride `ds` (1: the full z, y, x list) of a box whose largest coordinates are `box`; a point off that lattice is UNMAPPED.
export function latticePointIndex(k, box, s, ds = 1) {
    const cx = Math.floor(box.x / s) + 1, cy = Math.floor(box.y / s) + 1;
    const x = (k % cx) * s, y = (Math.floor(k / cx) % cy) * s, z = Math.floor(k / (cx * cy)) * s;
    if (x % ds || y % ds || z % ds) return UNMAPPED;
    const dx = Math.floor(box.x / ds) + 1, dy = Math.floor(box.y / ds) + 1;
    return ((z / ds) * dy + y / ds) * dx + x / ds;
}

/// A light with no kept light near it, or whose leader lies past the known positions, draws dark rather than borrowing color 0.
export const UNMAPPED = 0xffffffff;

/// Fresh leader state for a layout of `total` lights.
export function newLeaders(total) {
    return { map: new Uint32Array(total), stride: 0, count: -1, done: 0, slot: null };
}

/// Which frame color each of the first `known` positions takes, written to `L.map`. A frame at `stride` colors the
/// first `count` positions of a mapped list (the device orders it coarsest level first), or the z, y, x lattice of an
/// identity box whose largest coordinates are `box`; every other light takes the color of the kept light at the
/// corner of its block, or on a sparse layout whose corner is empty, of the nearest kept corner of its cell, else of the cells around it.
/// `L` keeps the work, so each new chunk costs only its own positions, and a frame costs one lookup per light.
export function extendLeaders(L, pos, known, identity, box, stride, count) {
    const s = stride >= 1 ? stride : 1;
    if (L.stride !== s || L.count !== count) { L.stride = s; L.count = count; L.done = 0; L.slot = null; }
    if (identity) {
        const cx = Math.floor(box.x / s) + 1, cy = Math.floor(box.y / s) + 1;
        for (let i = L.done; i < known; i++) {
            const k = (Math.floor(pos[i * 3 + 2] / s) * cy + Math.floor(pos[i * 3 + 1] / s)) * cx + Math.floor(pos[i * 3] / s);
            L.map[i] = k < count ? k : UNMAPPED;
        }
    } else {
        // A kept light leads its own block; the prefix it lives in is known before any light past it.
        const key = (x, y, z) => x + y * 65536 + z * 4294967296;
        for (let i = L.done; i < known; i++) {
            if (i < count) { L.map[i] = i; continue; }
            if (!L.slot) {
                L.slot = new Map();
                for (let j = 0; j < count; j++) L.slot.set(key(pos[j * 3], pos[j * 3 + 1], pos[j * 3 + 2]), j);
            }
            const x = pos[i * 3], y = pos[i * 3 + 1], z = pos[i * 3 + 2];
            const cx = x - x % s, cy = y - y % s, cz = z - z % s;
            let k = L.slot.get(key(cx, cy, cz));
            // An empty corner: the nearest kept corner of the light's own cell, else of the ring of cells around it.
            for (let lo = 0, hi = 1; k === undefined && lo >= -1; lo--, hi++) {
                let best = Infinity;
                for (let a = lo; a <= hi; a++) for (let b = lo; b <= hi; b++) for (let c = lo; c <= hi; c++) {
                    const qx = cx + a * s, qy = cy + b * s, qz = cz + c * s;
                    if (qx < 0 || qy < 0 || qz < 0) continue;
                    const j = L.slot.get(key(qx, qy, qz));
                    if (j === undefined) continue;
                    const d = (qx - x) ** 2 + (qy - y) ** 2 + (qz - z) ** 2;
                    if (d < best) { best = d; k = j; }
                }
            }
            L.map[i] = k === undefined ? UNMAPPED : k;
        }
    }
    L.done = Math.max(L.done, known);
}
