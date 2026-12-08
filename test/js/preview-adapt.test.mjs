// The preview's drops-driven resolution controller (src/ui/preview-adapt.js): two rules over
// 2-second windows, reading only the device's own drop reports. These tests are the functional
// documentation of how the preview trades detail for rate.
// Run: `node --test "test/js/**/*.test.mjs"`.
import test from "node:test";
import assert from "node:assert/strict";
import { nextPullState, initialPullState, budgetStride, nextBudget, resumePullState, detailStrideCap, identityPositions, newLeaders, extendLeaders, UNMAPPED, latticePointIndex, latticeCount, countAtStride, MAX_HELD_LIGHTS, heldStride } from "../../src/ui/preview-adapt.js";

// A link already refined to full detail: the starting point of the congestion tests.
const fine = () => ({ ...initialPullState(), stride: 1 });
const step = (s, delivered, dropped) => nextPullState(s, delivered, dropped);

test("a clean link never loses detail: any run of drop-free windows holds full resolution", () => {
    let s = fine();
    for (let i = 0; i < 50; i++) {
        s = step(s, 24, 0);
        assert.equal(s.stride, 1);
        assert.equal(s.request, false);
    }
});

test("one dirty window is a hiccup and changes nothing; a second in a row coarsens", () => {
    let s = fine();
    s = step(s, 20, 8);                  // 40% dropped: dirty
    assert.equal(s.stride, 1);           // tolerated once
    s = step(s, 20, 8);
    assert.equal(s.stride, 2);           // persistent: halve the detail
    assert.ok(s.request);
});

test("trace drops are pacing jitter, not congestion: they hold refining but never coarsen", () => {
    let s = fine();
    for (let i = 0; i < 20; i++) {
        s = step(s, 40, 2);              // 5% dropped, every window
        assert.equal(s.stride, 1);       // never coarsens on trace amounts
    }
    s = step(s, 10, 5); s = step(s, 10, 5);          // real congestion -> 2
    assert.equal(s.stride, 2);
    for (let i = 0; i < 20; i++) s = step(s, 40, 2); // trace forever: refine never fires either
    assert.equal(s.stride, 2);
});

test("heavy starvation coarsens immediately: more frames dropped than delivered", () => {
    let s = fine();
    s = step(s, 3, 20);
    assert.equal(s.stride, 2);
    assert.ok(s.request);
});

test("a renderer-limited device keeps full detail: slow frames without drops are not congestion", () => {
    // A heavy effect renders 6 fps and every frame is delivered. Coarsening could not raise that
    // rate, and the controller never tries: no drops, no change.
    let s = fine();
    for (let i = 0; i < 30; i++) {
        s = step(s, 12, 0);              // 6 fps = 12 frames per 2 s window
        assert.equal(s.stride, 1);
    }
});

test("silence coarsens: a window with no frame at all is a link too slow to carry one", () => {
    let s = fine();
    s = step(s, 0, 0);
    assert.equal(s.stride, 2);
    assert.ok(s.request);
    s = step(s, 0, 0);
    assert.equal(s.stride, 4);
    for (let i = 0; i < 20; i++) s = step(s, 0, 0);
    assert.equal(s.stride, 64);                       // capped
});

test("frames returning after silence refine back up one rung at a time", () => {
    let s = fine();
    s = step(s, 0, 0); s = step(s, 0, 0);             // -> 4
    s = step(s, 20, 0); s = step(s, 20, 0);
    assert.equal(s.stride, 2);
});

test("a first visit starts coarse: 1/8 detail, small enough for any link", () => {
    const s = initialPullState();
    assert.equal(s.stride, 8);
});

test("a reload of the same layout jumps from the coarse start to the detail the link carried", () => {
    // 64x64 at 1/8 is 64 lights; the link last carried the full 4,096.
    assert.equal(budgetStride((s) => latticeCount(63, 63, 0, s), 8, 4096), 1);
});

test("an identity grid's budget counts its lattice exactly", () => {
    // 65x65 keeps 81 at 1/8; the estimate would say 5,184 at full detail, the lattice says 4,225.
    assert.equal(budgetStride((s) => latticeCount(64, 64, 0, s), 8, 4225), 1);
    assert.equal(budgetStride(countAtStride(4225, 1, 64, 64, 0), 8, 4225), 1);
});

test("a bigger layout stays as coarse as the link's light budget needs", () => {
    // A mapped 260x260x2 grid listed at 1/8 is 1,089 lights; 1/4 keeps 4,225, past a 4,096 budget.
    assert.equal(budgetStride(countAtStride(1089, 8, 259, 259, 1), 8, 4096), 8);
    // 384x256 at 1/8 is 1,536; 1/4 keeps 6,144, 1/2 24,576: a 10,000 budget lands on 1/4.
    assert.equal(budgetStride(countAtStride(1536, 8, 383, 255, 0), 8, 10000), 4);
});

