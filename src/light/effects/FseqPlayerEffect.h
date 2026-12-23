#pragma once

#include "light/effects/ChannelDataSink.h"   // where the decoded frame lands, held and placed in wiring order
#include "light/effects/EffectBase.h"

#include "core/services/picture/MediaFileList.h"   // the sorted .fseq files under the filesystem root, the file picker's options
#include "light/util/FseqFile.h"     // the FSEQ header/sparse-range parser this effect plays back
#include "platform/platform_fs.h"   // FsReadStream, zlibInflateAll, fsReadStreamClose

#include <algorithm>   // std::min
#include <atomic>
#include <cstdio>
#include <cstring>

namespace mm {

/// Plays one FSEQ animation file from the filesystem onto this effect's layer, with the standard transport controls.
/// @card FseqPlayerEffect.gif
///
/// FSEQ is the Falcon Player/xLights sequence format: a flat, per-frame byte stream with no pixel semantics of its own. The file picker is the one the GIF and video sources use, `MediaFileList`; a show of several files is a playlist of looks, one file each.
///
/// @attribution FPP
///
/// @guide
///
/// ## A show of several files is a playlist
///
/// The player plays one file. For several in a row, save a look per file and put them in a playlist with a duration of 0: each item plays until its file ends or fails to read, then the playlist moves on, with its own order, shuffle and transitions. With `loop` off the file stops dark at its end.
///
/// ## Compressed files need ESP32
///
/// A zlib-compressed FSEQ (xLights/FPP's default) plays only on ESP32 boards; host and Teensy builds show a clean error instead of playing it.
///
/// Zstd-compressed files do not play on any target yet.
///
/// Export a show uncompressed if it needs to play everywhere.
///
/// ## The layout numbers its lights as the xLights model does
///
/// A frame holds one value per light in the order xLights numbers the model, which is the order the outputs drive them. Give the layout the same order, on a strip, a panel or a cube, and each light shows what the show sent it.
class FseqPlayerEffect : public EffectBase {
public:
    /// The transport's three states.
    enum class PlayState : uint8_t { Stopped, Playing, Paused };
    /// The two fpsSource values, public so a test can select one by name.
    static constexpr uint8_t kFpsFromFile = 0, kFpsManual = 1;

    /// Catalog tags: a recorded show, played back.
    const char* tags() const override { return "🖼️"; }

    /// Bind the transport buttons, the file picker, the loop switch and the position gauge.
    void defineControls() override {
        /// Starts a stopped transport, or resumes a paused one.
        controls_.addButton("play");
        /// Holds the current frame on screen.
        controls_.addButton("pause");
        /// Stops playback, resets the position and blanks the lights.
        controls_.addButton("stop");
        /// The .fseq file to play, from those under the filesystem root.
        /// @guide The list holds the .fseq files under the filesystem root, sorted by name: up to 64 files, in folders up to six deep, each path under 128 characters. An upload or a delete shows at once, and the selection follows its file; a picked file that is gone stays listed and fails to read.
        if (files_.count() > 0 && files_.options()) {
            controls_.addSelect("file", fileIndex_, files_.options(), files_.count());
            controls_.setPersistLabel(static_cast<uint8_t>(controls_.count() - 1));
        } else {
            // The path itself, read-only, in the form a saved label takes: a state loaded while the list is gone lands here, and the next scan returns to it.
            controls_.addText("file", files_.keptPath(), MediaFileList::kPathCap);
            controls_.setReadOnly(static_cast<uint8_t>(controls_.count() - 1), true);
        }
        /// Start the file again after its last frame; off, it stops dark there.
        controls_.addControl("loop", loop_);
        /// Where the frame rate comes from: the file's own, or `fps` set by hand.
        controls_.addSelect("fpsSource", fpsSource_, kFpsSourceOptions, 2);
        controls_.addControl("fps", fps_, 1, kMaxFps);
        controls_.setHidden(controls_.count() - 1, fpsSource_ != kFpsManual);
        /// How far into the file playback is, in frames.
        controls_.addProgress("position", frameIndex_, frameCount_, ProgressUnit::Count);
        /// Looks through the filesystem for .fseq files again.
        controls_.addButton("rescan");
    }

