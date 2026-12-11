#pragma once

#include "core/util/format.h"   // formatTo: nonblocking formatting into a fixed buffer
#include "light/drivers/DriverBase.h"

#include "light/drivers/ColorLight5A75Packet.h"   // the first wire format (byte layout lives there)
#include "light/drivers/LayoutPicture.h"   // which light each pixel of the card's picture shows
#include "light/layouts/Layouts.h"   // the recorded panels, whose rows give the scan
#include "platform/platform_clock.h"   // millis
#include "platform/platform_net.h"   // rawInterfaces, ethClaimRawL2, ethBindRawInterface

#include <atomic>

namespace mm {

/// Streams the buffer to ColorLight 5A-75 receiving cards as raw Ethernet, taking the place of the sending card that normally feeds them.
/// @card PanelCardDriver.png
///
/// The board renders and sends, so it replaces a host PC driving the same wall. There are no geometry controls: the wall is the [Layout](https://moonmodules.org/MoonLight/moonmodules/light/layouts.html)'s picture, each light where the layout puts it, cut into card rows.
///
/// @attribution FPP, Harald Kubota, mplayer-colorlight
///
/// @guide
///
/// ## Why 1 Gbit
///
/// The cards need 1000 Mbps for wire time, not bandwidth: they latch on the sync frame, so a whole frame must arrive inside the inter-frame window. At 100 Mbit expect tearing or wrong rows; the driver warns but still sends ([Panel cards](https://moonmodules.org/MoonLight/reference/hardware/panel-cards.html#the-one-hardware-fact-that-decides-everything)).
///
/// @technical
///
/// **Wire.** No IP, port or DHCP is involved, so it works on a link that never got a lease. A row wider than 497 pixels goes out as several packets. The byte layout is ColorLight5A75Packet.h.
///
/// **References.** FPP's ColorLight-5a-75.cpp and Harald Kubota's 5A-75B write-up agree on this layout, but print the MAC pair the other way round. The cards filter on destination `11:22:33:44:55:66` and source `22:22:33:44:55:66`.
class PanelCardDriver : public DriverBase {
public:
    /// Default to the RGB profile, as the network sinks do, rather than the strips' GRB, and to no current budget: the panels take their own supply.
    PanelCardDriver() {
        setDefaultFixtureName("RGB");
        maxCurrent_ = 0;
    }

    /// The card's own gain, held at full so it does not compound our own brightness.
    static constexpr uint8_t kCardGain = 0xFF;

    /// The wire formats, in option order, which kFormatOptions fixes so a saved setting keeps its meaning.
    enum Format : uint8_t { kFormatColorLight5A75, kFormatCount };
    /// Wire formats; the control exists because the category is panel cards, not one vendor.
    static constexpr const char* kFormatOptions[] = {"ColorLight 5A-75"};
    static_assert(sizeof(kFormatOptions) / sizeof(kFormatOptions[0]) == kFormatCount, "one option per format");

    /// The card's wire format.
    uint8_t format = kFormatColorLight5A75;

    /// Card firmware generations: a control rather than a probe, since this driver is send-only and has no receive seam.
    static constexpr const char* kFirmwareOptions[] = {"v12 and older", "v13 and newer"};
    /// The card firmware generations `firmware` picks from, in kFirmwareOptions order.
    enum Firmware : uint8_t { kFirmwareV12, kFirmwareV13, kFirmwareCount };

    /// The card firmware; a wrong one and the wall barely updates.
    /// @guide v13 and newer acts on the second copy of brightness and sync, which go out twice; v12 and older on the first ([Panel cards](https://moonmodules.org/MoonLight/reference/hardware/panel-cards.html#7-card-firmware-and-the-flicker)).
    uint8_t firmware = kFirmwareV12;
    /// The network adapter the frames go out on.
    /// @guide `none (capture only)` records frames without sending. Sending needs root or `CAP_NET_RAW` on Linux, BPF on macOS, Npcap on Windows ([steps](https://moonmodules.org/MoonLight/reference/hardware/panel-cards.html#6-from-a-host)).
    uint8_t interfaceSel_ = 0;
    /// The label behind the selected row, so a reordered list restores the same NIC.
    char chosenIf_[64] = {};
    /// The row the last rebuild settled on, which tells a user's pick from a re-enumeration.
    uint8_t lastResolvedSel_ = 0;
    /// Frame-rate limit, so a fast render tick does not saturate the link.
    /// @guide Most receiving cards take about 60 frames a second; above it they drop frames unevenly and the panel judders, so the status warns past 60 ([Panel cards](https://moonmodules.org/MoonLight/reference/hardware/panel-cards.html)).
    uint8_t fps = 40;


