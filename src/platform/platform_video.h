#pragma once
/// The platform's video: NDI, HDMI, the encoder behind HLS and RTSP, and USB video capture.
///
/// One concern of the platform interface ([platform.h](platform.h) gathers them all), so a file includes the concerns it uses and an edit to one rebuilds its users alone.

#include "platform/platform_base.h"   // target flags, MM_NONBLOCKING and the compiler macros

#include <algorithm>
#include <cstring>

namespace mm::edid { struct Monitor; }   // what the HDMI seam reports about the monitor; edid.h defines it for the code that reads it

namespace mm::platform {


// --- NDI output, gated by `hasNdi`: the user's proprietary runtime, resolved on demand ---------

/// Is the NDI runtime present and loaded? Loads on first call.
bool ndiAvailable();

/// Create a named NDI source, replacing any sender already open.
bool ndiSenderOpen(const char* name);

/// Destroy the sender; safe with none open, so a driver's release need not track state.
void ndiSenderClose();

/// Send one frame of tightly-packed RGB, w*h*3 bytes, declaring `fps` to the receiver.
bool ndiSendFrame(const uint8_t* rgb, uint16_t w, uint16_t h, uint8_t fps);
#ifndef ESP_PLATFORM   // host-test seams, which no ESP32 code calls

// A host seam recording what the driver sent, pinning geometry, packing and pacing with no runtime installed.

/// Force the runtime's apparent presence, overriding what is installed.
enum class NdiTestMode : uint8_t { Off, ForceAvailable, ForceMissing };
/// Apply a test mode.
void setTestNdiMode(NdiTestMode mode);
/// Force availability on or off, in the older two-state form.
inline void setTestNdiAvailable(bool available) {
    setTestNdiMode(available ? NdiTestMode::ForceAvailable : NdiTestMode::Off);
}
/// How many frames were recorded.
size_t ndiTestFrameCount();
/// The recorded frame's width.
uint16_t ndiTestFrameWidth(size_t i);
/// The recorded frame's height.
uint16_t ndiTestFrameHeight(size_t i);
/// The rate declared with the recorded frame.
uint8_t  ndiTestFrameFps(size_t i);
/// The recorded frame's tight-RGB bytes, as the driver handed them over.
const uint8_t* ndiTestFrameData(size_t i);
/// The name the sender was opened with, pinning the blank-means-device-name rule.
const char* ndiTestSenderName();
/// Drop every recorded frame.
void ndiTestClearFrames();
#endif

// --- HDMI out, gated by `hasHdmi`: a display mode, a frame, and hot-plug ------------------------

/// One display mode the HDMI output runs; all zero is the display's own mode, which a computer offers so the display stays as it is.
struct HdmiMode {
    uint16_t width;    ///< active pixels across
    uint16_t height;   ///< active lines
    uint8_t  hz;       ///< refresh rate
};

/// The modes this platform offers, in the order the driver's `mode` control lists them; 0 where it has none.
size_t hdmiModes(const HdmiMode** out) MM_NONBLOCKING;

/// Start the output in mode `index`, replacing a running one; false where the platform or board has none. `ownScreen` lets a computer with one display show on it; `screen` names the display, empty to let the output choose.
bool hdmiOpen(uint8_t index, bool ownScreen, const char* screen);

/// The longest display name `hdmiScreens` gives, its terminator included.
constexpr size_t hdmiScreenNameLen = 24;

/// The driver's `screen` options, written into the caller's `names`: auto, the connected displays as the computer calls them (Windows DISPLAY2, Linux HDMI-A-1), and `keep` while it is away; the count, 1 on a board, whose one port has no choice.
size_t hdmiScreens(const char* keep, char (&names)[hdmiScreenSlots][hdmiScreenNameLen]);

/// Moves when a display is plugged in or out while the output runs, so the driver lists them again.
uint32_t hdmiScreensRevision() MM_NONBLOCKING;

/// Stop the output and free its framebuffer; safe when closed.
void hdmiClose();

/// Hand one tight-RGB frame to the output, which scales it to the screen, keeping its aspect when `fit`. Returns at once: a frame arriving before the previous one is shown replaces it.
bool hdmiWrite(const uint8_t* rgb, uint16_t w, uint16_t h, bool fit) MM_NONBLOCKING;

/// What the link reports back: Down while the output is not set up and is retried (an ESP32's bridge absent or failing, a Linux screen held by a host), then the monitor on its hot-plug detect.
enum class HdmiLink : uint8_t { Down, NoMonitor, Monitor };

/// The link's state now; NoMonitor until the first poll after opening.
HdmiLink hdmiLink() MM_NONBLOCKING;

/// The mode the display runs now: the one opened, or the display's own where it has no such size; false while no display is up.
bool hdmiActiveMode(HdmiMode& out) MM_NONBLOCKING;

/// The connected monitor's EDID, reduced to this platform's modes in `hdmiModes` order; false until one is read after the monitor connected, or where the monitor gives none.
bool hdmiMonitor(edid::Monitor& out) MM_NONBLOCKING;

/// Whether Esc was pressed on a screen the output covers, once per press: the driver switches itself off and the screen is the desktop's again.
bool hdmiTakeDismiss() MM_NONBLOCKING;

/// The bridge's own view of the stream it sends.
struct HdmiBridgeState {
    uint16_t dds;       ///< its clock synthesizer's read-back, the word's two middle bytes that settle
    uint16_t ddsWant;   ///< the same bytes of the word the mode's pixel clock programs
    uint16_t hsync;     ///< the horizontal sync it measures on its input
    uint16_t vsync;     ///< the vertical sync it measures on its input
};

/// The bridge's state as last read; false while the link is down or before the first read.
bool hdmiBridge(HdmiBridgeState& out) MM_NONBLOCKING;
#ifndef ESP_PLATFORM   // host-test seams, which no ESP32 code calls

/// Report a link state: the host's stand-in records what the driver handed over, as the NDI seam does, so the driver is tested with no bridge.
void setTestHdmiLink(HdmiLink link);
/// Report a monitor's EDID as read.
void setTestHdmiMonitor(const edid::Monitor& monitor);
/// Report the bridge's state as read.
void setTestHdmiBridge(const HdmiBridgeState& state);
/// Report the mode the display runs, as one lacking the opened size keeps its own.
void setTestHdmiActiveMode(const HdmiMode& mode);
/// The mode the output was opened in, -1 while closed.
int hdmiTestOpenMode();
/// Whether the output was opened with the host's own screen allowed.
bool hdmiTestOwnScreen();
/// The display the output was opened on, "" for any.
const char* hdmiTestScreen();
/// Connect `n` displays by name, the first the host's own.
void setTestHdmiScreens(const char* const* names, size_t n);
/// Report Esc pressed on the host's own screen.
void setTestHdmiDismiss();
/// How many frames were handed over since the last clear.
size_t hdmiTestFrameCount();
/// The last frame's width.
uint16_t hdmiTestFrameWidth();
/// The last frame's height.
uint16_t hdmiTestFrameHeight();
/// Whether the last frame asked to keep its aspect.
bool hdmiTestFrameFit();
/// The last frame's tight-RGB bytes, in the driver's own buffer: valid until the driver writes again, resizes or releases.
const uint8_t* hdmiTestFrameData();
/// Drop the recorded frames and close the output.
void hdmiTestClear();
#endif

// --- A MIPI-DSI panel, gated by `hasDsi`: one PHY, a panel from the table, RGB565 or RGB888 ---

/// Which command table a panel row brings up. The bytes stay with that controller.
enum class DsiInit : uint8_t { Jd9365V1 };

/// One panel the DSI output can bring up: its scan, its lanes, its clocks and which command table it sends.
struct DsiPanel {
    const char* name;       ///< the label the driver's panel control lists
    uint16_t width;         ///< the glass scan across, before a turn
    uint16_t height;        ///< the glass scan down, before a turn
    uint8_t lanes;          ///< MIPI data lanes
    uint16_t laneMegabits;  ///< each lane, in Mbit/s
    uint8_t clock565Mhz;    ///< the DPI clock for RGB565
    uint8_t clock888Mhz;    ///< the DPI clock for RGB888
    uint8_t hsyncPulse;     ///< horizontal sync pulse, in pixels
    uint8_t hsyncBack;      ///< horizontal back porch, in pixels
    uint8_t hsyncFront;     ///< horizontal front porch, in pixels
    uint8_t vsyncPulse;     ///< vertical sync pulse, in lines
    uint8_t vsyncBack;      ///< vertical back porch, in lines
    uint8_t vsyncFront;     ///< vertical front porch, in lines
    DsiInit init;           ///< the command table the bring-up sends
};

/// The panels this platform can open. JD9365 v1 is the Guition JC8012 table for batches below 2624.
inline constexpr DsiPanel kDsiPanels[] = {
    {.name = "JD9365 v1", .width = 800, .height = 1280, .lanes = 2, .laneMegabits = 1000,
     .clock565Mhz = 60, .clock888Mhz = 40, .hsyncPulse = 20, .hsyncBack = 20, .hsyncFront = 40,
     .vsyncPulse = 4, .vsyncBack = 8, .vsyncFront = 20, .init = DsiInit::Jd9365V1},
};
/// How many panels `kDsiPanels` lists.
inline constexpr uint8_t kDsiPanelCount = sizeof(kDsiPanels) / sizeof(kDsiPanels[0]);
static_assert(kDsiPanelCount >= 1 && kDsiPanels[0].width == 800 && kDsiPanels[0].height == 1280, "JD9365 v1 scans 800 by 1280");
static_assert(kDsiPanels[0].init == DsiInit::Jd9365V1, "the first panel sends the JD9365 v1 table");

/// The name the panel claims on the one DSI PHY.
inline constexpr const char* kDsiOwner = "DSI";
/// The name the HDMI output claims on the one DSI PHY.
inline constexpr const char* kHdmiOwner = "HDMI";

/// The framebuffer the glass scans. RGB565 is half the bytes of RGB888.
enum class DsiFormat : uint8_t { Rgb565, Rgb888 };

/// The name stored for the DSI PHY owner. The claim and the release are the only writers.
inline const char*& dsiBusSlot() {
    static const char* holder = nullptr;
    return holder;
}

/// The output that holds the one DSI PHY, or null while it is free.
inline const char* dsiBusHolder() { return dsiBusSlot(); }

/// Take the PHY for `name`. The same name may take it again. A different name is refused, and the bus is left as it was.
inline bool dsiBusClaim(const char* name) {
    if (!name || !name[0]) return false;
    const char* const holder = dsiBusSlot();
    if (holder && std::strcmp(holder, name) != 0) return false;
    dsiBusSlot() = name;
    return true;
}

/// Drop the PHY when `name` holds it. Another owner's hold stays.
inline void dsiBusRelease(const char* name) {
    const char* const holder = dsiBusSlot();
    if (holder && name && std::strcmp(holder, name) == 0) dsiBusSlot() = nullptr;
}

/// The largest sixteenth at or below `s`, inside the PPA's range of 1/16 to 16.
inline float dsiPpaScale(float s) {
    int sixteenths = static_cast<int>(s * 16.0f);   // positive, so truncation is floor
    if (sixteenths < 1) sixteenths = 1;
    if (sixteenths > 16 * 16) sixteenths = 16 * 16;
    return static_cast<float>(sixteenths) / 16.0f;
}

/// Where the frame sits on the portrait scan. A 90 or 270 turn swaps the axes, so the frame's width maps onto the glass height.
struct DsiPlacement {
    float scaleX;       ///< scale of the frame's width, before the turn
    float scaleY;       ///< scale of the frame's height, before the turn
    uint16_t blockW;    ///< the block across the portrait scan
    uint16_t blockH;    ///< the block down the portrait scan
    uint16_t offsetX;   ///< the block's left edge on the scan
    uint16_t offsetY;   ///< the block's top edge on the scan
};

/// Place `w` by `h` on `panel`. `fit` uses one scale, so the grid keeps its shape. The block stays inside the scan.
inline DsiPlacement dsiPlace(const DsiPanel& panel, uint16_t w, uint16_t h, bool fit) {
    DsiPlacement place{1.0f, 1.0f, 0, 0, 0, 0};
    if (w == 0 || h == 0 || panel.width == 0 || panel.height == 0) return place;
    float sx = dsiPpaScale(static_cast<float>(panel.height) / static_cast<float>(w));
    float sy = dsiPpaScale(static_cast<float>(panel.width) / static_cast<float>(h));
    if (fit) sx = sy = sx < sy ? sx : sy;
    place.scaleX = sx;
    place.scaleY = sy;
    const uint32_t blockW = std::min<uint32_t>(panel.width, static_cast<uint32_t>(static_cast<float>(h) * sy));
    const uint32_t blockH = std::min<uint32_t>(panel.height, static_cast<uint32_t>(static_cast<float>(w) * sx));
    place.blockW = static_cast<uint16_t>(blockW);
    place.blockH = static_cast<uint16_t>(blockH);
    place.offsetX = static_cast<uint16_t>((panel.width - blockW) / 2);
    place.offsetY = static_cast<uint16_t>((panel.height - blockH) / 2);
    return place;
}

/// Start panel `panel` in `format`, using `resetPin` and `backlightPin`. False when the index is past the table, a pin is unset, or another output holds the PHY.
bool dsiOpen(uint8_t panel, DsiFormat format, int resetPin, int backlightPin);

/// Stop the panel and free its buffers. Safe when closed. Releases the PHY only when this output holds it.
void dsiClose();

/// Hand one tight-RGB frame to the panel. `clockwiseQuarter` is the clockwise turn from the portrait scan, in quarter turns (1 is 90, 3 is 270). `fit` keeps the grid's shape. A frame still waiting is replaced.
bool dsiWrite(const uint8_t* rgb, uint16_t w, uint16_t h, uint8_t clockwiseQuarter, bool fit) MM_NONBLOCKING;

/// True once the glass is scanning. False while the bring-up is still running or has failed.
bool dsiUp() MM_NONBLOCKING;
#ifndef ESP_PLATFORM

/// The format the panel was opened in, or -1 while closed.
int dsiTestFormat();
/// How many frames were handed over since the last clear.
size_t dsiTestFrameCount();
/// The last frame's width.
uint16_t dsiTestFrameWidth();
/// The last frame's height.
uint16_t dsiTestFrameHeight();
/// The last frame's clockwise quarter turns.
uint8_t dsiTestTurn();
/// Whether the last frame asked to keep its aspect.
bool dsiTestFrameFit();
/// The last frame's tight-RGB bytes, in the driver's own buffer: valid until the driver writes again, resizes or releases.
const uint8_t* dsiTestFrameData();
/// Hold the panel open across close, so a reopen reports that the previous close has not finished.
void dsiTestHoldClose(bool hold);
/// Drop the recorded frames and close the panel.
void dsiTestClear();
/// The next `n` handovers report the panel busy and skip the record.
void dsiTestRefuse(int n);
#endif

// --- HLS output, gated by `hasHls`: the seam carries numbers rather than an encoder argv -------

/// What to encode; geometry and rate are the frame contract.
struct EncoderConfig {
    uint16_t    width;         ///< frame width
    uint16_t    height;        ///< frame height
    uint8_t     fps;           ///< also the GOP, since a cut needs a keyframe and a long GOP lengthens every segment
    uint16_t    bitrateKbit;   ///< target bitrate
    const char* encoderName;   ///< a host ffmpeg encoder; ignored where the platform has only one
    const char* outDir;        ///< absolute directory for the playlist and segments
};

/// The frames every platform's encoder takes, the ESP32's H.264 block being the strictest (esp_h264_types.h): 80x80 to 1920x2032.
constexpr uint16_t kEncoderMinSide = 80, kEncoderMaxWidth = 1920, kEncoderMaxHeight = 2032;

/// Start encoding to `cfg`, replacing any encoder already running.
bool encoderStart(const EncoderConfig& cfg);

/// Hand one whole frame to the encoder, which returns to the caller at once.
int encoderWrite(const uint8_t* data, size_t len);

/// Is the spawned encoder still alive? Reaps the child when it exited.
bool encoderRunning();

/// Stop the encoder, letting it finalize the playlist first; safe with none running.
void encoderStop();

/// The one claim slot, since there is one encoder. Shared by every caller through the accessors below.
inline const void*& encoderOwnerSlot() {
    static const void* owner = nullptr;
    return owner;
}

/// Which module holds the encoder, null where none does. For a status line only.
inline const void* encoderOwner() { return encoderOwnerSlot(); }

/// Claim the one encoder for `owner`, false where another module already holds it.
inline bool encoderClaim(const void* owner) {
    if (!owner) return false;
    const void* held = encoderOwnerSlot();
    if (held && held != owner) return false;   // another module is streaming: refused, not stolen
    encoderOwnerSlot() = owner;
    return true;
}

/// Release the claim where `owner` holds it, and stop the encoder; a non-holder is ignored.
inline void encoderRelease(const void* owner) {
    if (!owner || encoderOwnerSlot() != owner) return;   // only the owner releases its claim
    encoderOwnerSlot() = nullptr;
    encoderStop();
}

/// Serve an HLS file the platform holds in RAM; false where this platform writes segments to disk.
bool hlsSegment(const char* name, const uint8_t** data, size_t* len);
/// Release what hlsSegment handed out, required after every call that answered true.
void hlsSegmentRelease();

// --- The encoder has one owner at a time ------------------------------------------------------
// One instance per target, so a second encoderStart would silently reconfigure the first driver's stream, and the claim below makes that visible. Unsynchronised: both callers claim from prepare(), on the render thread.

// --- RTSP output, gated by `hasRtsp`: the encoded frame itself, before any muxing ---------------

/// One encoded frame as the encoder produced it, valid until the encoder writes the next.
struct EncodedFrame {
    const uint8_t* nal;       ///< the frame's NAL units, Annex B, start codes included
    size_t         len;       ///< bytes at `nal`
    uint32_t       pts90;     ///< presentation time in the RTP clock's 90 kHz units
    bool           keyframe;  ///< an IDR, which a joining client decodes from
};

/// The frame the encoder produced since the last take, valid until the next `encoderWrite`.
bool rtspTakeFrame(EncodedFrame* out);

/// Release what `rtspTakeFrame` handed out, required after every call that answered true: the frame stays valid until then, and the encoder reuses the buffer after.
void rtspReleaseFrame();

/// The encoder's parameter sets where it emits them separately, false where each keyframe carries its own.
bool rtspParameterSets(EncodedFrame* sps, EncodedFrame* pps);
#ifndef ESP_PLATFORM   // host-test seams, which no ESP32 code calls

/// Record instead of encoding, or force the not-installed path, since CI has no ffmpeg.
enum class EncoderTestMode : uint8_t { Off, Record, ForceMissing };
/// Apply a test mode.
void setTestEncoderMode(EncoderTestMode mode);
/// Force encoderWrite's next result in Record mode, 0 being would-block and -1 dead.
void setTestEncoderWriteResult(int result);
/// How many frames were recorded.
size_t encoderTestFrameCount();
/// One recorded frame's size.
size_t encoderTestFrameSize(size_t i);
/// One recorded frame's bytes.
const uint8_t* encoderTestFrameData(size_t i);
/// The argv encoderStart was called with, joined by spaces, for pinning the arg builder.
const char* encoderTestArgs();
/// Drop every recorded frame.
void encoderTestClearFrames();
#endif

// --- USB video capture, gated by `hasUsbVideo`: an HDMI grabber presenting itself as a webcam ----

/// Opaque per-device state, owned by the platform between init and deinit.
struct VideoCaptureHandle { void* impl = nullptr; };

/// One mode a grabber advertises, so a source offers what the device has rather than guesses.
struct VideoCaptureFormat {
    uint16_t width = 0;    ///< frame width in pixels
    uint16_t height = 0;   ///< frame height in pixels
    uint8_t  fps = 0;      ///< frames a second offered at that size
};

/// Moves whenever that list is rewritten, a device enumerating or leaving, and each value it takes is new; 0 while no device is listed.
uint32_t videoCaptureFormatGeneration() MM_NONBLOCKING;

/// Claim the first grabber and stream MJPEG near this mode; false when none is attached or none fits.
bool videoCaptureInit(VideoCaptureHandle& h, uint16_t width, uint16_t height, uint8_t fps);

/// Wait up to `timeoutMs` for the next frame; true once one is ready to decode.
bool videoCaptureAwaitFrame(VideoCaptureHandle& h, uint32_t timeoutMs);

/// Decode the frame videoCaptureAwaitFrame announced into `dst`, no larger than `maxWidth` x `maxHeight` x 3 bytes, counting a source byte at or below `floor` as black.
bool videoCaptureDecodeInto(VideoCaptureHandle& h, uint8_t* dst, uint16_t maxWidth, uint16_t maxHeight,
                            uint16_t& outWidth, uint16_t& outHeight, uint8_t floor);

/// Which step the last open failed at, or null where none has failed since; a static string the caller may show.
const char* videoCaptureFault() MM_NONBLOCKING;

/// Release the device and free its buffers.
void videoCaptureDeinit(VideoCaptureHandle& h);

/// Start uninstalling what the capture installed to see devices, once no capture is open. It returns before the teardown finishes, so an init is refused while videoCaptureSettling() holds.
void videoCaptureShutdown();

/// Whether a teardown is still unwinding, so an open would be refused rather than failing for a reason worth naming.
bool videoCaptureSettling() MM_NONBLOCKING;

/// Why frames did not reach the lights, cumulative since the device was opened.
struct VideoCaptureStats {
    uint32_t decoded = 0;   ///< frames decoded into a picture
    uint32_t dropped = 0;   ///< frames that arrived while the one before was still being decoded
    uint32_t failed = 0;    ///< frames the decoder refused, a mis-read payload stride among them
    VideoCaptureFormat stream;   ///< the mode the device streams, 0 wide until it streams
};
/// The counters above, read atomically enough for a once-a-second status line.
VideoCaptureStats videoCaptureStats() MM_NONBLOCKING;

/// Attach a stand-in grabber advertising these modes, so a capture source is host-testable; 0 detaches.
void setTestVideoCaptureFormats(const VideoCaptureFormat* formats, size_t count);
/// Make the stand-in decode every pixel this color, so a test tells its picture from the test card.
void setTestVideoCaptureColor(uint8_t r, uint8_t g, uint8_t b);
/// Make the stand-in refuse to decode, as a bad bitstream does; false lets it decode again.
void setTestVideoCaptureDecodeFails(bool fail);

// --- Local video file decoder: host spawns ffmpeg for MP4/WebM/MKV/MOV/AVI/MJPEG --------------

/// Opaque handle to a streaming RGB24 video file decoder owned by the platform.
struct VideoFileHandle { void* impl = nullptr; };

/// Status returned by videoFileReadFrame: a decoded frame, clean EOF, or decode/process error.
enum class VideoFrameStatus : uint8_t { Ok, EndOfFile, Error };

/// True when the platform can decode arbitrary video containers (e.g. host with ffmpeg on PATH).
bool videoFileDecoderAvailable();

/// Open `apiPath` scaled to `width` x `height` RGB888, writing the frame rate into `outFps` (1..60); when `loop` is true the decoder loops continuously in one process.
bool videoFileOpen(VideoFileHandle& h, const char* apiPath, uint16_t width, uint16_t height, uint8_t& outFps, bool loop = false);

/// Read the next `dstBytes` (`width * height * 3`) RGB888 frame into `dst`.
VideoFrameStatus videoFileReadFrame(VideoFileHandle& h, uint8_t* dst, size_t dstBytes);

/// Close the decoder and reap any child process; safe on an unopened handle.
void videoFileClose(VideoFileHandle& h);

/// Diagnostic string describing why the last videoFileOpen failed, or null.
const char* videoFileLastError();

// --- Single-frame JPEG decode: ROM TJpgDec on ESP32-S3/ESP32, HW JPEG on P4, the test fill on host ---

/// True when `jpegDecodeRgb` can decode baseline JPEG frames on this target.
bool jpegDecoderAvailable();

/// What the user does when this target has no video decoder at all, for the video source's status: a computer names ffmpeg, a board names the GIF.
const char* videoDecoderMissingHint();

/// The hint of every board with no JPEG decoder.
inline constexpr const char* kNoJpegDecoderHint = "no JPEG decoder on this target; use .gif";

/// Decode a baseline JPEG frame into `dst` (`maxW` x `maxH` x 3 bytes), scaled to fill that size whatever the source's aspect; `outW`/`outH` report the size written.
bool jpegDecodeRgb(const uint8_t* jpeg, size_t jpegLen,
                   uint8_t* dst, uint16_t maxW, uint16_t maxH,
                   uint16_t& outW, uint16_t& outH);

#ifndef ESP_PLATFORM   // host-test seams, which no ESP32 code calls
/// Force the host ffmpeg video decoder missing so tests can exercise the embedded fallback path.
enum class VideoFileTestMode : uint8_t { Off, ForceMissing };
/// Apply a host video decoder test mode.
void setTestVideoFileMode(VideoFileTestMode mode);
/// Make host jpegDecodeRgb fill every pixel with (r, g, b) so embedded MJPEG/AVI tests run standalone.
void setTestJpegDecodeFill(bool enable, uint8_t r, uint8_t g, uint8_t b);
#endif

}  // namespace mm::platform