    /// Scan the filesystem for shows once.
    void setup() override {
        EffectBase::setup();
        if (enabled()) rescanFiles();
    }

    /// Size the sink to the layer, then start playing on its own once the effect becomes enabled.
    void prepare() override {
        sink_.prepare(/*senderMapped=*/true);   // an FSEQ frame is already in wiring order, the same shape NetworkReceiveEffect's sender-mapped frames take, so a serpentine layout is not applied twice
        sizeExpandBuf();
        if (files_.needsScan()) rescanFiles();   // the list is freed on release, so an enabled effect rebuilds it
        if (state_ == PlayState::Stopped && files_.count() == 0) endPending_ = true;   // no show to play is its end, which a playlist item waiting for one moves on at
        if (state_ == PlayState::Stopped && files_.count() > 0) {
            // Set before loadTrack: its own refreshStatus() must see Playing already, though loadTrack corrects this back on its own failure paths.
            state_ = PlayState::Playing;
            loadTrack();
        }
    }

    /// Close the open stream and force a clean stop before the base frees the frame buffers; the list keeps the picked path.
    void release() override {
        closeTrackStream();
        state_ = PlayState::Stopped;
        endPending_ = false;   // an end the released player owed counts no more
        files_.release(fileIndex_);
        rebuildControls();   // `file` turns to the kept path, as the list's options are gone
        EffectBase::release();
    }

    /// Render last tick's decoded frame, then decode the next due one: the blocking read lives here, never in `tick()`, at most one frame per call.
    void tick20ms() MM_NONBLOCKING override {
        // An end raised while the look was applied counts from the first tick, after the playlist took its count.
        if (endPending_) { endPending_ = false; ends_.fetch_add(1, std::memory_order_relaxed); }
        if (state_ != PlayState::Playing) return;
        const uint32_t now = elapsed();
        const uint32_t stepMs = effectiveStepMs();
        // Signed: after a rate change the deadline can lie ahead of now.
        if (static_cast<int32_t>(now - lastFrameMs_) < static_cast<int32_t>(stepMs)) return;
        lastFrameMs_ += stepMs;   // advance by one step, not to `now`: a stall catches up one frame at a time
        const bool wrote = aheadFrameReady_;
        if (aheadFrameReady_) { writeFrameToSink(); aheadFrameReady_ = false; }
        if (frameIndex_ >= header_.frameCount) {
            // The last frame keeps its step: the black that ends an unlooped file waits for the next one.
            if (wrote && !loop_) return;
            // The last frame rendered above; a loop reads its first frame in this same step, so the seam holds no frame twice.
            handleEndOfFile();
            if (state_ != PlayState::Playing) return;   // an unlooped end or a failed load
        }
        if (!decodeCurrentFrame()) return;   // a read failure above already stopped playback
        frameIndex_++;
    }

    /// Hand the sink's held frame to the output; tick20ms() is the only place new data reaches it.
    void tick() MM_NONBLOCKING override { sink_.tick(); }

    /// An FSEQ frame is in wiring order.
    bool deliversWiringOrder() const MM_NONBLOCKING override { return sink_.wiringOrder(); }
    /// The sink hands its held frame to the output.
    void copyWiringFrame(uint8_t* out, size_t bytes, bool force) override { sink_.copyWiringFrame(out, bytes, force); }

    /// How many times the file reached its last frame, looped or not: a playlist item of duration 0 moves on at the next one.
    uint32_t ends() const MM_NONBLOCKING override { return ends_.load(std::memory_order_relaxed); }

    /// A saved file no option names stays the pick: the next scan lists it, so its open fails visibly rather than another show playing in its place.
    void onUnlistedLabel(const char* controlName, const char* label) override {
        if (std::strcmp(controlName, "file") != 0) return;
        std::snprintf(files_.keptPath(), MediaFileList::kPathCap, "%s", label);
        rescanFiles();   // the loader sees the pick move and plays it, as it plays any changed file
    }

