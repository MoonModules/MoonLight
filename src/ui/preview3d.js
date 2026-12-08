// 3D WebGL preview — renders the light pipeline's output as an orbit-able point
// cloud. Extracted from app.js as a self-contained module (same pattern as
// install-picker.js): app.js wires it at three points only —
//   preview.init()            once, after the canvas exists
//   preview.setupLayout()     once, for the side, under and popup layouts and the split handle
//   preview.onBinaryMessage(buf)  per WebSocket binary frame
// It owns its own GL context, camera, and geometry; it talks to the rest of the
// app only through the DOM (#preview canvas, --bg-0 theme color) and
// localStorage (mm_cam). No app.js state crosses the boundary.

import { nextPullState, initialPullState, budgetStride, nextBudget, resumePullState, detailStrideCap, identityPositions, latticeCount, countAtStride, MAX_HELD_LIGHTS, heldStride, newLeaders, extendLeaders, UNMAPPED, latticePointIndex } from "./preview-adapt.js";

let gl = null;
let glProgram = null;
let glBuffer = null;
let glLocs = null;          // cached attrib/uniform locations
let glMaxPointSize = 64;    // driver's gl_PointSize cap (ALIASED_POINT_SIZE_RANGE max)
let glLoopRunning = false;  // continuous rAF render loop active
// Parse the persisted camera, tolerating a malformed/corrupt value so a bad
// localStorage entry can't throw during module init. Falls back to defaults.
const _cam = (() => {
    try {
        const c = JSON.parse(localStorage.getItem("mm_cam") || "null");
        if (c && typeof c.t === "number" && typeof c.p === "number" && typeof c.d === "number") return c;
    } catch { /* corrupt value — ignore, use defaults */ }
    return null;
})();
// Camera-distance clamp. The scene is normalized to ~[-0.5, 0.5] (box-centered), so CAM_MIN
// well below the scene radius lets you zoom DEEP into a dense grid — close enough that a
// single 128²-grid cell fills the view and its sequence number fits the bulb (the projection
// near plane is lowered to match, so the scene doesn't clip as you approach). CAM_MAX frames
// the whole volume with headroom.
const CAM_MIN = 0.03, CAM_MAX = 10;

// Beam length as a fraction of the scene. Shared: drawBeams builds the cones from it, and the
// camera auto-fit needs it to frame and PIVOT on the lit volume rather than on the fixtures
// alone (a rig of beams is mostly beam).
const BEAM_LEN = 0.42;
let camTheta    = _cam ? _cam.t : Math.PI;
let camPhi      = _cam ? _cam.p : 0.4;
let camDist     = _cam ? _cam.d : 2.5;
// The point the camera orbits + looks at. Origin by default (the scene is box-centered);
// cursor-anchored zoom pans it so the world point under the pointer stays put (Google-Maps
// style). Persisted with the angles/distance so a reload keeps the framing.
let camTgtX     = _cam ? (_cam.tx || 0) : 0;
let camTgtY     = _cam ? (_cam.ty || 0) : 0;
let camTgtZ     = _cam ? (_cam.tz || 0) : 0;
let camAutoFit  = !_cam;   // fit on first frame when no saved position
function saveCam() { localStorage.setItem("mm_cam", JSON.stringify({t: camTheta, p: camPhi, d: camDist, tx: camTgtX, ty: camTgtY, tz: camTgtZ})); }

// Vertical field of view, shared by the projection and by every gesture that converts screen
// pixels to world units (cursor-zoom, pan). One value, one home.
const fov = 0.8;

// Slide the orbit target across the view plane: `dR` world units along the camera's right axis,
// `dU` along its up axis. Both the cursor-zoom and the pan gesture move the target, so the basis
// derivation lives here once rather than in each handler.
function moveTarget(dR, dU) {
    // The same basis buildMVP derives: right = forward x worldUp, up = right x forward.
    const fx = -Math.cos(camPhi) * Math.sin(camTheta);
    const fy = -Math.sin(camPhi);
    const fz = -Math.cos(camPhi) * Math.cos(camTheta);
    let rx = fz, rz = -fx; const rl = Math.hypot(rx, 0, rz) || 1; rx /= rl; rz /= rl;   // ry = 0
    const ux = (-rz) * fy - 0, uy = rz * fx - rx * fz, uz = 0 - (-rx) * fy;
    camTgtX += dR * rx + dU * ux;
    camTgtY += dR * 0  + dU * uy;
    camTgtZ += dR * rz + dU * uz;

    // Keep the pivot on a leash around the scene. Moving the target is how BOTH gestures work
    // (pan slides it deliberately; cursor-zoom shifts it so the pointed-at world point stays
    // put), but only pan is aimed: an off-center scroll nudges the target a little each time,
    // and the result is SAVED, so it compounds across sessions until the camera orbits a point
    // clearly off the rig. Reported from the bench as a rotation center that sits far behind the
    // fixtures, after nothing more than some zooming. The scene is normalized to about
    // [-0.5, 0.5], so one
    // scene-width lets a pan frame any corner while the pivot can never wander into empty space.
    const LEASH = 1.0;
    camTgtX = Math.max(-LEASH, Math.min(LEASH, camTgtX));
    camTgtY = Math.max(-LEASH, Math.min(LEASH, camTgtY));
    camTgtZ = Math.max(-LEASH, Math.min(LEASH, camTgtZ));
}

// Put the pivot back on the rig, keeping the current viewing angle and zoom. Bound to a
// double-click, the gesture 3D tools use for "frame this": the cheapest possible answer to a
// pivot that has drifted, without resetting the dot size, numbers and layout the way ⌖ does.
function recenterPivot() {
    camTgtX = camTgtY = camTgtZ = 0;   // the positions are already box-centered on the rig
    redrawCached();
    saveCam();
}
let lastVerts = null;        // cached vertex array for orbit-without-server-frame
let vertsDirty_ = true;      // lastVerts changed since the GPU last took it
let lastVertCount = 0;
let lastMaxDim = 1;
let vertsBuf = null;         // reused worst-case Float32Array; grows but never shrinks
// True-shape preview geometry, filled from the 0x03 position chunks and reused
// across 0x02 color frames (positions change only on a layout/LUT rebuild).
let previewCoords_ = null;   // Float32Array[n*3], the held lights' normalized + box-centered positions, the first previewCoordCount_ known
// Aim, from the 0x04 message: two bytes (pan, tilt) per light, in the color frame's order.
// Null for every rig whose fixtures carry no pan/tilt, which is most of them: the device does
// not send the message at all then, so nothing here allocates or draws.
let previewAim_ = null;
// Color frames seen since the last aim message. The device alternates the two, so anything above
// a couple means it has stopped sending aim and the beams must go (see renderPreviewFrame).
let framesSinceAim_ = 0;
// The (epoch, stride) the cached aim was gathered against; beams are drawn only while the epoch
// still matches the layout's positions (see parsePreviewAim).
let previewAimEpoch_ = -1;
let previewAimStride_ = 0;
let sawAim_ = false;         // the auto-fit has already been re-armed for beams
const kAimStaleFrames = 4;
let beamVerts_ = null;       // reused Float32Array of beam vertices (x,y,z,intensity), grows only
let beamProgram = null, beamLocs = null, beamBuffer = null;
let previewRgb_ = null;      // one color per known position, upsampled from the last 0x02 frame; beams take their fixture's color from it
let frameRgb_ = null;        // the last 0x02 frame's own colors, kept so a chunk that arrives later is colored at once
let frameStride_ = 1, frameCount_ = 0;   // and that frame's stride and color count
let bgLuma_ = 0.07;          // background brightness, so a ghost beam stays visible per theme
let previewCoordCount_ = 0;
let previewMaxDim_ = 1;
let previewStride_ = 1;      // device's adaptive downscale factor (1 = full res); for the status line
let showSeqNumbers_ = false; // sequence-number overlay toggle (preview-numbers button)
// Dot-size multiplier on the auto-computed "filled-panel" base (1 = ¾-fill). A user knob
// because the ideal fill is subjective and layout-dependent — a 2D panel reads best solid,
// a 3D cube reads best with smaller dots so the back layers show through. Persisted.
const DOT_MIN = 0.25, DOT_MAX = 1.5;   // matches the slider range; clamp so a bad
const clampDot = (v) => Math.min(DOT_MAX, Math.max(DOT_MIN, Number.isFinite(v) ? v : 1));
// localStorage value (or a manual edit) can't push the dot size to a performance-killing extreme.
let dotScale_ = clampDot(parseFloat(localStorage.getItem("mm_preview_dot")));
let resetLayout_ = null;     // set by setupLayout(): restores the layout to its defaults
let widenCards_ = null;      // set by setupLayout(): the card column's left edge to a pointer's x, as the split handle drags it
let saveLayout_ = null;      // set by setupLayout(): keeps the layout
let previewBox_ = null;      // {x,y,z} bounding-box extent for camera auto-fit
let detailCap_ = 64;         // the coarsest stride that keeps the layout recognizable, from its positions' header
let lineProgram = null;      // separate program for the wireframe bounding box
let lineLocs = null;
let lineBuffer = null;
let boxVerts = null;         // 12-edge wireframe (24 line endpoints) for the current box
let boxKey = "";             // cache key so the box buffer rebuilds only when extents change