    /// Bind the format and the host interface, after the window.
    void defineDriverControls() override {
        controls_.addSelect("format", format, kFormatOptions, kFormatCount);
        controls_.addSelect("firmware", firmware, kFirmwareOptions, kFirmwareCount);
        // Re-enumerated on every rebuild, so a hot-plugged NIC appears.
        if constexpr (platform::hasNamedNetInterfaces) {
            const char* const* ifOptions = nullptr;
            const size_t n = platform::rawInterfaces(&ifOptions);
            // The index moving means the USER picked; the index standing still means the list did.
            const bool userPicked = (interfaceSel_ != lastResolvedSel_);
            if (!userPicked && chosenIf_[0] && ifOptions) {
                // Compare the stable head: a label carries a live link speed that can change.
                const char* mySep = std::strstr(chosenIf_, ", ");
                const size_t mine = mySep ? static_cast<size_t>(mySep - chosenIf_)
                                          : std::strlen(chosenIf_);
                // No match means no NIC, explicitly: the old index now points at a stranger.
                interfaceSel_ = 0;
                for (size_t i = 0; i < n && i < 255; i++) {
                    if (!ifOptions[i]) continue;
                    const char* sep = std::strstr(ifOptions[i], ", ");
                    const size_t head = sep ? static_cast<size_t>(sep - ifOptions[i])
                                            : std::strlen(ifOptions[i]);
                    if (head == mine && std::strncmp(ifOptions[i], chosenIf_, head) == 0) {
                        interfaceSel_ = static_cast<uint8_t>(i);
                        break;
                    }
                }
            }
            // Written here too, so a rebuild that never reaches prepare still leaves the pair agreeing.
            lastResolvedSel_ = interfaceSel_;
            if (ifOptions && interfaceSel_ < n && ifOptions[interfaceSel_])
                std::snprintf(chosenIf_, sizeof(chosenIf_), "%s", ifOptions[interfaceSel_]);
            controls_.addSelect("interface", interfaceSel_, ifOptions,
                                static_cast<uint8_t>(n < 255 ? n : 255));
            controls_.setPersistLabel(controls_.count() - 1);
        }
        controls_.addControl("fps", fps, 1, 120);
    }

    /// Which controls re-run the prepare sweep: the geometry, the window and the interface.
    bool affectsPrepare(const char* name) const override {
        return std::strcmp(name, "interface") == 0
               || isLightsControl(name) || isCorrectionControl(name);
    }

    /// Drop back to capture mode so a disabled driver holds no raw socket, then chain to the base.
    void release() override {
        if (claimed_) { platform::ethClaimRawL2(false); claimed_ = false; }
        platform::ethBindRawInterface(nullptr);
        corrected_.free();   // the staging frame goes with the driver, and prepare() takes it again
        publishHeapBytes();
        DriverBase::release();
    }

    /// Take the shared source buffer and size the corrected_ buffer for it.
    void setSourceBuffer(Buffer* buf) override {
        sourceBuffer_ = buf;
        resizeCorrected();
    }

    /// The receiving card lights one row in its panels' scan at a time, rows/2 as a HUB75 driver's auto scan: a 32-row panel draws a sixteenth. The scan comes from a Panel or Panels layout's panels; a plain grid counts as one panel.
    float load() const override {
        const Layouts* layouts = layer() ? layer()->layouts() : nullptr;
        const uint16_t rows = layouts && layouts->panelCount() ? layouts->panel(0).rows : 0;
        return rows >= 2 ? 2.0f / rows : 1.0f;
    }
    /// The panels' driver chips draw per chip rather than per light, as on a HUB75 driver.
    uint16_t idleCurrent() const override { return 0; }