    /// Dispatch a transport button through a name-to-handler table, a Command row per button rather than a branch; a changed rate source rebuilds the controls so `fps` shows or hides, and a picked file plays at once unless stopped.
    void onControlChanged(const char* controlName) override {
        if (controlName) {
            if (std::strcmp(controlName, "fpsSource") == 0) rebuildControls();
            if (std::strcmp(controlName, "file") == 0 && state_ != PlayState::Stopped) { state_ = PlayState::Playing; loadTrack(); }
            for (const auto& row : kButtonHandlers) {
                if (std::strcmp(controlName, row.name) == 0) { (this->*row.handler)(); break; }
            }
        }
        EffectBase::onControlChanged(controlName);
    }

    /// Rescan when a show lands or leaves, so an upload through the File Manager reaches the picker unasked. An unrelated file, or a disabled effect, skips the whole-tree walk.
    void onFileChanged(const char* path) override {
        if (!enabled() || (path && !MediaFileList::hasExtension(path, ".fseq"))) return;
        rescanFiles();
    }

    // --- Test seams: inject state directly, since every real file call needs a test root to succeed on host ---

    /// Test seam: inject a parsed header directly, skipping the real file read.
    void setHeaderForTest(const fseq::FseqHeader& h) {
        header_ = h;
        frameCount_ = h.frameCount;
        frameBuf_.resize(h.channelCount);
        sizeExpandBuf();
        frameIndex_ = 0;
        currentBlockIndex_ = 0;
        currentBlockFirstFrame_ = 0;
        currentBlockFrameCount_ = 0;
        aheadFrameReady_ = false;
    }
    /// The scratch bytes the decoder holds right now: zero once released.
    size_t scratchBytesForTest() const {
        return headBuf_.bytes() + frameBuf_.bytes() + expandBuf_.bytes() + compBuf_.bytes() + blockBuf_.bytes() + zlibWork_.bytes();
    }
    /// Force the transport state directly.
    void setStateForTest(PlayState s) { state_ = s; }
    /// The current transport state.
    PlayState stateForTest() const { return state_; }
    /// The frame position within the file.
    uint32_t frameIndexForTest() const { return frameIndex_; }
    /// The .fseq files the last scan found.
    uint8_t fileCountForTest() const { return files_.count(); }
    /// The path of scanned file `i`, or null.
    const char* filePathForTest(uint8_t i) const { return files_.path(i); }
    /// The picked file's place in the list.
    uint8_t fileIndexForTest() const { return fileIndex_; }
    /// Pick scanned file `i` directly.
    void setFileIndexForTest(uint8_t i) { fileIndex_ = i; }
    /// Run end-of-file handling without waiting out the real frame cadence.
    void handleEndOfFileForTest() { handleEndOfFile(); }
    /// Force the loop switch directly.
    void setLoopForTest(bool on) { loop_ = on; }
    /// Force the playback rate directly.
    void setFpsForTest(uint8_t fps) { fps_ = fps; }
    /// Force the fps source directly, one of kFpsFromFile/kFpsManual above.
    void setFpsSourceForTest(uint8_t source) { fpsSource_ = source; }
    /// The milliseconds-per-frame decode is actually pacing on right now.
    uint32_t effectiveStepMsForTest() const { return effectiveStepMs(); }
    /// When the next frame is due, on the effect's clock.
    uint32_t nextDueForTest() const { return lastFrameMs_ + effectiveStepMs(); }
    /// Run one tick20ms decode step without waiting out the real frame cadence.
    void decodeOneFrameForTest() { lastFrameMs_ = elapsed() - effectiveStepMs(); tick20ms(); }

private:
    static constexpr const char* kFpsSourceOptions[] = {"file", "manual"};
    static constexpr size_t  kHeadBytes = 4096;
    /// 50, not the usual control range: tick20ms's own ~50 Hz cadence is the decode ceiling.
    static constexpr uint8_t kMaxFps = 50;
    /// The slowest step the decode cadence can honor: 1000 / kMaxFps, so a file-sourced rate above it clamps here.
    static constexpr uint32_t kMinStepMs = 1000u / kMaxFps;
    /// A ceiling against a corrupt block-length field: real exports ran up to ~300KB/block, so 4MB keeps headroom.
    static constexpr size_t kMaxCompressedBlockBytes = 4 * 1024 * 1024;