test("a new layout's budget picks its stride from scratch, however fine the previous layout ran", () => {
    // From an 8x8 at full detail to a 256x256 grid that carried 1,024 lights: 1/8, not the 65,536 lights of 1/1.
    assert.equal(budgetStride((s) => latticeCount(255, 255, 0, s), 1, 1024, 32), 8);
    // A 512x512 grid that carried 1,024 lights: 1/16, coarser than the start.
    assert.equal(budgetStride((s) => latticeCount(511, 511, 0, s), 8, 1024, 16), 16);
});

test("a small layout at full detail keeps the budget a larger one earned", () => {
    // An 8x8 grid at 1/1 shows 64 lights: the link carried 16,384 before and still can.
    assert.equal(nextBudget(16384, 64, 1), 16384);
    assert.equal(nextBudget(64, 4096, 1), 4096);
});

test("a clean window below full detail sets the budget to what the link carried", () => {
    assert.equal(nextBudget(16384, 1089, 8), 1089);
    assert.equal(nextBudget(0, 1536, 4), 1536);
});

test("a missing or hand-edited light budget keeps the coarse start", () => {
    for (const b of [0, -5, 2.5, NaN, "abc", null]) assert.equal(budgetStride(countAtStride(64, 8, 63, 63, 0), 8, b), 8, String(b));
});

test("a budget below the detail floor stops at the coarsest stride that still resembles the layout", () => {
    assert.equal(budgetStride((s) => latticeCount(511, 511, 0, s), 8, 100, 16), 16);
});

test("a thin layout counts the strides each axis allows: a 2-deep grid thins in x and y, not z", () => {
    const countAt = countAtStride(260 * 260 * 2, 1, 259, 259, 1);
    assert.equal(countAt(8), 1089);
    assert.equal(countAt(16), 289);
    assert.equal(detailStrideCap(countAt), 8);
});

test("a healthy link refines from the coarse start to full detail and stays there", () => {
    let s = initialPullState();
    const seen = [s.stride];
    for (let i = 0; i < 30; i++) { s = step(s, 24, 0); if (s.stride !== seen[seen.length - 1]) seen.push(s.stride); }
    assert.deepEqual(seen, [8, 4, 2, 1]);
});

test("a rebuild or reconnect keeps the reached detail and restarts only the verdict counters", () => {
    let s = fine();
    s = step(s, 10, 5); s = step(s, 10, 5);           // congestion earned stride 2
    s = step(s, 10, 5);                               // a dirty run in progress
    const r = resumePullState(s);
    assert.equal(r.stride, 2);
    assert.equal(r.dropRun, 0);
    assert.equal(r.cleanRun, 0);
    assert.equal(r.sinceRefine, -1);
});

test("silence right after a refine counts as that refine failing, so the next try waits twice as long", () => {
    let s = { ...initialPullState(), stride: 16 };
    while (s.stride === 16) s = step(s, 24, 0);       // clean windows earn the refine to 8
    assert.equal(s.stride, 8);
    const wait = s.refineWait;
    s = step(s, 0, 0);                                // the finer frames stay away: silence
    assert.equal(s.stride, 16);
    assert.equal(s.refineWait, wait * 2);
});

test("a rebuild after silence resumes at most at the starting detail, so a first layout previews at once", () => {
    let s = initialPullState();
    for (let i = 0; i < 10; i++) s = step(s, 0, 0);   // an empty layout stays silent, which coarsens to the cap
    assert.equal(s.stride, 64);
    assert.equal(resumePullState(s).stride, 8);
});

test("clean windows refine one rung at a time back to full detail", () => {
    let s = fine();
    s = step(s, 10, 5); s = step(s, 10, 5);          // -> 2
    s = step(s, 10, 5); s = step(s, 10, 5);          // -> 4
    assert.equal(s.stride, 4);
    s = step(s, 20, 0); s = step(s, 20, 0);          // two clean windows -> refine
    assert.equal(s.stride, 2);
    assert.ok(s.request);
    // the refine held (4 clean windows forgive it), then the next refine may come
    let refined = false;
    for (let i = 0; i < 8 && !refined; i++) { s = step(s, 30, 0); refined = s.stride === 1; }
    assert.equal(s.stride, 1);
});

test("a refine that brings the drops back is taken back, and the next try waits twice as long", () => {
    let s = fine();
    s = step(s, 10, 5); s = step(s, 10, 5);          // -> 2 (congested at full detail)
    s = step(s, 20, 0); s = step(s, 20, 0);          // clean at 2 -> refine to 1
    assert.equal(s.stride, 1);
    s = step(s, 10, 4);                               // drops immediately back: the refine failed
    assert.equal(s.stride, 2);                        // taken back at once, no second bad window
    assert.equal(s.refineWait, 4);                    // and the next attempt is more patient
    s = step(s, 20, 0); s = step(s, 20, 0); s = step(s, 20, 0);
    assert.equal(s.stride, 2);                        // 3 clean windows: still waiting
    s = step(s, 20, 0);
    assert.equal(s.stride, 1);                        // the 4th earns the retry
});

