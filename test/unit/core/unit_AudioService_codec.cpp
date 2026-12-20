/// @module AudioService
/// @also I2cBusModule

/// The wired microphone is runtime configuration: AudioService names the slot it fills, and the codec in front of it with its address on the board's I2C bus; its readouts show each to its audience.

#include "doctest.h"
#include "core/services/AudioService.h"
#include "platform/platform_audio.h"   // CodecType, MicSlot

#include <cstring>
#include <string>

// A mic's L/R pin tied to ground fills the left slot, the common wiring; one tied to 3.3 V fills the right, and the setting follows it live.
TEST_CASE("the microphone channel defaults to left and a change re-initializes the microphone") {
    mm::AudioService audio;
    CHECK(audio.micChannel == mm::AudioService::kChannelLeft);
    CHECK(audio.affectsPrepare("micChannel"));
    CHECK(static_cast<mm::platform::MicSlot>(mm::AudioService::kChannelLeft) == mm::platform::MicSlot::Left);
    CHECK(static_cast<mm::platform::MicSlot>(mm::AudioService::kChannelRight) == mm::platform::MicSlot::Right);
}

// A direct digital microphone is the default, so a board without a codec never touches a bus.
TEST_CASE("a microphone asks for no codec until one is named") {
    mm::AudioService audio;
    CHECK(audio.codecType() == mm::platform::CodecType::None);
    audio.codec = mm::AudioService::kCodecEs8311;
    CHECK(audio.codecType() == mm::platform::CodecType::Es8311);
    audio.codec = mm::AudioService::kCodecEs7210;
    CHECK(audio.codecType() == mm::platform::CodecType::Es7210);
}

// Every codec setting re-initializes the microphone, as a pin change does, so an edit applies live.
TEST_CASE("changing the codec, its address or its gain re-initializes the microphone") {
    mm::AudioService audio;
    for (const char* name : {"codec", "codecAddr", "codecGain"}) CHECK(audio.affectsPrepare(name));
}

// A microphone is the default input behind a codec; a line-in source takes the gain down to 0 dB.
TEST_CASE("the codec gain defaults to a microphone's 30 dB") {
    mm::AudioService audio;
    CHECK(audio.codecGain == 30);
}

// The bus scan names the codec at its address only while the wired microphone uses one.
TEST_CASE("the codec is reported on the bus only while the local microphone uses one") {
    mm::AudioService audio;
    mm::MoonModule::I2cDevice dev[2];
    audio.mode = mm::AudioService::kLocalMode;
    CHECK(audio.i2cDevices(dev, 2) == 0);   // no codec named
    audio.codec = mm::AudioService::kCodecEs8311;
    REQUIRE(audio.i2cDevices(dev, 2) == 1);
    CHECK(dev[0].addr == 0x18);
    CHECK(std::string(dev[0].role) == "ES8311");
    audio.codec = mm::AudioService::kCodecEs7210;   // a microphone ADC, at the address its strapping gives
    audio.codecAddr = 0x40;
    REQUIRE(audio.i2cDevices(dev, 2) == 1);
    CHECK(dev[0].addr == 0x40);
    CHECK(std::string(dev[0].role) == "ES7210");
    audio.mode = mm::AudioService::kSimMode;
    CHECK(audio.i2cDevices(dev, 2) == 0);   // a synthesized signal drives no chip
}

// The show reads the level and the beat; what the analysis hears is tuning, and what it costs is the firmware's.
TEST_CASE("the audio readouts show the level and the beat to everyone, the analysis to experts and its cost to developers") {
    mm::AudioService audio;
    audio.defineControls();
    const auto minModeOf = [&](const char* name) {
        for (uint8_t i = 0; i < audio.controls().count(); i++)
            if (std::strcmp(audio.controls()[i].name, name) == 0) return static_cast<int>(audio.controls()[i].minMode);
        return -1;
    };
    for (const char* name : {"dynamics", "beat"}) CHECK(minModeOf(name) == mm::kModeUser);
    for (const char* name : {"onsets", "peakFrequency", "ranges", "notes", "key"}) CHECK(minModeOf(name) == mm::kModeExpert);
    CHECK(minModeOf("cpu") == mm::kModeDeveloper);
    CHECK(minModeOf("level RMS") == -1);   // the level shows in dynamics, in dBFS against the floor and the gate
}