function initWebGL() {
    const canvas = document.getElementById("preview");
    if (!canvas) return;
    gl = canvas.getContext("webgl", {alpha: false});
    if (!gl) return;

    const vsrc = `
        attribute vec3 aPos;
        attribute vec3 aCol;
        varying vec3 vCol;
        varying float vSize;
        uniform mat4 uMVP;
        uniform float uPointSize;
        void main() {
            vCol = aCol;
            gl_Position = uMVP * vec4(aPos, 1.0);
            // Depth-corrected point size — closer LEDs render larger
            gl_PointSize = uPointSize / gl_Position.w;
            vSize = gl_PointSize;   // px size, so the fragment can keep the AA edge ~1px wide
        }
    `;
    const fsrc = `
        precision mediump float;
        varying vec3 vCol;
        varying float vSize;
        uniform float uRingFade;   // 0..1: off-LED placeholder opacity. 1 at small/zoomed
                                   // grids (placeholders show the layout); →0 when points get
                                   // dense (they'd be noise, so the lit pattern reads cleanly).
        uniform float uLitPass;    // two-pass draw: 0 = placeholders only, 1 = lit LEDs only.
                                   // Lit are drawn second with depth-test off so they always
                                   // layer ABOVE the grey placeholders at the same spot,
                                   // regardless of pan/tilt draw order (no z-fighting).
        void main() {
            float d = length(gl_PointCoord - vec2(0.5));   // 0 at center .. 0.5 at rim
            // Anti-alias band ~1px wide regardless of sprite size: crisp disc at 8x8
            // (huge sprites) AND smooth at large grids (tiny sprites).
            float aa = clamp(1.0 / max(vSize, 1.0), 0.004, 0.12);
            float disc = 1.0 - smoothstep(0.5 - aa, 0.5, d);   // filled circle, thin soft rim
            // Gamma 0.7 lifts mid-greys so dim effects stay readable; not sRGB-correct.
            vec3 bright = pow(vCol, vec3(0.7));
            float lum = max(max(vCol.r, vCol.g), vCol.b);
            // How "lit" the LED is, ramped over the bottom of the range so a near-off LED is
            // a placeholder but a genuinely lit one is solid.
            float lit = smoothstep(0.02, 0.10, lum);

            if (uLitPass < 0.5) {
                // Pass 1 — placeholders for OFF LEDs only. A faint filled grey CIRCLE (a disc,
                // not a hollow ring or square) so irregular layouts (a wheel, a sphere) read
                // cleanly; fades out as the grid gets dense (uRingFade→0).
                if (lit > 0.5) discard;                       // lit LEDs belong to pass 2
                float a = disc * 0.22 * uRingFade;
                if (a < 0.01) discard;
                gl_FragColor = vec4(vec3(0.32), a);
            } else {
                // Pass 2 — lit LEDs only, solid disc in the real color, on top.
                if (lit < 0.5) discard;                       // off LEDs were pass 1
                if (disc < 0.01) discard;
                gl_FragColor = vec4(bright, disc);
            }
        }
    `;

    const vs = gl.createShader(gl.VERTEX_SHADER);
    gl.shaderSource(vs, vsrc); gl.compileShader(vs);
    const fs = gl.createShader(gl.FRAGMENT_SHADER);
    gl.shaderSource(fs, fsrc); gl.compileShader(fs);
    glProgram = gl.createProgram();
    gl.attachShader(glProgram, vs); gl.attachShader(glProgram, fs);
    gl.linkProgram(glProgram); gl.useProgram(glProgram);

    // WebGL clamps gl_PointSize to the driver's range — bulbs stop growing past this even
    // as you zoom in, so the label fit-check must clamp to the same cap (else it thinks a
    // bulb is big enough for a number when the drawn sprite is actually capped smaller).
    glMaxPointSize = (gl.getParameter(gl.ALIASED_POINT_SIZE_RANGE) || [1, 64])[1] || 64;

    glBuffer = gl.createBuffer();
    vertsDirty_ = true;   // a new buffer holds nothing yet
    glLocs = {
        aPos:      gl.getAttribLocation(glProgram,  "aPos"),
        aCol:      gl.getAttribLocation(glProgram,  "aCol"),
        uMVP:      gl.getUniformLocation(glProgram, "uMVP"),
        uPointSize:gl.getUniformLocation(glProgram, "uPointSize"),
        uRingFade: gl.getUniformLocation(glProgram, "uRingFade"),
        uLitPass:  gl.getUniformLocation(glProgram, "uLitPass"),
    };
    gl.enable(gl.DEPTH_TEST);
    gl.enable(gl.BLEND);
    gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);

    // A second, minimal program for the wireframe bounding box (a faint cuboid around
    // the light volume — gives the scene bounds + 3D orientation while orbiting, and a
    // frame even when every LED is off). Flat color, no per-vertex attributes beyond pos.
    const lvs = `attribute vec3 aPos; uniform mat4 uMVP; void main(){ gl_Position = uMVP * vec4(aPos,1.0); }`;
    const lfs = `precision mediump float; uniform vec4 uColor; void main(){ gl_FragColor = uColor; }`;
    const lv = gl.createShader(gl.VERTEX_SHADER); gl.shaderSource(lv, lvs); gl.compileShader(lv);
    const lf = gl.createShader(gl.FRAGMENT_SHADER); gl.shaderSource(lf, lfs); gl.compileShader(lf);
    lineProgram = gl.createProgram();
    gl.attachShader(lineProgram, lv); gl.attachShader(lineProgram, lf);
    gl.linkProgram(lineProgram);
    lineLocs = {
        aPos:   gl.getAttribLocation(lineProgram, "aPos"),
        uMVP:   gl.getUniformLocation(lineProgram, "uMVP"),
        uColor: gl.getUniformLocation(lineProgram, "uColor"),
    };
    lineBuffer = gl.createBuffer();

    // A third program for moving-head BEAMS. Separate from the box lines because a beam carries a
    // per-vertex intensity: it is bright at the fixture and fades along its length and toward its
    // edges, which is what makes a solid cone read as light in the air rather than a plastic cone.
    // The technique is the one stage visualizers use for a cheap beam: solid tapered geometry,
    // additive blending, no depth WRITE, and a very low base alpha.
    const bvs = `attribute vec3 aPos; attribute float aI; attribute vec3 aColor;
                 uniform mat4 uMVP; varying float vI; varying vec3 vColor;
                 void main(){ vI = aI; vColor = aColor; gl_Position = uMVP * vec4(aPos,1.0); }`;
    // The core desaturates toward white as it gets hot, which is what a real beam does: the
    // saturated color reads in the cone's body while the center blows out, so a deep blue beam
    // still shows a bright core instead of going muddy.
    const bfs = `precision mediump float; varying float vI; varying vec3 vColor;
                 void main(){ vec3 c = mix(vColor, vec3(1.0), vI * vI * 0.5);
                              gl_FragColor = vec4(c * vI, vI); }`;
    const bv = gl.createShader(gl.VERTEX_SHADER); gl.shaderSource(bv, bvs); gl.compileShader(bv);
    const bf = gl.createShader(gl.FRAGMENT_SHADER); gl.shaderSource(bf, bfs); gl.compileShader(bf);
    beamProgram = gl.createProgram();
    gl.attachShader(beamProgram, bv); gl.attachShader(beamProgram, bf);
    gl.linkProgram(beamProgram);
    beamLocs = {
        aPos:   gl.getAttribLocation(beamProgram, "aPos"),
        aI:     gl.getAttribLocation(beamProgram, "aI"),
        aColor: gl.getAttribLocation(beamProgram, "aColor"),
        uMVP:   gl.getUniformLocation(beamProgram, "uMVP"),
    };
    beamBuffer = gl.createBuffer();

    // Orbit controls (mouse + touch).
    //
    // The gesture set every 3D tool shares (Blender, Maya, CAD, three.js OrbitControls): DRAG
    // orbits, SHIFT-drag or a right/middle drag PANS, and the wheel zooms. Orbit alone cannot
    // reach an off-center rig, which is what "I can tilt it but not rotate" reports: the camera
    // was already turning, but with the target pinned to the origin it never felt like moving
    // AROUND something. Pan is the missing half, and it needs no new state (camTgt already
    // exists for cursor-zoom).
    //
    // Deliberately NOT a roll control: an orbit camera keeps world-up on screen, and every tool
    // above does the same. Roll is a flying camera's gesture, and it mostly leaves users lost.
    let dragging = false, panning = false, lastX = 0, lastY = 0;
    canvas.addEventListener("mousedown", (e) => {
        // button 0 = left (orbit, or pan with shift), 1 = middle, 2 = right (pan).
        panning = e.button === 1 || e.button === 2 || e.shiftKey;
        dragging = true;
        lastX = e.clientX; lastY = e.clientY;
        if (panning) e.preventDefault();   // a middle-drag would otherwise autoscroll
    });
    // Right-drag is a pan, so the context menu must not eat it.
    canvas.addEventListener("contextmenu", (e) => e.preventDefault());
    // Double-click recenters the pivot on the rig (see recenterPivot).
    canvas.addEventListener("dblclick", recenterPivot);
    canvas.addEventListener("mousemove", (e) => {
        if (!dragging) return;
        const dx = e.clientX - lastX, dy = e.clientY - lastY;
        if (panning) {
            // Screen pixels to world units at the target plane, so the scene tracks the cursor
            // 1:1 whatever the zoom: the same extent the cursor-zoom math uses.
            const halfH = camDist * Math.tan(fov / 2);
            const perPx = (2 * halfH) / Math.max(1, canvas.height);
            moveTarget(-dx * perPx, dy * perPx);
        } else {
            camTheta += dx * 0.01;
            camPhi = Math.max(-1.5, Math.min(1.5, camPhi - dy * 0.01));
        }
        lastX = e.clientX; lastY = e.clientY;
        redrawCached();
    });
    canvas.addEventListener("mouseup",    () => { dragging = false; panning = false; saveCam(); });
    canvas.addEventListener("mouseleave", () => { dragging = false; panning = false; saveCam(); });
    canvas.addEventListener("wheel", (e) => {
        e.preventDefault();
        // Cursor-anchored zoom (Google-Maps style): keep the world point under the pointer
        // fixed on screen while zooming. The orbit camera looks at camTgt from camDist; the
        // view half-extent at the target plane is camDist*tan(fov/2). The cursor's offset
        // from canvas center, in that world scale along the camera's right/up axes, is where
        // the pointer is in the target plane. Scaling camDist by k scales that plane's extent
        // by k, so shifting camTgt by (1-k)*cursorOffset keeps the pointed-at point put.
        const r = canvas.getBoundingClientRect();
        const ndcX = ((e.clientX - r.left) / r.width) * 2 - 1;
        const ndcY = 1 - ((e.clientY - r.top) / r.height) * 2;   // y-up
        const aspect = r.width / Math.max(1, r.height);
        const halfH = camDist * Math.tan(fov / 2);
        const offU = ndcY * halfH;             // world units along camera up at target plane
        const offR = ndcX * halfH * aspect;    // along camera right

        const oldDist = camDist;
        camDist = Math.max(CAM_MIN, Math.min(CAM_MAX, camDist * Math.exp(e.deltaY * 0.0015)));
        const k = camDist / oldDist;           // <1 zooming in, >1 zooming out

        // Shift the target so the cursor-pointed world point stays fixed as the extent scales.
        moveTarget(offR * (1 - k), offU * (1 - k));

        redrawCached();
        saveCam();
    }, {passive: false});

    // Touch: single-finger orbit, two-finger pinch zoom. touch-action: none on
    // #preview keeps the browser's own scroll/zoom from firing first.
    let pinchDist = 0;
    const touchDistance = (a, b) => Math.hypot(a.clientX - b.clientX, a.clientY - b.clientY);

    canvas.addEventListener("touchstart", (e) => {
        if (e.touches.length === 1) {
            dragging = true;
            lastX = e.touches[0].clientX; lastY = e.touches[0].clientY;
        } else if (e.touches.length >= 2) {
            dragging = false;  // hand off from orbit to pinch
            pinchDist = touchDistance(e.touches[0], e.touches[1]);
            e.preventDefault();
        }
    }, {passive: false});
    canvas.addEventListener("touchmove", (e) => {
        if (e.touches.length === 1 && dragging) {
            const t = e.touches[0];
            camTheta += (t.clientX - lastX) * 0.01;
            camPhi = Math.max(-1.5, Math.min(1.5, camPhi - (t.clientY - lastY) * 0.01));
            lastX = t.clientX; lastY = t.clientY;
            redrawCached();
            e.preventDefault();
        } else if (e.touches.length >= 2 && pinchDist > 0) {
            // Pinch zoom: ratio of finger-distance change scales camDist
            // (fingers apart → zoom in / camDist down). Guard against the
            // degenerate case where both fingers report identical coords
            // (d === 0): division would produce Infinity and snap camDist
            // to its clamp boundary. Skip the update and let the next move
            // produce a sane d.
            const d = touchDistance(e.touches[0], e.touches[1]);
            if (d > 0) {
                const ratio = pinchDist / d;
                camDist = Math.max(CAM_MIN, Math.min(CAM_MAX, camDist * ratio));
                pinchDist = d;
                redrawCached();
            }
            e.preventDefault();
        }
    }, {passive: false});
    canvas.addEventListener("touchend", (e) => {
        if (e.touches.length === 0) { dragging = false; pinchDist = 0; saveCam(); }
        // 2→1 touches: stay in pinch (let user finish lifting); pinchDist stays
        // valid for the remaining finger? No — drop pinch, but don't start
        // orbit either, to avoid a jump when one finger lifts.
        else if (e.touches.length === 1) { pinchDist = 0; dragging = false; saveCam(); }
    });

}