    /// Bind the raw interface, size the corrected buffer, and publish the link status.
    void prepare() override {
        resizeCorrected();

        // Claimed before any frame goes out, so it cannot race the DHCP cascade's own timeout.
        if (!claimed_) { platform::ethClaimRawL2(true); claimed_ = true; }

        // Re-synced every prepare INCLUDING the blank case, so clearing returns to capture-only.
        const char* ifName = nullptr;
        if constexpr (platform::hasNamedNetInterfaces) {
            // Remember the adapter behind this row, so a reordered list can find it again.
            const char* const* ifOptions = nullptr;
            const size_t n = platform::rawInterfaces(&ifOptions);
            // A PAIR: writing one without the other makes a later rebuild misread what happened.
            lastResolvedSel_ = interfaceSel_;
            if (ifOptions && interfaceSel_ < n && ifOptions[interfaceSel_])
                std::snprintf(chosenIf_, sizeof(chosenIf_), "%s", ifOptions[interfaceSel_]);
            ifName = platform::rawInterfaceName(interfaceSel_);
        }
        if (!platform::ethBindRawInterface(ifName)) {
            // Name the string we failed to match: blaming root for a typo sends the reader to sudo.
            if (ifName) {
                std::snprintf(statusBuf_, sizeof(statusBuf_),
                              "cannot open '%s' - no adapter matches, or needs root", ifName);
                setStatus(statusBuf_, Severity::Warning);
            } else {
                setStatus("cannot open interface (needs root?)", Severity::Warning);
            }
            return;
        }

        writeStatus();
    }

    /// Wall frames it sent last second, which its `fps` control holds below the render rate.
    std::optional<uint32_t> framesPerSecond() const override { return wallFramesLastSecond_; }
    /// Wall frames with a packet the wire refused, a sender outrunning the link: each counts once, however many of its packets were refused.
    std::optional<uint32_t> framesDropped() const override { return wallFramesDropped_.load(std::memory_order_relaxed); }

    /// Take the second's wall frames as the pace, and refresh the link status, so a cable plugged in later is picked up.
    void tick1s() MM_NONBLOCKING override {
        const uint32_t frames = wallFramesSent_.load(std::memory_order_relaxed);
        wallFramesLastSecond_ = frames - wallFramesAtSecond_;
        wallFramesAtSecond_ = frames;
        writeStatus();
        MoonModule::tick1s();
    }

    /// A fixture change re-sizes only what the wiring's width sets, after the output task's frame; the picture and the current limit follow the layout and the lights, set in prepare.
    void onCorrectionChanged() override {
        if (!sourceBuffer_ || !effectivelyEnabled() || !layer()) return;
        if (!outChannelsChanged() && !lightScratchShort()) return;
        if (parent()) parent()->quiesce();   // a resize frees the scratch the output task may be correcting through
        sizeLightScratch();
    }

    /// The cards it drives, a service rather than an edge: ColorLight frames go out as raw Ethernet, with no IP peer to draw a line to.
    void reportNetworkUse(NetworkUse& use) const override {
        if (claimed_) use.service("ColorLight", 0);
    }