    MediaFileList files_{*this};   ///< the .fseq files under the filesystem root, sorted; held while enabled
    uint8_t  fileIndex_ = 0;       ///< the picked file, saved as its path
    bool     loop_ = true;         ///< start the file again after its last frame
    std::atomic<uint32_t> ends_{0};   ///< the times the file reached its last frame, read by the playlist's thread
    bool endPending_ = false;          ///< a failed or absent show, counted as an end at the next tick
    size_t lastWritten_ = 0;   ///< the bytes the last frame wrote, so a file of fewer channels darkens the rest
    uint8_t  fpsSource_ = kFpsFromFile;   ///< where the rate comes from: the file's step time, or fps_
    uint8_t  fps_ = 30;   ///< the manual playback rate; 1000/fps milliseconds per frame

    PlayState       state_ = PlayState::Stopped;
    fseq::FseqHeader header_ = {};
    uint32_t        frameIndex_ = 0;
    uint32_t        frameCount_ = 0;
    uint32_t        lastFrameMs_ = 0;

    /// The one open stream, read forward only, plus its buffered header; a restart or a new file reopens it.
    platform::FsReadStream stream_{};
    bool     streamOpen_ = false;
    ScratchBuffer<uint8_t> headBuf_{*this};   ///< the header, block table and sparse table of virtually any real file: kHeadBytes, sized when a file opens
    size_t   headLen_ = 0;          ///< bytes actually filled in headBuf_
    size_t   headPos_ = 0;          ///< how far into headBuf_ sequential reads have already consumed

    ChannelDataSink sink_{*this};               ///< where the decoded frame lands, held and placed in wiring order
    ScratchBuffer<uint8_t> frameBuf_{*this};    ///< the one decoded frame, read straight off the file or a compression block
    ScratchBuffer<uint8_t> expandBuf_{*this};   ///< a sparse frame expanded to the sink's own size, before the one write into it
    ScratchBuffer<uint8_t> compBuf_{*this};     ///< one compression block's compressed bytes
    ScratchBuffer<uint8_t> blockBuf_{*this};    ///< that block, decompressed
    ScratchBuffer<uint8_t> zlibWork_{*this};    ///< the decoder's state, lent to platform::zlibInflateAll for a zlib file
    uint32_t currentBlockIndex_ = 0;           ///< which compression-block-table entry is loaded
    uint32_t currentBlockFirstFrame_ = 0;      ///< that block's first frame
    uint32_t currentBlockFrameCount_ = 0;      ///< how many frames blockBuf_ covers
    bool     aheadFrameReady_ = false;         ///< frameBuf_ holds a frame decoded one tick ahead, not yet handed to sink_

    /// Sized for "playing: " + a kPathCap-1-char path, with headroom; setStatus holds the pointer, so this outlives the call.
    char statusBuf_[MediaFileList::kPathCap + 32] = {};

    /// Milliseconds per frame: the manual fps slider, or the file's own stepTimeMs capped at kMaxFps.
    uint32_t effectiveStepMs() const {
        if (fpsSource_ == kFpsManual) {
            if (fps_ == 0) return 1;   // defensive only: the control's own min bound keeps this unreachable
            const uint32_t ms = 1000u / fps_;
            return ms ? ms : 1;
        }
        if (header_.stepTimeMs == 0) return kMinStepMs;   // an unauthored rate defaults to the cap, not a division by zero
        return header_.stepTimeMs < kMinStepMs ? kMinStepMs : header_.stepTimeMs;
    }