// Three layouts, a class on .workspace: the preview beside the cards on a wide screen (mode-docked),
// and on a small screen, or wherever the user picks it, under the cards (mode-under) or floating
// (mode-pip). One canvas throughout: only the wrapper's class and position change, so the WebGL
// context is never lost. The one split handle between cards and preview resizes whichever way the
// layout splits, and a side preview dragged narrower than it can be read falls into the small layout.
const PIP_BELOW = 960;           // px: a screen narrower than this always uses the small layout
const MIN_PREVIEW_W = 240;       // px: a side preview narrower than this falls into the small layout
const MIN_CARDS_W = 280;         // px: the narrowest the card column gets beside the preview
const LS_KEY = "MoonLight.preview.v1";   // {small, forceSmall, dismissed, at, cardsW, underShare}

// Hostile-storage guards (a 3-line idiom shared with the rest of the UI; localStorage
// throws in private mode / when disabled, and may hold a hand-edited non-JSON value).
function loadPrefs() {
    try { return JSON.parse(localStorage.getItem(LS_KEY) || "{}") || {}; }
    catch (_) { return {}; }
}
function savePrefs(p) {
    try { localStorage.setItem(LS_KEY, JSON.stringify(p)); } catch (_) { /* ignore */ }
}

const clamp = (v, lo, hi) => Math.min(hi, Math.max(lo, v));

function setupLayout() {
    const ws = document.querySelector(".workspace");
    const pane = document.querySelector(".preview-pane");
    const bar = document.querySelector(".preview-bar");
    const canvas = document.getElementById("preview");
    const split = document.getElementById("cards-resize");
    if (!ws || !pane || !bar || !canvas || !split) return;

    const prefs = loadPrefs();
    let small = prefs.small === "under" ? "under" : "popup";   // the small layout the user picked
    let forceSmall = !!prefs.forceSmall;                         // the small layout on a wide screen too
    let dismissed = !!prefs.dismissed;                           // the user hid the preview
    let at = prefs.at || null;                                   // the popup's place, fractions of the room it moves in; null is bottom right
    let cardsW = Number(prefs.cardsW) || 480;                    // px: the card column beside the preview
    let underShare = clamp(Number(prefs.underShare) || 0.4, 0.15, 0.85);   // the preview's share of the height under the cards
    const save = () => savePrefs({ small, forceSmall, dismissed, at, cardsW, underShare });

    const root = document.documentElement.style;
    const applySizes = () => {
        root.setProperty("--cards-width", cardsW + "px");
        root.setProperty("--under-share", String(underShare));
    };
    const refit = () => { if (lastVerts) redrawCached(); };
    const isSmall = () => forceSmall || window.innerWidth < PIP_BELOW;
    const mode = () => (isSmall() ? small : "side");

    // The popup moves in the viewport below the status bar, a margin from each edge.
    const M = 12, TOP = 56;
    function popupRoom() {
        return { x0: M, y0: TOP,
                 x1: Math.max(M, window.innerWidth - pane.offsetWidth - M),
                 y1: Math.max(TOP, window.innerHeight - pane.offsetHeight - M) };
    }
    function placePopup() {
        if (mode() !== "popup") { pane.style.left = pane.style.top = pane.style.right = pane.style.bottom = ""; return; }
        const r = popupRoom(), f = at || { x: 1, y: 1 };
        pane.style.left = Math.round(r.x0 + (r.x1 - r.x0) * clamp(f.x, 0, 1)) + "px";
        pane.style.top = Math.round(r.y0 + (r.y1 - r.y0) * clamp(f.y, 0, 1)) + "px";
        pane.style.right = pane.style.bottom = "auto";
    }

    function applyMode() {
        const m = mode();
        ws.classList.toggle("mode-docked", m === "side");
        ws.classList.toggle("mode-under", m === "under");
        ws.classList.toggle("mode-pip", m === "popup");
        const hidden = m !== "side" && dismissed;
        ws.classList.toggle("preview-hidden", hidden);
        // Tell the app whether frames are wanted. The device streams the preview only to clients on
        // its `/wsp` channel, so a dismissed pane closing that socket is what actually stops the
        // traffic at the source, not just hiding pixels the device already paid to send.
        if (wantsFrames_) wantsFrames_(!hidden);
        const showBtn = document.getElementById("preview-show");
        if (showBtn) showBtn.hidden = !hidden;
        // Dock means beside the cards, which a small screen has no room for.
        const dockBtn = document.getElementById("preview-dock");
        if (dockBtn) {
            dockBtn.hidden = window.innerWidth < PIP_BELOW;
            dockBtn.textContent = m === "side" ? "⤢" : "⤡";
            dockBtn.title = m === "side" ? "Take the preview out of the side" : "Put the preview beside the cards";
        }
        const underBtn = document.getElementById("preview-under");
        if (underBtn) {
            underBtn.hidden = m === "side";
            underBtn.textContent = m === "under" ? "⧉" : "⬓";
            underBtn.title = m === "under" ? "Float the preview" : "Put the preview under the cards";
            underBtn.setAttribute("aria-label", underBtn.title);
        }
        split.setAttribute("aria-orientation", m === "under" ? "horizontal" : "vertical");
        requestAnimationFrame(() => { placePopup(); refit(); });
    }

    // Let the preview "reset" button restore the layout to defaults too; these vars are closure-local here.
    resetLayout_ = () => {
        small = "popup"; forceSmall = false; dismissed = false; at = null; cardsW = 480; underShare = 0.4;
        save(); applySizes(); applyMode();
    };

    // The resize listener keeps the popup on screen and crosses the small-screen breakpoint. rAF-throttled.
    let ticking = false;
    window.addEventListener("resize", () => {
        if (ticking) return;
        ticking = true;
        requestAnimationFrame(() => { ticking = false; applyMode(); });
    });

    document.getElementById("preview-dock")?.addEventListener("click", () => {
        forceSmall = mode() === "side";
        save(); applyMode();
    });
    document.getElementById("preview-under")?.addEventListener("click", () => {
        small = small === "under" ? "popup" : "under";
        save(); applyMode();
    });
    // Hiding takes effect in the small layout, which the re-show pill belongs to, so closing a side preview leaves the side.
    document.getElementById("preview-close")?.addEventListener("click", () => {
        dismissed = true;
        if (mode() === "side") forceSmall = true;
        save(); applyMode();
    });
    document.getElementById("preview-show")?.addEventListener("click", () => {
        dismissed = false;
        forceSmall = false;   // back in the width-appropriate layout (beside the cards on wide)
        save(); applyMode();
    });
    // Sequence-number overlay toggle. The active state reflects the flag; the labels
    // themselves only appear when also legible (few enough on-screen — see drawSeqLabels).
    const numBtn = document.getElementById("preview-numbers");
    numBtn?.addEventListener("click", () => {
        showSeqNumbers_ = !showSeqNumbers_;
        numBtn.classList.toggle("active", showSeqNumbers_);
        pullNext();                      // a mapped layout's driver indexes, fetched once, only while numbers show
        if (lastVerts) redrawCached();   // repaint so labels appear/clear immediately
    });

    // Dot-size knob: scales the auto "filled-panel" base. Persisted so the preference sticks.
    const dotSlider = document.getElementById("preview-dot");
    if (dotSlider) {
        dotSlider.value = String(dotScale_);
        dotSlider.addEventListener("input", () => {
            dotScale_ = clampDot(parseFloat(dotSlider.value));
            localStorage.setItem("mm_preview_dot", String(dotScale_));
            if (lastVerts) redrawCached();
        });
    }

    // Drag the popup by its bar; it stays where it is dropped. Pointer events on the BAR only
    // (the canvas keeps its own orbit handler, untouched).
    let drag = null;
    bar.addEventListener("pointerdown", (e) => {
        if (mode() !== "popup") return;                            // bar inert in the other layouts
        if (e.target.closest(".preview-bar-btn, .preview-dot")) return;   // let the controls work
        const r = pane.getBoundingClientRect();
        drag = { dx: e.clientX - r.left, dy: e.clientY - r.top };
        pane.classList.add("dragging");
        bar.setPointerCapture(e.pointerId);
        e.preventDefault();
    });
    bar.addEventListener("pointermove", (e) => {
        if (!drag) return;
        const r = popupRoom();
        pane.style.left = clamp(e.clientX - drag.dx, r.x0, r.x1) + "px";
        pane.style.top = clamp(e.clientY - drag.dy, r.y0, r.y1) + "px";
    });
    // Every way a drag ends, a cancel or a lost capture as well as a release, drops it and keeps where the popup is.
    const endDrag = (e) => {
        if (!drag) return;
        drag = null;
        pane.classList.remove("dragging");
        try { bar.releasePointerCapture(e.pointerId); } catch (_) { /* ignore */ }
        // Kept as fractions of the room, so the popup holds its place through a rotation or a resize.
        const r = popupRoom(), b = pane.getBoundingClientRect();
        at = { x: r.x1 > r.x0 ? (b.left - r.x0) / (r.x1 - r.x0) : 0,
               y: r.y1 > r.y0 ? (b.top - r.y0) / (r.y1 - r.y0) : 0 };
        save();
    };
    for (const type of ["pointerup", "pointercancel", "lostpointercapture"]) bar.addEventListener(type, endDrag);

    // The split handle: sideways it sets the card column's width, and dragged so wide the preview
    // drops under MIN_PREVIEW_W it moves the preview to the small layout, and back while the same
    // drag returns. Under the cards it sets the preview's share of the height. Window listeners, so
    // the drag survives the handle changing layout under the pointer.
    let splitFrom = null, raf = 0, pending = null;
    // Beside the preview, the card column's left edge follows the pointer; a column so wide the preview drops under MIN_PREVIEW_W moves the preview to the small layout.
    const widen = (clientX) => {
        const r = ws.getBoundingClientRect();
        const want = Math.round(r.right - clientX);
        const tooWide = want > r.width - MIN_PREVIEW_W - 16;   // 16: the gap beside the handle
        if (!tooWide) cardsW = Math.max(MIN_CARDS_W, want);
        if (forceSmall !== tooWide) { forceSmall = tooWide; applyMode(); }
        applySizes();
    };
    // The corner grip's drag decides at its start whether it moves the card column, so a drag that sends the preview small brings it back on its way in.
    let cornerWidens = null;
    widenCards_ = (clientX) => {
        if (cornerWidens === null) cornerWidens = mode() === "side";
        if (cornerWidens) widen(clientX);
    };
    saveLayout_ = () => { cornerWidens = null; save(); };   // the drag's end
    const onSplitMove = (e) => {
        const r = ws.getBoundingClientRect();
        if (splitFrom === "under") {
            pending = () => { underShare = clamp((r.bottom - e.clientY) / r.height, 0.15, 0.85); applySizes(); refit(); };
        } else {
            pending = () => widen(e.clientX);
        }
        if (!raf) raf = requestAnimationFrame(() => { raf = 0; if (pending) pending(); });
    };
    const stopSplit = () => {
        if (!splitFrom) return;
        if (raf) { cancelAnimationFrame(raf); raf = 0; if (pending) pending(); }   // a release before the next frame keeps the last move
        splitFrom = null;
        split.classList.remove("dragging");
        document.body.classList.remove("cards-resizing", "rows");
        save();
        window.removeEventListener("pointermove", onSplitMove);
        window.removeEventListener("pointerup", stopSplit);
        window.removeEventListener("pointercancel", stopSplit);
    };
    split.addEventListener("pointerdown", (e) => {
        const m = mode();
        if (m === "popup") return;
        e.preventDefault();
        splitFrom = m;
        split.classList.add("dragging");
        document.body.classList.add("cards-resizing");
        document.body.classList.toggle("rows", m === "under");
        window.addEventListener("pointermove", onSplitMove);
        window.addEventListener("pointerup", stopSplit);
        window.addEventListener("pointercancel", stopSplit);
    });
    // Double-click restores the default split, a common resize-handle affordance.
    split.addEventListener("dblclick", () => {
        if (mode() === "under") underShare = 0.4; else cardsW = 480;
        save(); applySizes(); refit();
    });

    applySizes();
    applyMode();
}