    /// Correct the window, emit it row by row, and latch it with one sync frame.
    void tick() MM_NONBLOCKING override {
        if (!sourceBuffer_ || !sourceBuffer_->data()) return;
        if (fps == 0) return;

        const uint32_t interval = 1000 / fps;
        const uint32_t now = platform::millis();
        if (now - lastSendTime_ < interval) return;
        lastSendTime_ = now;

        // The card takes a picture: the wall is the layout's face, each light where the layout puts it.
        const lengthType wallW = picture_.width();
        const lengthType wallH = picture_.height();
        const size_t cells = static_cast<size_t>(wallW) * wallH;
        nrOfLightsType winStart, nLights;
        windowSlice(sourceBuffer_->count(), winStart, nLights);
        const uint8_t srcCh = sourceBuffer_->channelsPerLight();
        // The frame waits for its picture: no layer, no lights, a non-color buffer, or a buffer still being sized.
        if (cells == 0 || nLights == 0 || srcCh < 3 || corrected_.count() < cells || lightScratchShort()) return;

        // Every pixel drawn from the light the layout puts there; a pixel no light reaches, or one past the current budget's lights, is black.
        uint8_t* data = corrected_.data();
        const nrOfLightsType have = static_cast<nrOfLightsType>(winStart + std::min(nLights, litLights()));
        const bool ordered = rgbOrdered();
        picture_.draw(sourceBuffer_->data(), srcCh, have, 1, data,
                      [&](const uint8_t* s, uint8_t* rgb) MM_NONBLOCKING { correctToRgb(s, srcCh, rgb, ordered); });

        // Sending two to a card that acts on the first is not harmless, hence a choice.
        const int frameCopies = (firmware == kFirmwareV13) ? 2 : 1;

        bool refused = false;   // a packet of this wall frame the MAC turned down
        // Brightness first, the order the cards expect; advisory, and older firmware ignores it.
        {
            const size_t len = buildColorLightBrightnessPacket(packet_, kCardGain);
            // Counted like the rows, so the totals describe the same set of frames.
            for (int i = 0; i < frameCopies; i++) {
                if (platform::ethSendRaw(packet_, len)) framesSent_++;
                else { framesDroppedTotal_++; refused = true; }
            }
        }

        // One card row per wall row: the card numbers rows across its outputs, top to bottom.
        bool anyRowSent = false;
        for (lengthType row = 0; row < wallH; row++) {
            for (lengthType off = 0; off < wallW; off += COLORLIGHT_MAX_PIXELS_PER_PACKET) {
                const lengthType n = std::min<lengthType>(static_cast<lengthType>(wallW - off), COLORLIGHT_MAX_PIXELS_PER_PACKET);
                const size_t first = static_cast<size_t>(row) * wallW + off;
                const size_t len = buildColorLightRowPacket(packet_, static_cast<uint16_t>(row), static_cast<uint16_t>(off),
                                                            static_cast<uint16_t>(n), data + first * COLORLIGHT_BYTES_PER_PIXEL);
                // Set on a frame that reached the WIRE: latching after a mid-frame drop blanks the wall.
                if (platform::ethSendRaw(packet_, len)) { framesSent_++; anyRowSent = true; }
                else { framesDroppedTotal_++; refused = true; }
            }
        }

        // The sync latches everything above, so it goes last and only if something was sent.
        if (anyRowSent) {
            const size_t len = buildColorLightSyncPacket(packet_, kCardGain);
            // This is the one that matters: a second sync is a second LATCH, not a repeat.
            for (int i = 0; i < frameCopies; i++) {
                if (platform::ethSendRaw(packet_, len)) framesSent_++;
                else { framesDroppedTotal_++; refused = true; }
            }
        }
        // A wall frame is sent when every packet of it reached the wire, and dropped once when any was refused, since the cards then show it in part or keep the last.
        if (refused) wallFramesDropped_++;
        else wallFramesSent_++;
        // The cards need the burst inside one inter-frame window rather than trickled.
        platform::ethFlushRaw();
    }

    /// The link's status, its transmit watchdog run every time, then the card's own memory faults over it, since they outrank the link.
    void writeStatus() MM_NONBLOCKING {
        writeLinkStatus();
        showPictureMemory();
    }

    /// The card's memory faults, below a link error such as a failed restart, whose action they would hide: a frame or one light that could not be sized pauses every frame, a refused placement shows the lights in wire order.
    void showPictureMemory() MM_NONBLOCKING {
        if (severity() == Severity::Error) return;
        if (frameShort_) setStatus("not enough memory for the card's RGB frame: sending paused", Severity::Error);
        else if (lightScratchShort()) setStatus(kNoLightMemory, Severity::Error);
        else if (!picture_.placed()) setStatus("no memory to place the lights by the layout: the card shows them in wire order", Severity::Warning);
    }

