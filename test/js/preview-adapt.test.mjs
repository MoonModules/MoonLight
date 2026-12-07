// The preview's drops-driven resolution controller (src/ui/preview-adapt.js): two rules over
// 2-second windows, reading only the device's own drop reports. These tests are the functional
// documentation of how the preview trades detail for rate.
// Run: `node --test "test/js/**/*.test.mjs"`.
import test from "node:test";
import assert from "node:assert/strict";
import { nextPullState, initialPullState, resumePullState, detailStrideCap } from "../../src/ui/preview-adapt.js";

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

test("a fresh page starts coarse: 1/8 detail, small enough for any link", () => {
    const s = initialPullState();
    assert.equal(s.stride, 8);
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

test("a large grid stops thinning once fewer than 24 lights would remain along its long edge", () => {
    assert.equal(detailStrideCap(320), 8);     // 320/8 = 40 lights, 320/16 = 20
    assert.equal(detailStrideCap(384), 16);    // 384×256 HUB75 wall: 384/16 = 24, not 12
    assert.equal(detailStrideCap(1280), 32);   // 1280/32 = 40; 1280/64 = 20 would fall under the floor
    assert.equal(detailStrideCap(16), 1);      // a small grid is already a picture at full detail
    assert.equal(detailStrideCap(0), 64);      // unknown edge: the link cap, as before
    for (const edge of [320, 384, 1280]) {
        const cap = detailStrideCap(edge);
        assert.ok(edge / cap >= 24, `edge ${edge} at stride ${cap} keeps ${edge / cap} lights`);
    }
    let s = { ...initialPullState(), stride: 8 };
    for (let i = 0; i < 10; i++) s = nextPullState(s, 2, 20, detailStrideCap(320));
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