    /// Warn when the file's own rate asks for more than kMaxFps, which file-sourced timing cannot honor; true if it did.
    bool warnIfFileRateExceedsCap() {
        if (fpsSource_ != kFpsFromFile || header_.stepTimeMs == 0 || header_.stepTimeMs >= kMinStepMs) return false;
        const unsigned fileFps = 1000u / header_.stepTimeMs;
        std::snprintf(statusBuf_, sizeof(statusBuf_),
                      "file requests %ufps, capped at %u", fileFps, static_cast<unsigned>(kMaxFps));
        setStatus(statusBuf_, Severity::Warning);
        return true;
    }

    /// The `play` button: start a stopped transport, or resume a paused one.
    void handlePlay() {
        if (state_ == PlayState::Stopped) {
            if (files_.count() == 0) return;
            state_ = PlayState::Playing;   // set before loadTrack; see prepare()'s own comment
            loadTrack();
            return;
        }
        if (state_ != PlayState::Paused) return;
        lastFrameMs_ = elapsed();   // rebase, so a long pause does not fire a catch-up burst
        state_ = PlayState::Playing;
    }

    /// The `pause` button: only takes effect while playing.
    void handlePause() {
        if (state_ != PlayState::Playing) return;
        state_ = PlayState::Paused;
        refreshStatus();
    }

    /// The `stop` button: close the stream and reset position, only while playing or paused.
    void handleStop() {
        if (state_ != PlayState::Playing && state_ != PlayState::Paused) return;
        stopDark();
    }

    /// Close the stream, rewind and black out: the end of an unlooped file and the stop button alike.
    void stopDark() {
        closeTrackStream();   // a later play reopens and reads frame 0 forward
        state_ = PlayState::Stopped;
        frameIndex_ = 0;
        aheadFrameReady_ = false;   // about to black out anyway: no point rendering it first
        writeBlackFrame();
        refreshStatus();
    }

    /// The file's end: counted, then played again from the start or stopped dark.
    void handleEndOfFile() {
        // tick20ms() already rendered any pending frame before calling here; this only guards a direct call (handleEndOfFileForTest).
        if (aheadFrameReady_) { writeFrameToSink(); aheadFrameReady_ = false; }
        ends_.fetch_add(1, std::memory_order_relaxed);
        if (loop_) loadTrack(/*continuing=*/true);   // re-opens from frame 0: a forward-only stream cannot rewind in place
        else stopDark();
    }

    /// Close the open stream, if any; safe to call with no stream open.
    void closeTrackStream() {
        if (streamOpen_) platform::fsReadStreamClose(stream_);
        streamOpen_ = false;
        headLen_ = 0;
        headPos_ = 0;
    }

    /// Open `path` fresh and buffer its header region; false when the file can't be opened or has no bytes.
    bool openTrackStream(const char* path) {
        closeTrackStream();
        if (!headBuf_.resize(kHeadBytes) || !platform::fsReadStreamOpen(stream_, path)) return false;
        streamOpen_ = true;
        size_t got = 0;
        while (got < kHeadBytes) {
            const int n = platform::fsReadStreamRead(stream_, reinterpret_cast<char*>(headBuf_.data()) + got, kHeadBytes - got);
            if (n <= 0) break;
            got += static_cast<size_t>(n);
        }
        headLen_ = got;
        headPos_ = 0;
        return got > 0;
    }

    /// Pull `n` sequential file bytes into `dst`: the buffered header region first, the live stream after.
    bool readBytes(uint8_t* dst, size_t n) {
        size_t fromHead = 0;
        if (headPos_ < headLen_) {
            fromHead = n < (headLen_ - headPos_) ? n : (headLen_ - headPos_);
            std::memcpy(dst, headBuf_.data() + headPos_, fromHead);
            headPos_ += fromHead;
        }
        const size_t remain = n - fromHead;
        if (remain == 0) return true;
        if (!streamOpen_) return false;
        size_t got = 0;
        while (got < remain) {
            const int r = platform::fsReadStreamRead(stream_, reinterpret_cast<char*>(dst + fromHead + got), remain - got);
            if (r <= 0) return false;
            got += static_cast<size_t>(r);
        }
        return true;
    }