    /// Report what the wire is doing: no link, a link too slow, or the packet rate reaching it.
    void writeLinkStatus() MM_NONBLOCKING {
        // A failed restart outranks everything: it is the one state a cable cannot resolve.
        if (restartFailed_) {
            setStatus("ethernet restart failed - restart the device", Severity::Error);
            framesReported_ = framesSent_;
            return;
        }

        // Checked BEFORE the link: a wedge is defined by sends failing, whatever the link claims.
        static constexpr uint32_t kWedgedStreak = 500;
        const uint32_t failStreak = platform::ethSendFailStreak();
        if (failStreak >= kWedgedStreak) {
            if (!restartTried_) {
                restartTried_ = true;
                // A failed restart leaves the driver stopped, which must not read as a loose cable.
                if (platform::ethRestartTx()) {
                    setStatus("transmit wedged - restarting ethernet", Severity::Warning);
                } else {
                    // Latched, or the next tick reports a loose cable for a board needing a power cycle.
                    restartFailed_ = true;
                    setStatus("ethernet restart failed - restart the device", Severity::Error);
                }
                framesReported_ = framesSent_;
                return;
            }
            mm::formatTo(statusBuf_, sizeof(statusBuf_), "transmit wedged (%u refused, link %u Mbit)",
                          static_cast<unsigned>(failStreak),
                          static_cast<unsigned>(platform::ethLinkSpeedMbps()));
            setStatus(statusBuf_, Severity::Error);
            framesReported_ = framesSent_;
            return;
        }

        if (!platform::ethLinkUp()) {
            // On a host, link-down also means a name matching no adapter, so name the field.
            if constexpr (platform::hasNamedNetInterfaces) {
                const char* boundName = platform::rawInterfaceName(interfaceSel_);
                if (!boundName) {
                    setStatus("no ethernet link - pick an 'interface' adapter", Severity::Warning);
                } else {
                    mm::formatTo(statusBuf_, sizeof(statusBuf_),
                                  "no ethernet link - cable, or no adapter matches '%s'", boundName);
                    setStatus(statusBuf_, Severity::Warning);
                }
            } else {
                setStatus("no ethernet link", Severity::Warning);
            }
            framesReported_ = framesSent_;
            return;
        }
        const uint16_t mbps = platform::ethLinkSpeedMbps();
        // A rising total says the sender is outrunning the wire, which explains a stuttering wall; the status names it while it rises.
        const uint32_t dropped = framesDroppedTotal_;
        const bool losing = dropped != droppedReported_;
        droppedReported_ = dropped;
        // The one number separating "not sending" from "sending and the card ignores it".
        const uint32_t sent = framesSent_ - framesReported_;
        framesReported_ = framesSent_;
        if (mbps && mbps < 1000) {
            mm::formatTo(statusBuf_, sizeof(statusBuf_),
                          "%u Mbit (needs 1 Gbit) - %u packets/s",
                          static_cast<unsigned>(mbps), static_cast<unsigned>(sent));
            setStatus(statusBuf_, Severity::Warning);
            return;
        }
        // Re-armed only on evidence of FLOW, or a rebuilding wedge bounces the interface in a loop.
        if (sent > 0 && failStreak == 0) { restartTried_ = false; restartFailed_ = false; }

        if (losing) {
            // Split by cause: a flapping link and a full TX ring need different fixes.
            uint32_t linkDown = 0, ringFull = 0;
            platform::ethSendFailCounts(linkDown, ringFull);
            mm::formatTo(statusBuf_, sizeof(statusBuf_),
                          "%u Mbit - %u pkt/s, %u lost (%u link, %u ring)",
                          static_cast<unsigned>(mbps), static_cast<unsigned>(sent),
                          static_cast<unsigned>(dropped),
                          static_cast<unsigned>(linkDown), static_cast<unsigned>(ringFull));
        } else if (fps > kCardMaxFps) {
            // A card past its frame rate drops frames unevenly: the wall judders while every frame sent is right.
            mm::formatTo(statusBuf_, sizeof(statusBuf_), "fps %u past the %u most cards take: lower it if the panel judders",
                          static_cast<unsigned>(fps), static_cast<unsigned>(kCardMaxFps));
            setStatus(statusBuf_, Severity::Warning);
            return;
        } else {
            mm::formatTo(statusBuf_, sizeof(statusBuf_), "%u Mbit - %u packets/s",
                          static_cast<unsigned>(mbps), static_cast<unsigned>(sent));
        }
        showStatusLine(statusBuf_);
    }