// True-shape preview: two binary message types on the preview WebSocket.
//   0x03 list chunk (answered on a [0x52][list:u8][offset:u32] request), the wire format in PreviewDriver.h:
//        list 0 the lights' positions, list 1 their driver indexes (asked only while the numbers show).
//        Flag bit 0, identity: no body, every position follows from the extents and is its own driver index.
//        The browser asks the next chunk when one arrives, so frames flow between chunks, and keeps both lists
//        for the epoch: a stride change costs no list traffic.
//   0x02 per-frame channels: [0x02][count:u32][stride:u16][epoch:u8][drops:u8][(r,g,b) × count]
//        At stride s a frame colors the first count positions of a mapped list, or the z, y, x lattice of an
//        identity box; every other known light takes the color of the kept light leading its block (extendLeaders).
// count is u32 so a >65535-light panel (HUB75 walls) isn't capped by the wire format.
// Show the device's adaptive-downscale factor in the preview bar — only while it's active
// (factor > 1), so the bar stays clean at full resolution. previewStride_ is the per-axis
// downscale: at factor f about 1/f² of the lights carry their own color (f per axis on a 2D grid).
function updatePreviewStatus() {
    const el = document.getElementById("preview-status");
    if (!el) return;
    const parts = [];
    // Name the RIGHT cause: a stride we asked for is the link adapting; a stride above our own
    // request was imposed elsewhere (the device's memory cap, or a coarser co-viewer's request),
    // and targetFps cannot make that finer.
    if (previewStride_ > 1)
        parts.push(`1/${previewStride_} detail` + (previewStride_ > adaptState_.stride ? " · set by device" : " · network speed"));
    const L = layout_;
    if (L && L.n < L.total) parts.push(`${L.n.toLocaleString()} of ${L.total.toLocaleString()} lights`);
    if (L && L.known < L.n) parts.push(`positions ${Math.floor(100 * L.known / L.n)}%`);
    else if (L && showSeqNumbers_ && !L.identity && L.indexKnown < L.n) parts.push(`numbers ${Math.floor(100 * L.indexKnown / L.n)}%`);
    if (effectiveFps_ > 0)  parts.push(`${Math.round(effectiveFps_)} fps`);      // adaptive rate
    if (parts.length) {
        el.textContent = "preview " + parts.join(" · ");
        el.hidden = false;
    } else {
        el.hidden = true;
    }
}

function renderPreviewBinary(buf) {
    if (buf.byteLength < 1) return;
    const view = new DataView(buf);
    const type = view.getUint8(0);
    if (type === 0x03) { parsePreviewCoords(view, buf); return; }
    if (type === 0x02) { renderPreviewFrame(view, buf); return; }
    if (type === 0x04) { parsePreviewAim(view, buf); return; }
}

// Parse the per-frame AIM message: [0x04][count:u32][stride:u16][epoch][reserved][(pan,tilt) x n].
// Kept raw (0..255 per axis) and turned into a direction at draw time, so the browser owns how a
// moving head is DRAWN and the wire only says where it points. A richer visual later (a cone with
// falloff rather than a line) is then a change here alone.
function parsePreviewAim(view, buf) {
    if (buf.byteLength < 9) return;
    const count = view.getUint32(1, true);
    const bytes = buf.byteLength - 9;
    if (count === 0 || bytes < count * 2) { previewAim_ = null; return; }
    // A COPY, not a view: previewAim_ outlives this message (drawBeams reads it on every orbit
    // redraw), and a view onto a recycled receive buffer would render beams from whatever arrived
    // next. renderPreviewFrame copies for the same reason; 2 bytes/light on a cold path.
    previewAim_ = new Uint8Array(new Uint8Array(buf, 9, count * 2));
    // Tag the aim with the frame it was gathered against. aim[k] means "the k-th light of THAT
    // frame", so after a geometry change (new epoch) or a downscale change (new stride) the same
    // index names a different fixture and the beams would point from the wrong heads until the
    // next aim frame. Cheap to carry, and drawBeams simply ignores a mismatch.
    previewAimEpoch_ = view.getUint8(7);
    previewAimStride_ = view.getUint16(5, true) || 1;
    framesSinceAim_ = 0;
}

// One chunk of the layout's positions: normalized (x,y,z) per light, centered on the bounding box
// so the cloud sits around the origin. Chunks fill one list per epoch, in order.
function parsePreviewCoords(view, buf) {
    const hdr = 24;
    if (buf.byteLength < hdr) return;
    const count = view.getUint32(1, true);
    const bx = view.getUint16(5, true), by = view.getUint16(7, true), bz = view.getUint16(9, true);
    const finest = view.getUint16(11, true) || 1;
    const epoch = view.getUint8(13);
    const flags = view.getUint8(14), list = view.getUint8(15);
    const identity = (flags & 1) !== 0;
    const offset = view.getUint32(16, true), total = view.getUint32(20, true);
    const width = list === 1 ? (flags & 2 ? 4 : 2) : 6;   // bytes per entry: a driver index, or (x,y,z)
    // Validate the whole chunk BEFORE mutating any parser state: a truncated or inconsistent one
    // leaves the list and the status line untouched.
    if (identity ? latticeCount(bx, by, bz, 1) !== total : buf.byteLength < hdr + count * width || offset + count > total) return;
    if (list === 1) { parseIndexes(view, hdr, epoch, identity, offset, count, total, width); return; }
    // A geometry change (a new epoch) is a NEW canvas: verdicts measured on the old one do not
    // apply. Restart the verdict counters (the reached detail stays) and re-announce once the
    // new list is in place, so the detail cap sees this layout rather than the previous one.
    const fresh = !layout_ || layout_.epoch !== epoch || layout_.total !== total;
    if (fresh) {
        if (lastEpoch_ !== null && lastEpoch_ !== epoch) {
            adaptState_ = resumePullState(adaptState_);
            adaptFrames_ = 0;
            windowDrops_ = 0;
            budgetPending_ = true;
        }
        lastEpoch_ = epoch;
        const maxDim = Math.max(1, bx, by, bz);
        // The lights each stride keeps: exact on an identity lattice, the list's density otherwise.
        const countAt = countAtStride(total, identity ? 1 : finest, bx, by, bz);
        // The lights held: past MAX_HELD_LIGHTS an identity box keeps a coarser lattice (stride ds), a mapped list its coarsest-first prefix.
        const ds = identity ? heldStride(bx, by, bz) : 1;
        const n = identity ? latticeCount(bx, by, bz, ds) : Math.min(total, MAX_HELD_LIGHTS);
        layout_ = { epoch, identity, total, n, ds, known: 0, box: { x: bx, y: by, z: bz }, maxDim,
                    pos: identity ? identityPositions(bx, by, bz, ds) : new Uint16Array(n * 3),
                    coords: new Float32Array(n * 3), leaders: newLeaders(n), index: null, indexKnown: 0 };
        previewCoords_ = layout_.coords;
        previewCoordCount_ = 0;   // none placed yet: a first chunk past offset 0 waits for chunk 0
        previewMaxDim_ = maxDim;
        previewBox_ = layout_.box;
        detailCap_ = detailStrideCap(countAt);
        previewRgb_ = new Uint8Array(n * 3);
        frameRgb_ = null;
        if (identity) placePositions(0, n);
        if (budgetPending_) {
            // A new canvas: from the coarse start to the lights the link last carried, finer or coarser, since the previous layout's detail measured that layout alone.
            budgetPending_ = false;
            adaptState_.stride = budgetStride(countAt, adaptState_.stride, lightBudget_, detailCap_);
        }
        announceRequest();
    }
    // A chunk that does not continue the list is a duplicate of one already held; past the held prefix it is not kept.
    if (!identity && offset === layout_.known && offset < layout_.n && count > 0) {
        const end = Math.min(offset + count, layout_.n);
        for (let i = 0; i < (end - offset) * 3; i++) layout_.pos[offset * 3 + i] = view.getUint16(hdr + i * 2, true);
        placePositions(offset, end);
    }
    lastChunkAt_ = performance.now();
    pullNext();
    paint();
}

// A chunk of a mapped layout's driver indexes, in its list's order: what the numbers overlay labels each light with.
function parseIndexes(view, hdr, epoch, identity, offset, count, total, width) {
    const L = layout_;
    if (!L || identity || L.epoch !== epoch || L.total !== total) return;   // indexes belong to a list held
    if (!L.index) L.index = new Uint32Array(L.n);
    if (offset === L.indexKnown && offset < L.n && count > 0) {
        const end = Math.min(offset + count, L.n);
        for (let i = offset; i < end; i++) L.index[i] = width === 4 ? view.getUint32(hdr + (i - offset) * 4, true) : view.getUint16(hdr + (i - offset) * 2, true);
        L.indexKnown = end;
    }
    lastChunkAt_ = performance.now();
    pullNext();
    updatePreviewStatus();
    redrawCached();
}

// One request in flight per client, since the device holds one asked offset: the positions first, then,
// while the numbers show on a mapped layout, its driver indexes; with both complete it asks for none.
function pullNext() {
    const L = layout_;
    if (!L) return;
    if (L.known < L.n) requestChunk(L.epoch, 0, L.known);
    else if (showSeqNumbers_ && !L.identity && L.indexKnown < L.n) requestChunk(L.epoch, 1, L.indexKnown);
}

// Normalize positions [from, to) of the layout's list into drawing coordinates, and count them known.
function placePositions(from, to) {
    const L = layout_, m = L.maxDim, b = L.box;
    for (let i = from * 3; i < to * 3; i += 3) {
        L.coords[i] = L.pos[i] / m - 0.5 * b.x / m;
        L.coords[i + 1] = L.pos[i + 1] / m - 0.5 * b.y / m;
        L.coords[i + 2] = L.pos[i + 2] / m - 0.5 * b.z / m;
    }
    L.known = to;
    previewCoordCount_ = to;
    updatePreviewStatus();
}