    /// Discards `n` live-stream bytes between the buffered header region and `channelDataOffset`, for a file whose variable-length metadata outgrows `headBuf_`.
    bool skipHeaderGap(size_t n) {
        uint8_t discard[256];
        while (n > 0) {
            const size_t chunk = n < sizeof(discard) ? n : sizeof(discard);
            if (!readBytes(discard, chunk)) return false;
            n -= chunk;
        }
        return true;
    }

    /// Report why a track did not load or play, stop the transport and rewind, and count it as an end at the next tick, so a playlist item waiting for one moves on; always false, so a failure path returns it.
    bool failLoad(const char* message) {
        setStatus(message, Severity::Error);
        state_ = PlayState::Stopped;
        frameIndex_ = 0;
        endPending_ = true;
        return false;
    }

    /// Open and parse the picked file's header; forces Stopped and reports the reason on failure. A loop continues the clock, so the seam holds no frame twice.
    bool loadTrack(bool continuing = false) {
        const char* path = files_.path(fileIndex_);
        if (!path) return failLoad("no .fseq file");
        if (!openTrackStream(path)) return failLoad("file read failed");
        fseq::FseqHeader hdr;
        const fseq::ParseError err = fseq::parseHeader(headBuf_.data(), headLen_, hdr);
        const char* errMsg = nullptr;
        switch (err) {
            case fseq::ParseError::BadMagic:               errMsg = "not an FSEQ file"; break;
            case fseq::ParseError::UnsupportedVersion:     errMsg = "unsupported FSEQ version"; break;
            case fseq::ParseError::UnsupportedCompression: errMsg = "compressed (zstd) FSEQ not supported yet"; break;
            case fseq::ParseError::Truncated:              errMsg = "FSEQ header truncated or unreadable"; break;
            case fseq::ParseError::Empty:                  errMsg = "empty show: 0 channels or frames"; break;
            default: break;   // None, or TooManySparseRanges (non-fatal, handled below)
        }
        if (!errMsg && hdr.compressionType == fseq::CompressionType::Zlib && hdr.compressionBlockCount == 0) {
            errMsg = "zlib file declares no compression blocks";
        }
        if (!errMsg && hdr.compressionType == fseq::CompressionType::Zlib && !platform::hasZlibInflate) {
            errMsg = "zlib plays on ESP32 only";
        }
        if (errMsg) return failLoad(errMsg);
        header_ = hdr;
        frameBuf_.resize(header_.channelCount);
        if (!frameBuf_ || !sizeBlockBuffers() || !sizeExpandBuf()) return failLoad("out of memory for this track, or its block table is invalid");
        headPos_ = header_.channelDataOffset;   // skip the header, land exactly where frame 0 starts
        if (headPos_ > headLen_ && !skipHeaderGap(headPos_ - headLen_)) return failLoad("FSEQ header truncated or unreadable");
        // Taken once the track has loaded: a failed load leaves the total the card shows, which the next load then compares against.
        const bool totalChanged = frameCount_ != header_.frameCount;
        frameCount_ = header_.frameCount;
        currentBlockIndex_ = 0;
        currentBlockFirstFrame_ = 0;
        currentBlockFrameCount_ = 0;
        aheadFrameReady_ = false;
        frameIndex_ = 0;
        if (!continuing) lastFrameMs_ = elapsed();   // a new play takes the clock from now; a loop keeps the last frame on show to its own deadline
        if (totalChanged) rebuildControls();   // the "position" progress total: a loop to a track of the same length keeps the card as it is
        if (!warnIfFileRateExceedsCap()) {
            if (err == fseq::ParseError::TooManySparseRanges) setStatus("FSEQ sparse range table clipped", Severity::Warning);
            else refreshStatus();
        }
        return true;
    }