    /// Test-only accessor for the corrected buffer, pinning the no-allocation contract.
    const Buffer& correctedBuffer() const { return corrected_; }

private:
    /// Place the layout as the card's picture and size its RGB frame, off the hot path, which is the no-allocation contract.
    void resizeCorrected() {
        if (!sourceBuffer_ || !effectivelyEnabled() || !layer()) return;   // a driver that is off holds no frame
        nrOfLightsType winStart, n;
        windowSlice(sourceBuffer_->count(), winStart, n);
        applyCurrentLimit(n);
        placeWindowed(picture_, *layer(), sourceBuffer_);
        sizeLightScratch();
        const size_t cells = static_cast<size_t>(picture_.width()) * picture_.height();
        frameShort_ = false;
        if (cells == 0 || corrected_.count() >= cells) return;
        frameShort_ = !corrected_.allocate(static_cast<nrOfLightsType>(cells), COLORLIGHT_BYTES_PER_PIXEL);
        publishHeapBytes();
    }

    /// The shared frame this driver reads its window from; borrowed, not owned.
    Buffer* sourceBuffer_ = nullptr;
    /// Which light each pixel of the card's picture shows.
    LayoutPicture picture_{*this};
    /// The RGB frame the picture needs could not be allocated, so every frame waits.
    bool frameShort_ = false;
    /// Owned: the card's picture, RGB, each pixel corrected from its light. Sized off the hot path.
    Buffer corrected_;
    /// The staging frame beside the base's scratch, so the memory readout counts it.
    HeapBytes driverHeapBytes() const override { return DriverBase::driverHeapBytes() + corrected_.heap(); }
    /// One reused frame buffer, sized for the largest packet the format builds.
    uint8_t packet_[COLORLIGHT_MAX_FRAME] = {};
    /// millis() of the last frame sent: the `fps` limiter's reference.
    uint32_t lastSendTime_ = 0;
    /// Ethernet frames the MAC accepted since boot, counted on the encode task and read by tick1s; the difference per second is the packet rate shown.
    std::atomic<uint32_t> framesSent_{0};
    /// framesSent_ at the last status write: subtracting gives the rate without a timer.
    uint32_t framesReported_ = 0;
    uint32_t droppedReported_ = 0;   ///< the lost total at the last status, so a loss that stopped gives way to the other verdicts
    /// Ethernet frames the MAC refused since boot, cumulative, since a rate hides a slow trickle.
    std::atomic<uint32_t> framesDroppedTotal_{0};
    /// Wall frames since boot, sent whole or with a packet refused, counted on the encode task: what framesPerSecond and framesDropped report.
    std::atomic<uint32_t> wallFramesSent_{0}, wallFramesDropped_{0};
    uint32_t wallFramesAtSecond_ = 0, wallFramesLastSecond_ = 0;   ///< the sent count at the last tick1s, and the wall frames of the second before it
    /// Backing store for the status line, sized for the longest one, the split-drop report.
    char statusBuf_[96] = {};
    static constexpr uint8_t kCardMaxFps = 60;   ///< the card limit the `fps` guide states (bench, a 5A-75 on a NanoPi R28S)
    /// Whether a restart was already attempted for the current wedge; one attempt per wedge.
    bool restartTried_ = false;
    /// Set when a recovery attempt itself failed, latched so the softer warning cannot hide it.
    bool restartFailed_ = false;
    /// Whether this driver holds the raw-L2 claim, keeping prepare and release balanced.
    bool claimed_ = false;
};

}  // namespace mm