// Ask the device for `list` from `offset` ([0x52][list:u8][offset:u32]), at most once per half second for
// each (epoch, list, offset): the answer is paced by the drain, and a chunk's arrival asks the next one at once.
function requestChunk(epoch, list, offset) {
    const now = performance.now();
    const key = (epoch * 2 + list) * 4294967296 + offset;
    if (key === lastTableKey_ && now - lastTableReq_ < 500) return;
    lastTableKey_ = key;
    lastTableReq_ = now;
    if (sendRequest_) sendRequest_([0x52, list, offset & 0xff, (offset >>> 8) & 0xff, (offset >>> 16) & 0xff, offset >>> 24]);
}

// Color every known light from the last frame, each from the kept light leading its block, and draw.
// No frame yet draws the layout dark, so a fresh page shows its shape the instant positions arrive.
function paint() {
    const L = layout_;
    if (!L) return;
    if (!frameRgb_) { drawLights(null); return; }
    extendLeaders(L.leaders, L.pos, L.known, L.identity, L.box, frameStride_, frameCount_);
    const map = L.leaders.map, out = previewRgb_, rgb = frameRgb_;
    for (let i = 0; i < L.known; i++) {
        const k = map[i], o = i * 3;
        if (k === UNMAPPED) { out[o] = out[o + 1] = out[o + 2] = 0; continue; }
        out[o] = rgb[k * 3]; out[o + 1] = rgb[k * 3 + 1]; out[o + 2] = rgb[k * 3 + 2];
    }
    drawLights(out);
}

function renderPreviewFrame(view, buf) {
    if (!gl) initWebGL();
    if (!gl) return;
    // Header: [0x02][count:u32][stride:u16][epoch][drops] = 9 bytes. Validate the WHOLE frame
    // before feeding the adaptation counters: a truncated frame is not a delivered frame, and
    // counting its drops byte would steer the controller on garbage.
    if (buf.byteLength < 9) return;
    const count = view.getUint32(1, true);
    const stride = view.getUint16(5, true) || 1;
    const epoch = view.getUint8(7);
    if (buf.byteLength < 9 + count * 3) return;
    adaptFrames_++;                     // the controller's measurement: frames that actually arrived
    // A new epoch's frames come before its positions, at the coarse start: they must not overwrite the budget the first chunk applies.
    if (lastEpoch_ !== null && epoch !== lastEpoch_) budgetPending_ = true;
    lastFrameCount_ = count;
    lastFrameStride_ = stride;
    windowDrops_ += view.getUint8(8);   // sum the device's drop reports over the controller window
    // The positions are kept per epoch: a frame of a layout the browser holds no list for asks for its first chunk.
    if (!layout_ || epoch !== layout_.epoch) { requestChunk(epoch, 0, 0); return; }
    // A mapped frame colors at most the lights its list holds: one with more belongs to another
    // layout under a reused epoch (a device reboot), so the list starts over.
    if (!layout_.identity && count > layout_.total) { layout_ = null; requestChunk(epoch, 0, 0); return; }
    previewStride_ = stride;
    // A COPY, because this outlives the message: a chunk arriving later is colored from it, and a
    // view onto a recycled receive buffer would color lights from whatever arrived next.
    frameRgb_ = new Uint8Array(buf.slice(9, 9 + count * 3));
    frameStride_ = stride;
    frameCount_ = count;
    // The first aim frame changes what the scene CONTAINS: beams extend well past the fixtures,
    // and a fit measured before they existed frames only the heads. Re-arm the auto-fit once so
    // the next one accounts for them; `sawAim_` keeps it to once, not once per aim frame.
    if (previewAim_ && !sawAim_) { sawAim_ = true; camAutoFit = true; }
    // Beams are only real while the device is still SENDING aim. It stops the moment the rig
    // stops carrying motion channels (PreviewDriver gates on fixtureChannels().movable()), but a
    // cached previewAim_ would go on drawing the last aim forever: selecting a plain effect then
    // showed beams on every light. The device alternates aim and color frames, so a couple of
    // color frames with no aim between them means the aim stream has ended.
    if (previewAim_ && ++framesSinceAim_ > kAimStaleFrames) { previewAim_ = null; sawAim_ = false; }
    paint();
    measureFrameRate();
}

// Effective preview frame rate, measured browser-side as a SLIDING-WINDOW COUNT: how many frames
// arrived in the last second of wall time. The device drains each resumable frame across transport
// ticks, so frames arrive BURSTY (several back-to-back, then a gap) — an instantaneous 1000/Δt
// reading would spike to absurd values on a 0 ms gap (the "200 fps" artifact). Counting over a
// fixed window is immune to that: it's the true delivered rate. performance.now() is the standard
// high-resolution browser clock.
const frameStamps_ = [];        // arrival times (ms) within the trailing window
let effectiveFps_ = 0;
function measureFrameRate() {
    const now = performance.now();
    frameStamps_.push(now);
    const cutoff = now - 1000;                                  // 1-second trailing window
    while (frameStamps_.length && frameStamps_[0] < cutoff) frameStamps_.shift();
    effectiveFps_ = frameStamps_.length;                        // frames in the last second = fps
    updatePreviewStatus();
}

// Build the vertex buffer from previewCoords_ + per-light color and (re)start the render loop.
// rgb may be null — then every light is drawn off (the shader's placeholder ring), so the grid
// LAYOUT shows the instant the positions arrive (a fresh page / UI refresh), before any
// color frame. A color frame then calls this again with its rgb to light the scene.
function drawLights(rgb) {
    if (!gl) initWebGL();
    if (!gl) return;
    if (!previewCoords_ || previewCoordCount_ === 0) return;
    const n = previewCoordCount_;

    if (!vertsBuf || vertsBuf.length < n * 6) vertsBuf = new Float32Array(n * 6);
    let vi = 0;
    for (let i = 0; i < n; i++) {
        // Include EVERY light, dark ones too: the shader draws an off LED as a faint
        // placeholder ring (a lit one as a solid disc), so the grid shape stays visible
        // and an all-off scene shows the layout instead of a black screen.
        vertsBuf[vi++] = previewCoords_[i * 3 + 0];
        vertsBuf[vi++] = previewCoords_[i * 3 + 1];
        vertsBuf[vi++] = previewCoords_[i * 3 + 2];
        vertsBuf[vi++] = rgb ? rgb[i * 3] / 255 : 0;
        vertsBuf[vi++] = rgb ? rgb[i * 3 + 1] / 255 : 0;
        vertsBuf[vi++] = rgb ? rgb[i * 3 + 2] / 255 : 0;
    }
    const vertCount = vi / 6;

    if (vi === 0) return;  // no coords at all — keep the last geometry, let rAF idle
    lastVerts = vertsBuf.subarray(0, vi);
    vertsDirty_ = true;
    lastVertCount = vertCount;
    lastMaxDim = previewMaxDim_;

    if (camAutoFit && previewBox_) {
        camAutoFit = false;
        const canvas = document.getElementById("preview");
        const aspect = canvas ? canvas.clientWidth / Math.max(1, canvas.clientHeight) : 1;
        const bx = previewBox_.x, by = previewBox_.y, bz = previewBox_.z;
        let halfExtent = 0.5 * Math.sqrt(bx * bx + by * by + bz * bz) / previewMaxDim_;
        // With moving heads the BEAMS are most of what is on screen, and they all start at the
        // fixtures and run outward, so the lit volume sits well to one side of the fixture
        // centroid. Orbiting around that centroid then feels like orbiting a point behind the
        // rig. Pivot on the middle of the beams instead, and widen the fit to include them.
        // The pivot stays on the FIXTURES (the positions are already box-centered on them,
        // so that is the origin). Deliberately not the beams' midpoint: beams swing as the rig
        // moves, and a pivot that drifted with them would make the scene wander under a drag.
        // The fit still widens for the beams so they stay in frame.
        if (previewAim_) halfExtent += BEAM_LEN / 2;
        const fitDist = halfExtent / Math.tan(fov / 2) * (aspect < 1 ? 1 / aspect : 1) * 1.1;
        camDist = Math.max(0.5, Math.min(10, fitDist));
    }

    if (!glLoopRunning) startRenderLoop();
}

function redrawCached() {
    if (!lastVerts) return;
    if (!glLoopRunning) startRenderLoop();
}

// The preview "reset" (⌖) button: restore the WHOLE preview to defaults — camera, dot-size
// slider, sequence-number toggle, and the layout. One button clears every preview
// preference (all browser-local; nothing touches the device). Lives here since it owns the
// camera + dot/number state; the layout part defers to setupLayout's resetLayout_ hook.
function resetCamera() {
    // Camera: forget the saved orbit + re-fit on the next frame.
    localStorage.removeItem("mm_cam");
    camTheta = Math.PI;
    camPhi = 0.4;
    camTgtX = camTgtY = camTgtZ = 0;   // recenter the pan target (cursor-zoom resets too)
    camAutoFit = true;

    // Dot size: back to the auto "filled-panel" base (1×); sync the slider control.
    dotScale_ = 1;
    localStorage.removeItem("mm_preview_dot");
    const dotSlider = document.getElementById("preview-dot");
    if (dotSlider) dotSlider.value = "1";

    // Sequence numbers: off; clear the № button's active state.
    showSeqNumbers_ = false;
    document.getElementById("preview-numbers")?.classList.remove("active");

    // Layout: back to the width's own layout, not dismissed, the default sizes and popup place.
    if (resetLayout_) resetLayout_();

    if (lastVerts) redrawCached();
}

function startRenderLoop() {
    if (glLoopRunning) return;
    glLoopRunning = true;
    function loop() {
        if (!lastVerts) { glLoopRunning = false; return; }
        drawVerts();
        requestAnimationFrame(loop);
    }
    requestAnimationFrame(loop);
}

// The per-frame observer onDrawn installs, null when nothing records.
let drawn_ = null;