    /// Size the block buffers and decoder workspace once for the track's largest block, so the 50 Hz path never allocates.
    bool sizeBlockBuffers() {
        size_t maxCompressed = 0, maxDecompressed = 0;
        if (header_.compressionType == fseq::CompressionType::Zlib) {
            for (uint32_t i = 0; i < header_.compressionBlockCount; i++) {
                uint32_t firstFrame = 0, byteLen = 0, frames = 0;
                size_t decompLen = 0;
                if (!blockExtent(i, firstFrame, byteLen, frames, decompLen)) return false;
                if (byteLen > maxCompressed) maxCompressed = byteLen;
                if (decompLen > maxDecompressed) maxDecompressed = decompLen;
            }
        }
        const bool zlib = header_.compressionType == fseq::CompressionType::Zlib;
        return compBuf_.resize(maxCompressed) && blockBuf_.resize(maxDecompressed) && zlibWork_.resize(zlib ? platform::zlibWorkspaceBytes() : 0);
    }

    /// Size the sparse expansion buffer to the sink, once per track and per layer resize; a dense track frees it.
    bool sizeExpandBuf() {
        return expandBuf_.resize(header_.sparseRangeCount ? sink_.bytes() : 0);
    }

    /// One compression block's table entry, validated: where it starts, its compressed length, and how many frames and decompressed bytes it covers.
    bool blockExtent(uint32_t index, uint32_t& firstFrame, uint32_t& byteLen, uint32_t& frames, size_t& decompLen) const {
        if (index >= header_.compressionBlockCount || !fseq::blockEntry(headBuf_.data(), headLen_, index, firstFrame, byteLen)) return false;
        const bool hasNext = index + 1 < header_.compressionBlockCount;
        uint32_t nextFirstFrame = 0, nextByteLen = 0;
        if (hasNext && !fseq::blockEntry(headBuf_.data(), headLen_, index + 1, nextFirstFrame, nextByteLen)) return false;
        if (!fseq::validateBlockRange(firstFrame, header_.frameCount, hasNext, nextFirstFrame, header_.channelCount, frames, decompLen))
            return false;
        return byteLen != 0 && byteLen <= kMaxCompressedBlockBytes && frames != 0;
    }

    /// Decode frame `frameIndex_` into `frameBuf_`, one tick ahead of its render. The one blocking read `tick20ms` makes, bounded to one frame or block.
    bool decodeCurrentFrame() {
        if (header_.compressionType == fseq::CompressionType::Zlib) {
            const char* why = nullptr;
            const uint8_t* rawFrame = frameFromCompressedBlock(frameIndex_, why);
            if (!rawFrame) return failLoad(why);
            std::memcpy(frameBuf_.data(), rawFrame, header_.channelCount);
        } else if (!readBytes(frameBuf_.data(), header_.channelCount)) {
            return failLoad("file read failed mid-file");
        }
        aheadFrameReady_ = true;
        return true;
    }

    /// Place the decoded frame into `sink_`, sparse or dense.
    void writeFrameToSink() {
        uint8_t* frame = frameBuf_.data();
        size_t bytes = header_.channelCount;
        if (header_.sparseRangeCount != 0) {
            // Unmapped channels go dark: the sparse table only addresses the fixtures a show touches.
            if (expandBuf_.bytes() != sink_.bytes()) return;   // sized by sizeExpandBuf(), off the render path
            std::memset(expandBuf_.data(), 0, expandBuf_.bytes());
            fseq::expandSparseFrame(header_, frameBuf_.data(), header_.channelCount, expandBuf_.data(), expandBuf_.bytes());
            frame = expandBuf_.data();
            bytes = expandBuf_.bytes();
        }
        sink_.write(0, frame, bytes);
        if (bytes < lastWritten_) writeZeros(bytes, lastWritten_);   // a file of fewer channels darkens the last one's extra lights, once
        lastWritten_ = bytes;
    }

