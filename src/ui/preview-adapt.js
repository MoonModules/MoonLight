// The preview's resolution controller: a pure function over 2-second windows, unit-tested in
// test/js/preview-adapt.test.mjs. It reads ONE signal: the device's own drops counter (each 0x02
// frame reports how many frames were discarded at the source since the last delivered one). Drops
// are ground truth for "the link cannot carry frames this big at this rate", so there is nothing
// to probe and nothing to guess:
//
//   START COARSE (slow start, as TCP and ABR players do): the first request asks for 1/8 detail, a
//   frame small enough for any link, and the refine rule below walks it up while frames arrive.
//   The reached stride survives a layout rebuild and a reconnect (resumePullState): only a fresh
//   page starts coarse.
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
// The fourth argument of nextPullState is the coarsest stride that still leaves 24 lights along
// the long edge. Past that the sample is a few tiles, so the rate falls instead. A caller that
// omits the argument leaves the cap at 64.

const START_STRIDE = 8;
const DETAIL_ACROSS = 24;   // lights kept along the long edge; fewer and the preview stops resembling the grid

/// Coarsest power-of-two stride that still leaves DETAIL_ACROSS lights along `edge`. An unknown edge keeps the link cap.
export function detailStrideCap(edge) {
    if (!(edge > 1)) return 64;
    let cap = 1;
    while (cap < 64 && edge / (cap * 2) >= DETAIL_ACROSS) cap *= 2;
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