function drawVerts() {
    if (!gl || !lastVerts || !glLocs) return;
    const canvas = document.getElementById("preview");
    const cw = Math.round(canvas.clientWidth), ch = Math.round(canvas.clientHeight);
    if (canvas.width !== cw || canvas.height !== ch) {
        canvas.width = cw;
        canvas.height = ch;
    }
    gl.viewport(0, 0, canvas.width, canvas.height);

    // Eye orbits the target at camDist; the view looks AT the target (not the origin), so
    // cursor-anchored zoom can pan the target without changing the orbit angles.
    const ex = camTgtX + camDist * Math.cos(camPhi) * Math.sin(camTheta);
    const ey = camTgtY + camDist * Math.sin(camPhi);
    const ez = camTgtZ + camDist * Math.cos(camPhi) * Math.cos(camTheta);
    const mvp = buildMVP(ex, ey, ez, camTgtX, camTgtY, camTgtZ, canvas.width / Math.max(1, canvas.height));

    // alpha:false context — clear to page background color so the canvas
    // blends seamlessly in both light and dark themes. Read from <body>, not
    // <html>: the theme override is `body[data-theme="light"]`, so --bg-0 is
    // redefined on the body; getComputedStyle(documentElement) would only ever
    // see the dark :root default and never the light override.
    const bg = getComputedStyle(document.body).getPropertyValue("--bg-0").trim();
    const m = bg.match(/^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i);
    if (m) {
        const cr = parseInt(m[1],16)/255, cg = parseInt(m[2],16)/255, cb = parseInt(m[3],16)/255;
        gl.clearColor(cr, cg, cb, 1.0);
        // Kept for drawBeams: an ADDITIVE ghost beam can only brighten, so on a light theme it
        // has to be drawn a different way to be seen at all (see drawBeams).
        bgLuma_ = 0.2126 * cr + 0.7152 * cg + 0.0722 * cb;
    }
    gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);

    gl.bindBuffer(gl.ARRAY_BUFFER, glBuffer);
    // Uploaded once per change, not per animation frame: an orbit redraws what the GPU holds.
    if (vertsDirty_) { gl.bufferData(gl.ARRAY_BUFFER, lastVerts, gl.DYNAMIC_DRAW); vertsDirty_ = false; }

    gl.enableVertexAttribArray(glLocs.aPos);
    gl.enableVertexAttribArray(glLocs.aCol);
    gl.vertexAttribPointer(glLocs.aPos, 3, gl.FLOAT, false, 24, 0);
    gl.vertexAttribPointer(glLocs.aCol, 3, gl.FLOAT, false, 24, 12);

    gl.uniformMatrix4fv(glLocs.uMVP, false, mvp);
    // Size each dot to the spacing between the SAMPLED points so the layout reads as a filled
    // panel (¾ light, ¼ gap) at any size — a big grid is spatially downsampled (the device
    // sends ~1800 lattice points), so sizing by the full dimension left each dot a fraction of
    // its cell with big gaps. The sampled points fill the bounding box uniformly, so the pitch
    // between neighbors (in grid units) is (boxVolume / count)^(1/activeDims): the square root
    // for a flat grid, the CUBE root for a 3D volume (a cube's points spread over depth, so a
    // flat √ undercounts the pitch and the dots come out too small — the 3D-gap bug). Convert
    // that grid pitch to on-screen pixels (canvas px per grid unit) and take 75% of it. The
    // shader depth-corrects per point, so zooming still enlarges the dots beyond this base.
    const bX = previewBox_ ? Math.max(1, previewBox_.x) : 1;
    const bY = previewBox_ ? Math.max(1, previewBox_.y) : 1;
    const bZ = previewBox_ ? Math.max(1, previewBox_.z) : 1;
    const dims = (previewBox_ ? [bX, bY, bZ].filter(d => d > 1).length : 2) || 1;  // active axes
    const volume = (bX > 1 ? bX : 1) * (bY > 1 ? bY : 1) * (bZ > 1 ? bZ : 1);
    const gridPitch = Math.pow(volume / Math.max(1, lastVertCount), 1 / dims);     // grid units
    const pxPerGridUnit = canvas.width / lastMaxDim;
    const pointSize = Math.max(2, gridPitch * pxPerGridUnit * 0.75 * dotScale_);
    gl.uniform1f(glLocs.uPointSize, pointSize);
    // LOD: the off-LED placeholder rings are useful when sprites are big enough to show a
    // hollow rim, but become visual mud once sprites are tiny (a dense grid zoomed out).
    // Fade them by base sprite size — full rings ≥8px, gone ≤4px — so the layout shows on
    // small/zoomed grids and the lit pattern reads cleanly when dense. Lit dots are never
    // faded (their alpha ignores uRingFade in the shader).
    let ringFade = Math.max(0, Math.min(1, (pointSize - 4) / 4));
    // A VOLUME needs the opposite of a flat grid. On a panel the placeholders sit in one plane and
    // an opaque one costs nothing; in a cube every dark LED is in front of some other LED, so at a
    // large dot size the placeholders stack into a solid grey wall and the lit pattern inside it
    // cannot be seen at all. Fade them by the depth they have to be seen through, and further as
    // the dots grow: the layout still reads, and the effect shows through it.
    if (dims > 2) {
        // A volume stacks its placeholders: seen through N slices they compose as 1-(1-a)^N, so
        // the same alpha that is a light tint on a panel is a wall in a cube. Solve for the per-LED
        // value that holds the TOTAL at a quarter whatever the depth, so the layout stays readable
        // without hiding the effect inside it. (The occlusion itself is fixed above, by not writing
        // depth; this is what keeps the remaining tint from adding up.)
        const kVolumeHaze = 0.25;
        const perLed = 1 - Math.pow(1 - kVolumeHaze, 1 / Math.max(1, bZ));
        ringFade = Math.min(ringFade, perLed / 0.22);   // 0.22 is the shader's base alpha
    }
    gl.uniform1f(glLocs.uRingFade, ringFade);

    // Two passes so lit LEDs always sit ABOVE the grey placeholders. On a flat grid all LEDs share
    // a z-plane, so a single pass let draw order + z-fighting clip a lit dot behind a neighbor's
    // placeholder. Pass 1 draws the off-LED placeholders, pass 2 the lit ones with depthFunc LEQUAL
    // so they land on top.
    // Placeholders do NOT write depth. They are decoration, not geometry: an unlit LED that
    // occupies the depth buffer HIDES every lit LED behind it, however transparent it looks, since
    // the depth test rejects the later fragment before its alpha is ever considered. That is what
    // made a cube a solid wall at large dot sizes: not the grey, the depth. With the write off, a
    // dark LED tints what is behind it and nothing more, so a volume is seen through.
    // Pass 1, placeholders: depth TEST on (they hide behind lit LEDs in front of them) but depth
    // WRITE off, so an unlit LED never occupies the buffer.
    gl.depthMask(false);
    gl.uniform1f(glLocs.uLitPass, 0.0);
    gl.drawArrays(gl.POINTS, 0, lastVertCount);
    // Pass 2, lit LEDs: depth write back ON, so they depth-sort against EACH OTHER in a volume.
    // Leaving it off here was the bug's other half: a lit LED at the back of a cube then drew over
    // one at the front, because nothing recorded which was nearer.
    gl.depthMask(true);
    gl.depthFunc(gl.LEQUAL);                            // beats a co-located placeholder
    gl.uniform1f(glLocs.uLitPass, 1.0);
    gl.drawArrays(gl.POINTS, 0, lastVertCount);
    gl.depthFunc(gl.LESS);

    drawBoundingBox(mvp);
    drawBeams(mvp);
    drawSeqLabels(mvp, canvas, pointSize);
    // In the same task as the draw, so the canvas still holds the frame without preserveDrawingBuffer.
    if (drawn_) drawn_(canvas);
}

// Faint wireframe cuboid around the light volume. Rebuilt only when the box extent
// changes (cached by boxKey). Half-extents are box/2/maxDim — matching the same
// normalisation the point coords use (pos/maxDim - 0.5*box/maxDim), so the cuboid's
// faces pass through the outermost LED centers.
// Draw each moving head's beam: a short 3D ray from the fixture in the direction it is aimed.
//
// Returns immediately when the rig has no aim data, which is every LED strip and panel: the device
// does not send the 0x04 message for those, so previewAim_ stays null and this is one test.
//
// Pan/tilt arrive as the fixture's own 0..255 bytes, and are turned into a direction HERE rather
// than on the device: the wire says where the head points, the browser decides what that looks
// like. Drawing it as a line rather than a cone is deliberate for now, since beam width and throw
// distance are fixture attributes the fixture model does not carry yet, and a cone would mean
// inventing them.
// The unit direction head `i` points, from its raw (pan, tilt) bytes.
//
// A fixture's pan sweeps horizontally and its tilt vertically, both centered at 128, mapped onto
// the fixture's real travel: 540 degrees of pan, 180 of tilt on a typical head.
//
// A rest beam points along -Z, OUT of the layout toward the viewer. Z is the scene's depth axis
// (architecture.md: 2D is the (x,y) face and 3D adds slices across Z), so X and Y are where the
// fixtures are ARRANGED and Z is the only axis free to shine along. Aiming down -Y instead would
// send each head along the axis its neighbors occupy, which is what a 1 x N chain of heads made
// obvious: every beam ran through the next fixture.
//
// Pan then sweeps in the (x,z) plane and tilt lifts toward +Y, so a centered head points straight
// out and the controls read the way they do on a real fixture. Written as sin/cos of the same
// angle so the direction is UNIT length: the cone's cross-axes are only unit (and the cone only
// round) when it is.
function beamDirection(i) {
    const pan  = ((previewAim_[i * 2 + 0] - 128) / 128) * Math.PI * 1.5;   // +-270 degrees
    const tilt = ((previewAim_[i * 2 + 1] - 128) / 128) * (Math.PI / 2);   // +-90 degrees
    const st = Math.sin(tilt), ctd = Math.cos(tilt);
    return {dx: Math.sin(pan) * ctd, dy: st, dz: -Math.cos(pan) * ctd};
}

// The position of the aim frame's head `i` among the held lights: a mapped frame's light i is the list's position i.
function aimPosition(i) {
    return layout_.identity ? latticePointIndex(i, layout_.box, previewAimStride_, layout_.ds) : i;
}