    /// Write one all-zero frame into the sink: the stop transition's one-time black-out.
    void writeBlackFrame() {
        writeZeros(0, sink_.bytes());
        lastWritten_ = 0;
    }

    /// Zero the sink's bytes from `from` up to `to`, through a small static chunk.
    void writeZeros(size_t from, size_t to) {
        static constexpr uint8_t kZero[256] = {};
        to = std::min(to, sink_.bytes());
        for (size_t off = from; off < to; off += sizeof(kZero)) sink_.write(off, kZero, std::min(to - off, sizeof(kZero)));
    }

    /// The raw bytes for `frameIndex` out of the current (or a freshly loaded) compression block, or null with `why` naming what failed.
    const uint8_t* frameFromCompressedBlock(uint32_t frameIndex, const char*& why) {
        while (frameIndex >= currentBlockFirstFrame_ + currentBlockFrameCount_) {
            why = loadNextBlock();
            if (why) return nullptr;
        }
        // A block table not starting at frame 0 is malformed; fail rather than underflow this subtraction.
        if (frameIndex < currentBlockFirstFrame_) { why = "FSEQ block table does not start at frame 0"; return nullptr; }
        const size_t offset = static_cast<size_t>(frameIndex - currentBlockFirstFrame_) * header_.channelCount;
        return blockBuf_.data() + offset;
    }

    /// Read, decompress and install the next compression block into the buffers `loadTrack` sized, or name what failed; its byte count sets this call's real cost.
    const char* loadNextBlock() {
        uint32_t firstFrame = 0, byteLen = 0, frames = 0;
        size_t decompLen = 0;
        if (!blockExtent(currentBlockIndex_, firstFrame, byteLen, frames, decompLen) || byteLen > compBuf_.bytes() || decompLen > blockBuf_.bytes())
            return "FSEQ block table entry invalid";
        if (!readBytes(compBuf_.data(), byteLen)) return "file read failed mid-file";
        size_t outLen = 0;
        if (!platform::zlibInflateAll(zlibWork_.data(), compBuf_.data(), byteLen, blockBuf_.data(), decompLen, outLen) || outLen != decompLen)
            return "compressed block does not match its declared size";

        currentBlockFirstFrame_ = firstFrame;
        currentBlockFrameCount_ = frames;
        currentBlockIndex_++;
        return nullptr;
    }

    /// Re-scan the filesystem root for `.fseq` files into the picker, keeping the picked file.
    void rescanFiles() {
        files_.rescan([](const char* name) { return MediaFileList::hasExtension(name, ".fseq"); }, fileIndex_);
        if (files_.needsScan()) setStatus("out of memory for the file list", Severity::Error);
        else if (files_.skipped()) setStatus("some .fseq files left out: a path of 128 characters or more, or past 64 files", Severity::Warning);
        rebuildControls();
    }

    /// One row of `onControlChanged`'s dispatch table: a button's name and its handler.
    struct ButtonHandler { const char* name; void (FseqPlayerEffect::*handler)(); };
    /// Every transport button, in no particular order, declared this late so rescanFiles is already in scope.
    static constexpr ButtonHandler kButtonHandlers[] = {
        {"play", &FseqPlayerEffect::handlePlay},
        {"pause", &FseqPlayerEffect::handlePause},
        {"stop", &FseqPlayerEffect::handleStop},
        {"rescan", &FseqPlayerEffect::rescanFiles},
    };

    /// Show the transport state and the file.
    void refreshStatus() {
        const char* path = files_.path(fileIndex_);
        if (!path) { setStatus("no .fseq file"); return; }
        const char* label = state_ == PlayState::Playing ? "playing"
                           : state_ == PlayState::Paused  ? "paused"
                                                           : "stopped";
        std::snprintf(statusBuf_, sizeof(statusBuf_), "%s: %s", label, path);
        setStatus(statusBuf_);
    }
};

} // namespace mm