test("repeatedly failing refines back off exponentially and cap, so a borderline link cannot oscillate", () => {
    let s = fine();
    s = step(s, 10, 5); s = step(s, 10, 5);          // -> 2
    let waits = [];
    for (let round = 0; round < 6; round++) {
        while (s.stride > 1) s = step(s, 20, 0);      // clean until the refine fires
        assert.equal(s.stride, 1);
        s = step(s, 10, 4);                           // and it always fails
        assert.equal(s.stride, 2);
        waits.push(s.refineWait);
    }
    assert.deepEqual(waits, [4, 8, 16, 32, 32, 32]);  // 2x each failure, capped at 32
});

test("a layout stops thinning once fewer than 576 lights would remain, strip, panel or cube alike", () => {
    // From the 1/8 table each one arrives with: count lights at stride 8.
    assert.equal(detailStrideCap((s) => latticeCount(383, 255, 0, s)), 8);   // 384x256 wall: 1,536 at 1/8, 384 at 1/16
    assert.equal(detailStrideCap((s) => latticeCount(1919, 1079, 0, s)), 32);   // 1920x1080: 2,040 at 1/32, 510 at 1/64
    assert.equal(detailStrideCap(countAtStride(5 * 5 * 5, 8, 39, 39, 39)), 4);   // a mapped 40x40x40 cube: 1,000 at 1/4, 125 at 1/8
    assert.equal(detailStrideCap((s) => latticeCount(63, 63, 0, s)), 2);   // 64x64: 1,024 at 1/2, 256 at 1/4
    assert.equal(detailStrideCap(null), 64);   // no table yet: the link cap, as before
    let s = { ...initialPullState(), stride: 8 };
    for (let i = 0; i < 10; i++) s = nextPullState(s, 2, 20, detailStrideCap((s) => latticeCount(383, 255, 0, s)));
    assert.equal(s.stride, 8);                 // heavy drops coarsen no further; the rate falls
    assert.equal(s.request, false);
});

test("the stride caps at 64 however bad it gets, and never goes below 1", () => {
    let s = fine();
    for (let i = 0; i < 20; i++) s = step(s, 1, 50);
    assert.equal(s.stride, 64);
    for (let i = 0; i < 200; i++) s = step(s, 30, 0);
    assert.equal(s.stride, 1);
});

test("a held refine is forgiven: later congestion coarsens without extra backoff punishment", () => {
    let s = fine();
    s = step(s, 10, 5); s = step(s, 10, 5);          // -> 2
    s = step(s, 20, 0); s = step(s, 20, 0);          // refine to 1
    for (let i = 0; i < 4; i++) s = step(s, 20, 0);  // the refine HOLDS for 4 clean windows
    assert.equal(s.refineWait, 2);                   // patience reset
    s = step(s, 10, 5); s = step(s, 10, 5);          // unrelated congestion much later
    assert.equal(s.stride, 2);
    assert.equal(s.refineWait, 2);                   // coarsened, but not punished as a failed refine
});

test("an identity-mapped table lists its lattice in the device's order, z then y then x", () => {
    const pos = identityPositions(4, 2, 0, 2);   // a 5x3 grid at stride 2: x 0, 2, 4 by y 0, 2
    assert.deepEqual([...pos], [0, 0, 0, 2, 0, 0, 4, 0, 0, 0, 2, 0, 2, 2, 0, 4, 2, 0]);
    assert.equal(identityPositions(383, 255, 0, 16).length / 3, 24 * 16);   // a 384x256 wall at 1/16
});

// A 4x2 panel wired snaked, listed as the device's cache holds it: the coarsest level first, then the rest in wiring order.
const SNAKED_4x2 = new Uint16Array([0,0,0, 2,0,0, 1,0,0, 3,0,0, 3,1,0, 2,1,0, 1,1,0, 0,1,0]);

test("a mapped layout at coarse detail colors each light from the kept light leading its block", () => {
    const L = newLeaders(8);
    extendLeaders(L, SNAKED_4x2, 8, false, null, 2, 2);   // a 1/2 frame colors the first 2 positions
    assert.deepEqual([...L.map], [0, 1, 0, 1, 1, 1, 0, 0]);
});

test("positions that arrive later take their color without redoing the ones before", () => {
    const L = newLeaders(8);
    extendLeaders(L, SNAKED_4x2, 1, false, null, 2, 2);   // one position known: it leads itself
    assert.equal(L.map[0], 0);
    extendLeaders(L, SNAKED_4x2, 8, false, null, 2, 2);   // the rest arrive
    assert.deepEqual([...L.map], [0, 1, 0, 1, 1, 1, 0, 0]);
    assert.equal(L.done, 8);
});