function drawBeams(mvp) {
    if (!previewAim_ || !previewCoords_ || !beamProgram) return;
    // Stale aim: gathered against another layout, so its indices name other fixtures now. Skip
    // until the next aim frame rather than draw beams from the wrong heads.
    if (!layout_ || previewAimEpoch_ !== layout_.epoch) return;
    const n = previewAim_.length >> 1;
    if (n === 0) return;

    // The technique stage visualizers use for a cheap beam, and the reason each part is here:
    //   SOLID tapered geometry, radius 0 at the fixture widening to the far end, so it reads as a
    //     beam rather than an outline;
    //   ADDITIVE blending, so two beams crossing brighten where they overlap, which is what light
    //     in air actually does and is the cue that sells it;
    //   depth WRITE off, so beams never occlude each other or the lights behind them (they are
    //     participating media, not surfaces), while still being depth-TESTED against the scene;
    //   a very low alpha, faded along the length and toward the edge, so it glows rather than
    //     looking like a plastic cone.
    const SEG  = 12;           // radial segments: round enough at this size, cheap enough for a rig
    const LEN  = BEAM_LEN;     // beam length as a fraction of the scene, so it reads at any rig size
    const RAD  = 0.10;         // end-face radius: a stage beam, not a floodlight
    const HEAD_I = 0.85;       // intensity at the fixture
    const GHOST_I = 0.10;      // a dark head's aim indicator: visible, never mistakable for output
    // Two triangles per segment (a quad from the apex ring to the end ring), 3 verts each, 7
    // floats per vert (x, y, z, intensity, r, g, b).
    const FPV = 7;
    const FLOATS_PER_BEAM = SEG * 6 * FPV;
    const need = n * FLOATS_PER_BEAM;
    if (!beamVerts_ || beamVerts_.length < need) beamVerts_ = new Float32Array(need);

    // Lit beams and ghosts need DIFFERENT blending (see the draw calls below), so they are built
    // into one buffer in two runs: lit first, ghosts after, and each is drawn with its own mode.
    // Two passes over the heads, no second allocation.
    let k = 0;
    let ghostStart = 0;
    for (let pass = 0; pass < 2; pass++) {
    const wantGhost = pass === 1;
    if (wantGhost) ghostStart = k;
    for (let i = 0; i < n; i++) {
        const p = aimPosition(i);
        if (p >= layout_.known) continue;   // a head whose position has not arrived yet
        const x = previewCoords_[p * 3 + 0];
        const y = previewCoords_[p * 3 + 1];
        const z = previewCoords_[p * 3 + 2];

        const {dx, dy, dz} = beamDirection(i);

        // Two axes across the beam. u = d x world, picking the world axis the beam is LEAST
        // aligned to so the cross never collapses: a head at rest points straight along -Z,
        // exactly where a fixed up-vector aligned to Z would degenerate to zero.
        const wy = Math.abs(dy) < 0.9 ? 1 : 0;
        const wz = wy ? 0 : 1;
        let ux = dy * wz - dz * wy;
        let uy = dz * 0  - dx * wz;
        let uz = dx * wy - dy * 0;
        const ul = Math.hypot(ux, uy, uz) || 1;
        ux /= ul; uy /= ul; uz /= ul;
        const vx = dy * uz - dz * uy, vy = dz * ux - dx * uz, vz = dx * uy - dy * ux;

        const cx = x + dx * LEN, cy = y + dy * LEN, cz = z + dz * LEN;   // end-face center

        // The beam takes the color the FIXTURE is emitting, which is how a visualizer reads as
        // a lighting plot rather than a diagram: a rig of blue beams with one amber head shows
        // the amber head at a glance. Normalized to the brightest channel so a dim fixture still
        // shows its HUE (a beam at 10% is a dim beam of the same color, not a grey one); the
        // per-vertex intensity above already carries the brightness falloff.
        //
        // Whole cone, not just a core: an air beam is one volume of scattered light, so tinting
        // only the center would read as two separate objects. The shader instead desaturates the
        // hot core toward white, which is the real effect that "colored edges, white middle"
        // describes.
        let br = 1.0, bg = 0.93, bb = 0.75;   // warm white until a color frame arrives
        let headI = HEAD_I;
        const haveColor = frameRgb_ !== null;
        if (!haveColor && wantGhost) continue;   // no frame yet: a normal warm-white beam, pass 0
        if (haveColor) {
            const r8 = previewRgb_[p * 3], g8 = previewRgb_[p * 3 + 1], b8 = previewRgb_[p * 3 + 2];
            const peak = Math.max(r8, g8, b8);
            if ((peak === 0) !== wantGhost) continue;   // this head belongs to the other pass
            if (peak > 0) {
                br = r8 / peak; bg = g8 / peak; bb = b8 / peak;
            } else {
                // A blacked-out head keeps a GHOST beam: it still has an aim, and where a dark
                // head points is exactly what someone watches while programming a move. Drawn
                // faint and neutral so it never reads as emitted light (the rig's real state
                // stays honest), but bright enough to show the direction, the same trick
                // drawLights uses when it draws an off light as a placeholder ring.
                br = bg = bb = 1.0;
                headI = GHOST_I;
            }
        }

        for (let sgi = 0; sgi < SEG; sgi++) {
            const a0 = (sgi / SEG) * Math.PI * 2, a1 = ((sgi + 1) / SEG) * Math.PI * 2;
            const c0 = Math.cos(a0) * RAD, s0 = Math.sin(a0) * RAD;
            const c1 = Math.cos(a1) * RAD, s1 = Math.sin(a1) * RAD;
            const e0x = cx + ux * c0 + vx * s0, e0y = cy + uy * c0 + vy * s0, e0z = cz + uz * c0 + vz * s0;
            const e1x = cx + ux * c1 + vx * s1, e1y = cy + uy * c1 + vy * s1, e1z = cz + uz * c1 + vz * s1;

            // Apex is a point, so both triangles share it; the far ring fades to nothing, which is
            // the length falloff. Edge falloff comes free: the cone is thinnest (least overlapping
            // geometry) at its silhouette.
            const vert = (vx_, vy_, vz_, vi_) => {
                beamVerts_[k++] = vx_; beamVerts_[k++] = vy_; beamVerts_[k++] = vz_;
                beamVerts_[k++] = vi_;
                beamVerts_[k++] = br;  beamVerts_[k++] = bg;  beamVerts_[k++] = bb;
            };
            vert(x, y, z, headI);
            vert(e0x, e0y, e0z, 0);
            vert(e1x, e1y, e1z, 0);

            // A second, narrower inner triangle brightens the core, so the beam has a hot center
            // and soft edges rather than a flat wash.
            vert(x, y, z, headI);
            const coreI = 0.25 * (headI / HEAD_I);   // the core scales with the head, so a ghost stays faint
            vert(cx + (e0x - cx) * 0.35, cy + (e0y - cy) * 0.35, cz + (e0z - cz) * 0.35, coreI);
            vert(cx + (e1x - cx) * 0.35, cy + (e1y - cy) * 0.35, cz + (e1z - cz) * 0.35, coreI);
        }
    }
    }

    if (k === 0) return;
    const verts = k / FPV;
    const litVerts = ghostStart / FPV;
    gl.useProgram(beamProgram);
    gl.bindBuffer(gl.ARRAY_BUFFER, beamBuffer);
    gl.bufferData(gl.ARRAY_BUFFER, beamVerts_.subarray(0, k), gl.DYNAMIC_DRAW);
    const STRIDE = FPV * 4;
    gl.enableVertexAttribArray(beamLocs.aPos);
    gl.vertexAttribPointer(beamLocs.aPos, 3, gl.FLOAT, false, STRIDE, 0);
    gl.enableVertexAttribArray(beamLocs.aI);
    gl.vertexAttribPointer(beamLocs.aI, 1, gl.FLOAT, false, STRIDE, 12);
    gl.enableVertexAttribArray(beamLocs.aColor);
    gl.vertexAttribPointer(beamLocs.aColor, 3, gl.FLOAT, false, STRIDE, 16);
    gl.uniformMatrix4fv(beamLocs.uMVP, false, mvp);

    gl.depthMask(false);                  // media, not surfaces: never occlude what is behind

    // Lit beams: ADDITIVE, so crossing beams brighten where they overlap, which is what light in
    // air does and is the cue that sells it.
    if (litVerts > 0) {
        gl.blendFunc(gl.SRC_ALPHA, gl.ONE);
        gl.drawArrays(gl.TRIANGLES, 0, litVerts);
    }

    // Ghost beams (a dark head's aim) cannot use the same blend on a LIGHT theme: additive only
    // ever brightens, and nothing brightens visibly against a near-white background. So a ghost
    // darkens there instead, which is the only direction with contrast to spare. On a dark theme
    // it stays additive like everything else.
    if (verts > litVerts) {
        if (bgLuma_ > 0.5) gl.blendFunc(gl.ZERO, gl.ONE_MINUS_SRC_ALPHA);   // darken toward the bg
        else               gl.blendFunc(gl.SRC_ALPHA, gl.ONE);              // brighten as usual
        gl.drawArrays(gl.TRIANGLES, litVerts, verts - litVerts);
    }

    gl.depthMask(true);
    gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);   // restore for the rest of the scene

    gl.disableVertexAttribArray(beamLocs.aI);
    gl.disableVertexAttribArray(beamLocs.aColor);
    gl.useProgram(glProgram);   // restore the points program, as drawBoundingBox does
}

function drawBoundingBox(mvp) {
    if (!lineProgram || !previewBox_ || !previewMaxDim_) return;
    const md = previewMaxDim_;
    const key = previewBox_.x + "x" + previewBox_.y + "x" + previewBox_.z + "@" + md;
    if (key !== boxKey) {
        const hx = (previewBox_.x) / 2 / md, hy = (previewBox_.y) / 2 / md, hz = (previewBox_.z) / 2 / md;
        // 8 corners → 12 edges → 24 endpoints.
        const c = [
            [-hx,-hy,-hz],[ hx,-hy,-hz],[ hx, hy,-hz],[-hx, hy,-hz],
            [-hx,-hy, hz],[ hx,-hy, hz],[ hx, hy, hz],[-hx, hy, hz],
        ];
        const E = [[0,1],[1,2],[2,3],[3,0],[4,5],[5,6],[6,7],[7,4],[0,4],[1,5],[2,6],[3,7]];
        boxVerts = new Float32Array(E.length * 6);
        let k = 0;
        for (const [a, b] of E) { boxVerts.set(c[a], k); k += 3; boxVerts.set(c[b], k); k += 3; }
        boxKey = key;
    }
    gl.useProgram(lineProgram);
    gl.bindBuffer(gl.ARRAY_BUFFER, lineBuffer);
    gl.bufferData(gl.ARRAY_BUFFER, boxVerts, gl.DYNAMIC_DRAW);
    gl.enableVertexAttribArray(lineLocs.aPos);
    gl.vertexAttribPointer(lineLocs.aPos, 3, gl.FLOAT, false, 0, 0);
    gl.uniformMatrix4fv(lineLocs.uMVP, false, mvp);
    // Faint, theme-neutral grey — visible on both dark and light backgrounds.
    gl.uniform4f(lineLocs.uColor, 0.5, 0.5, 0.55, 0.25);
    gl.drawArrays(gl.LINES, 0, boxVerts.length / 3);
    gl.useProgram(glProgram);   // restore the points program for the next frame
}