test("a new frame stride recolors every known light from the new blocks", () => {
    const L = newLeaders(8);
    extendLeaders(L, SNAKED_4x2, 8, false, null, 2, 2);
    extendLeaders(L, SNAKED_4x2, 8, false, null, 1, 8);   // full detail: every light its own color
    assert.deepEqual([...L.map], [0, 1, 2, 3, 4, 5, 6, 7]);
});

test("a wide mapped layout keeps every real column distinct, past 255", () => {
    const pos = new Uint16Array(384 * 3);
    let at = 0;
    for (let x = 0; x < 384; x += 16) pos[at++ * 3] = x;                 // the 24 kept columns lead the list
    for (let x = 0; x < 384; x++) if (x % 16) pos[at++ * 3] = x;
    const L = newLeaders(384);
    extendLeaders(L, pos, 384, false, null, 16, 24);
    for (let i = 0; i < 384; i++) assert.equal(L.map[i], Math.floor(pos[i * 3] / 16));
});

test("a light whose block corner holds no light takes the nearest kept corner around it", () => {
    // (0,0) is empty, so (1,1) borrows from (2,2), and (3,0) from (4,0), its nearer kept neighbor.
    const pos = new Uint16Array([2,2,0, 4,0,0, 1,1,0, 3,0,0]);
    const L = newLeaders(4);
    extendLeaders(L, pos, 4, false, null, 2, 2);
    assert.deepEqual([...L.map], [0, 1, 0, 1]);
});

test("a light with no kept light one block around draws dark", () => {
    const pos = new Uint16Array([8,8,0, 1,1,0]);   // the only kept light is three blocks away at stride 2
    const L = newLeaders(2);
    extendLeaders(L, pos, 2, false, null, 2, 1);
    assert.deepEqual([...L.map], [0, UNMAPPED]);
});

test("an identity grid colors every light from its block's lattice point, in the device's z, y, x order", () => {
    const pos = identityPositions(3, 1, 0, 1);      // a 4x2 grid
    const L = newLeaders(8);
    extendLeaders(L, pos, 8, true, { x: 3, y: 1, z: 0 }, 2, 2);
    assert.deepEqual([...L.map], [0, 0, 1, 1, 0, 0, 1, 1]);
});

test("an identity frame with fewer colors than its lattice draws the rest dark", () => {
    const pos = identityPositions(3, 1, 0, 1);
    const L = newLeaders(8);
    extendLeaders(L, pos, 8, true, { x: 3, y: 1, z: 0 }, 2, 1);   // a stale frame: one color
    assert.deepEqual([...L.map], [0, 0, UNMAPPED, UNMAPPED, 0, 0, UNMAPPED, UNMAPPED]);
});

test("an identity frame's lattice point names its light in the full list, z then y then x", () => {
    const box = { x: 4, y: 2, z: 2 };                       // a 5x3x3 box: 15 lights per layer
    const full = identityPositions(4, 2, 2, 1);
    const lattice = identityPositions(4, 2, 2, 2);          // stride 2: x 0, 2, 4 by y 0, 2 by z 0, 2
    for (let k = 0; k < lattice.length / 3; k++) {
        const i = latticePointIndex(k, box, 2);
        assert.deepEqual([...full.slice(i * 3, i * 3 + 3)], [...lattice.slice(k * 3, k * 3 + 3)]);
    }
    assert.equal(lattice[(lattice.length / 3 - 1) * 3 + 2], 2);   // the last point lies on the second plane
});

test("a lattice point names its place among a coarser held lattice, or none when it lies between", () => {
    const box = { x: 4, y: 2, z: 2 };
    const held = identityPositions(4, 2, 2, 2);
    const fine = identityPositions(4, 2, 2, 1);
    for (let k = 0; k < fine.length / 3; k++) {
        const [x, y, z] = fine.slice(k * 3, k * 3 + 3);
        const i = latticePointIndex(k, box, 1, 2);
        if (x % 2 || y % 2 || z % 2) assert.equal(i, UNMAPPED);
        else assert.deepEqual([...held.slice(i * 3, i * 3 + 3)], [x, y, z]);
    }
});

test("the browser holds at most a million lights: a 1920x1080 grid draws every other light each way", () => {
    assert.equal(heldStride(1919, 1079, 0), 2);
    assert.equal(latticeCount(1919, 1079, 0, 2), 518400);
    assert.equal(heldStride(1023, 1023, 0), 1);   // exactly 1,048,576: every light
    assert.ok(latticeCount(1023, 1023, 0, 1) <= MAX_HELD_LIGHTS);
    assert.equal(heldStride(65535, 65535, 65535) > 1, true);
});