// Sequence-number overlay. WebGL point sprites can't draw text, so each light's index is
// rendered onto a 2D canvas laid over #preview: project the light's position through the
// SAME mvp the GL render uses (so labels track LEDs in 2D AND 3D layouts), to a screen
// pixel, and draw its number. Legibility LOD: a number is drawn only if it FITS INSIDE its
// light bulb (the on-screen sprite), so it never overflows onto neighbors. The font is
// sized to the sprite, so as you zoom in (sprites grow, depth-corrected) more numbers fit
// and appear; zoomed out on a dense grid they don't fit and stay hidden. Behind-camera
// points (w ≤ 0) are skipped — essential for 3D.
function drawSeqLabels(mvp, glCanvas, pointSize) {
    const lc = document.getElementById("preview-labels");
    if (!lc) return;
    // Match the overlay to the GL canvas's on-screen box (the pane also holds the bar
    // above the canvas, so anchor to #preview's rect, not the pane's).
    const gr = glCanvas.getBoundingClientRect();
    const pr = lc.parentElement.getBoundingClientRect();
    lc.style.left = (gr.left - pr.left) + "px";
    lc.style.top = (gr.top - pr.top) + "px";
    lc.style.width = gr.width + "px";
    lc.style.height = gr.height + "px";
    const W = Math.max(1, Math.round(gr.width)), H = Math.max(1, Math.round(gr.height));
    if (lc.width !== W || lc.height !== H) { lc.width = W; lc.height = H; }
    const ctx = lc.getContext("2d");
    ctx.clearRect(0, 0, W, H);

    if (!showSeqNumbers_ || !layout_ || !previewCoords_ || previewCoordCount_ === 0) return;

    // Project every sent point; keep those in front of the camera + inside the viewport.
    // mvp is column-major: clip[r] = Σ_c mvp[c*4+r] * v[c].
    const proj = [];
    for (let i = 0; i < previewCoordCount_; i++) {
        const x = previewCoords_[i*3], y = previewCoords_[i*3+1], z = previewCoords_[i*3+2];
        const cw = mvp[3] * x + mvp[7] * y + mvp[11] * z + mvp[15];
        if (cw <= 0) continue;                                   // behind the camera (3D)
        const cx = mvp[0] * x + mvp[4] * y + mvp[8]  * z + mvp[12];
        const cy = mvp[1] * x + mvp[5] * y + mvp[9]  * z + mvp[13];
        const sx = (cx / cw * 0.5 + 0.5) * W;
        const sy = (1 - (cy / cw * 0.5 + 0.5)) * H;              // GL y-up → canvas y-down
        if (sx < 0 || sx > W || sy < 0 || sy > H) continue;      // off-screen
        // The bulb's on-screen diameter, in CSS px. The shader's gl_PointSize = uPointSize/w
        // (same depth correction) is clamped to glMaxPointSize by the driver, so the DRAWN
        // bulb can't exceed that — clamp here too (in backing px) before converting to CSS
        // px (sprite px are backing px; the overlay is CSS px), or the fit-check would
        // believe a bulb is bigger than it renders and labels would never appear at the cap.
        const cssPerBacking = W / glCanvas.width;
        const diam = Math.min(pointSize / cw, glMaxPointSize) * cssPerBacking;
        // Label = the driver index: the list position on an identity layout; on a mapped one, whose list
        // runs coarsest level first, the index fetched for it (none yet: no label).
        const n = layout_.identity ? latticePointIndex(i, layout_.box, layout_.ds) : (layout_.index && i < layout_.indexKnown ? layout_.index[i] : -1);
        if (n < 0) continue;
        proj.push({ n, sx, sy, depth: cw, diam });
    }
    if (proj.length === 0) return;

    // Nearest first so a label drawn later (farther) doesn't overwrite a closer one's slot.
    proj.sort((a, b) => a.depth - b.depth);
    ctx.textAlign = "center";
    ctx.textBaseline = "middle";
    for (const p of proj) {
        const t = String(p.n);
        // "Fits in the bulb or hide": size the font so the number's WIDTH fills ~85% of the
        // bulb (monospace digit ≈ 0.6em wide, so width ≈ digits*0.6*fontPx), capped so a
        // 1-digit number isn't comically tall. Draw only if the resulting font is readable
        // (≥7px). A dense grid zoomed out → tiny bulbs → fontPx<7 → hidden; zoom in → bulbs
        // grow → the same numbers cross 7px and appear. (A 3-digit number needs a ~3× bigger
        // bulb than a 1-digit one to show — exactly right: more digits need more room.)
        const widthLimited = (p.diam * 0.85) / (t.length * 0.6);
        const fontPx = Math.min(widthLimited, p.diam * 0.8);
        if (fontPx < 7) continue;                       // too small to read at this zoom
        ctx.font = `${fontPx}px ui-monospace, monospace`;
        // A dark halo so the number reads over both lit LEDs and the dark background.
        ctx.lineWidth = Math.max(2, fontPx * 0.18);
        ctx.strokeStyle = "rgba(0,0,0,0.85)";
        ctx.strokeText(t, p.sx, p.sy);
        ctx.fillStyle = "#fff";
        ctx.fillText(t, p.sx, p.sy);
    }
}

function buildMVP(ex, ey, ez, tx, ty, tz, aspect) {
    // forward = normalize(target - eye)
    const dx = tx - ex, dy = ty - ey, dz = tz - ez;
    const fLen = Math.sqrt(dx*dx + dy*dy + dz*dz) || 1;
    const fx = dx/fLen, fy = dy/fLen, fz = dz/fLen;
    // Right = cross(forward, (0,1,0))
    let rx = fz, ry = 0, rz = -fx;
    const rLen = Math.sqrt(rx*rx + ry*ry + rz*rz) || 1;
    rx /= rLen; ry /= rLen; rz /= rLen;
    // Up = cross(right, forward)
    const ux = ry*fz - rz*fy, uy = rz*fx - rx*fz, uz = rx*fy - ry*fx;

    const view = [
        rx, ux, -fx, 0,
        ry, uy, -fy, 0,
        rz, uz, -fz, 0,
        -(rx*ex+ry*ey+rz*ez), -(ux*ex+uy*ey+uz*ez), (fx*ex+fy*ey+fz*ez), 1
    ];

    // near is small so a deep zoom-in (camDist down to CAM_MIN) doesn't clip the LEDs in
    // front of the camera away before their sequence numbers get big enough to read.
    const near = 0.01, far = 50, fov = 0.8;
    const f = 1 / Math.tan(fov / 2);
    const proj = [
        f/aspect, 0, 0, 0,
        0, f, 0, 0,
        0, 0, (far+near)/(near-far), -1,
        0, 0, 2*far*near/(near-far), 0
    ];

    const m = new Float32Array(16);
    for (let i = 0; i < 4; i++) {
        for (let j = 0; j < 4; j++) {
            m[j*4+i] = 0;
            for (let k = 0; k < 4; k++) {
                m[j*4+i] += proj[k*4+i] * view[j*4+k];
            }
        }
    }
    return m;
}

// Public surface — the only entry points app.js touches.
// Set by app.js: called with true when the preview wants frames, false when it is dismissed.
let wantsFrames_ = null;

// --- client-side adaptation (see preview-adapt.js for the controller itself) -------------------
// The loop runs only while the preview socket is open (app.js calls adaptStart/adaptStop with the
// socket lifecycle), so a hidden or dismissed pane costs nothing and sends nothing.
let adaptState_ = initialPullState();
// The lights per frame the link last carried cleanly, kept per device (localStorage is per origin): a new page or layout jumps to it from the coarse start.
const BUDGET_KEY = "MoonLight.preview.lights";
let lightBudget_ = (() => { try { return Number(localStorage.getItem(BUDGET_KEY)) || 0; } catch (_) { return 0; } })();
let budgetPending_ = true;      // the next new layout's first chunk applies the budget
let lastFrameCount_ = 0;        // lights in the last delivered frame
let lastFrameStride_ = 1;       // its stride
let lastEpoch_ = null;          // geometry epoch of the listed layout; a change means a new canvas
// The layout's position list, kept for its epoch: {epoch, identity, total, known, box, maxDim, pos, coords, leaders}.
let layout_ = null;
let lastTableReq_ = 0;          // requestChunk throttle stamp
let lastTableKey_ = -1;         // and the (epoch, list, offset) it was for
let lastChunkAt_ = 0;           // when the last chunk arrived: a list stalled past a window asks again
let windowDrops_ = 0;           // drops reported by the device over the current window
let lastFrameAt_ = 0;           // self-repair: silence past ~2 s re-announces the standing request
let adaptFrames_ = 0;
let adaptTimer_ = null;
let adaptTargetFps_ = 24;   // fed from the device state by app.js (the user's targetFps control)
let sendRequest_ = null;    // installed by app.js: (bytes) => send them up the /wsp socket

// The standing frame request, the pull model's one recurring message:
// [0x51][stride][fps]. Sent on connect, on every controller decision, and as self-repair.
// A stride past the detail cap is a handful of tiles: every request holds the cap, and the achieved rate falls instead.
function announceRequest() {
    if (adaptState_.stride > detailCap_) adaptState_.stride = detailCap_;
    if (sendRequest_) sendRequest_([0x51, adaptState_.stride, adaptTargetFps_ & 0xff]);
}

function adaptTick() {
    // SELF-REPAIR: a device reboot loses every standing request, and the client cannot tell a
    // silent link from a forgotten one, so silence past one whole window re-announces. One tiny
    // message; a healthy stream renders it a no-op.
    if (adaptFrames_ === 0 && performance.now() - lastFrameAt_ > 2000) announceRequest();
    else if (adaptFrames_ > 0) lastFrameAt_ = performance.now();
    // A chunk lost on the way (a reconnect, a device that dropped the request) would stall the list.
    if (performance.now() - lastChunkAt_ > 2000) pullNext();

    const delivered = adaptFrames_;
    const dropped = windowDrops_;
    adaptFrames_ = 0;
    windowDrops_ = 0;
    // A hidden tab's silence is the browser's throttling, so only a visible tab's silence counts as congestion.
    if (delivered === 0 && dropped === 0 && document.hidden) return;
    const strideBefore = adaptState_.stride;
    adaptState_ = nextPullState(adaptState_, delivered, dropped, detailCap_);
    // Only frames at the stride this window asked for measure the link: the coarse start's, or the old stride's still in flight, would overwrite the budget.
    const carried = nextBudget(lightBudget_, lastFrameCount_, lastFrameStride_);
    if (!budgetPending_ && lastFrameStride_ === strideBefore && dropped === 0 && delivered > 0 && carried !== lightBudget_) {
        lightBudget_ = carried;
        try { localStorage.setItem(BUDGET_KEY, String(lightBudget_)); } catch (_) { /* ignore */ }
    }
    if (adaptState_.request || adaptState_.stride !== strideBefore) announceRequest();
}

export const preview = {
    init: initWebGL,
    /// The card column's left edge to a pointer's x, beside the preview only: what the panel's corner grip drags.
    widenCardsTo(clientX) { if (widenCards_) widenCards_(clientX); },
    /// Keep the layout, once a drag ends.
    saveLayout() { if (saveLayout_) saveLayout_(); },
    /// The adaptation loop follows the preview socket's lifecycle (app.js owns the socket).
    adaptStart() {
        // A new connection may face a rebooted device whose epochs restart, so the list and the aim are fetched again.
        layout_ = null;
        previewAim_ = null;
        sawAim_ = false;
        adaptState_ = resumePullState(adaptState_);
        adaptFrames_ = 0;
        windowDrops_ = 0;
        lastFrameAt_ = performance.now();
        // ANNOUNCE the standing request immediately: under the pull model an unannounced client
        // receives NOTHING, the device serves only what is asked.
        announceRequest();
        if (!adaptTimer_) adaptTimer_ = setInterval(adaptTick, 2000);
    },
    adaptStop() {
        if (adaptTimer_) { clearInterval(adaptTimer_); adaptTimer_ = null; }
    },
    // A NEW target invalidates every conclusion measured against the old one (a source-limited
    // hold, a remembered failed stride), so the controller restarts clean and re-announces.
    setTargetFps(v) {
        if (!(v > 0) || v === adaptTargetFps_) return;
        adaptTargetFps_ = Math.min(25, v);
        adaptState_ = resumePullState(adaptState_);
        adaptFrames_ = 0;   // the frames counted so far belong to the OLD target's window
        windowDrops_ = 0;
        announceRequest();
    },
    onSendRequest(cb) { sendRequest_ = cb; },
    /// Install a callback that sees the canvas after every drawn frame, or null to remove it; what a recorder reads.
    onDrawn(cb) { drawn_ = cb; },
    /// Install the frames-wanted callback and report the current state immediately, so the caller
    /// can open or close the preview socket without waiting for the next visibility change.
    onWantsFrames(cb) { wantsFrames_ = cb; if (cb) cb(!document.querySelector(".preview-hidden")); },
    setupLayout: setupLayout,
    onBinaryMessage: renderPreviewBinary,
    resetCamera: resetCamera,
    // Redraw the last frame with the current theme's background — call on a theme
    // toggle so an idle preview (no live frames) repaints to the new --bg-0
    // instead of keeping the previous theme's clear color until the next frame.
    redraw: redrawCached,
};
