/// @module NetworkSendDriver

#include "doctest.h"
#include "light/drivers/NetworkSendDriver.h"
#include "correction_presets.h"
#include "unit/core/conditional_controls.h"   // isVisible, isHidden
#include "platform/platform_clock.h"   // setTestNowMs, delayUs, micros
#include "platform/platform_net.h"   // UdpSocket, setTestOnLinkNetwork

#include <cstring>
#include <cstdio>
#include <string>
#include <vector>

// The built packet contains the exact header layout the Art-Net spec mandates: ID, OpCode, version, sequence, physical, universe, an even length, data.
TEST_CASE("ArtNet packet header format") {
    uint8_t data[3] = {255, 0, 128};
    uint8_t packet[mm::ARTNET_HEADER_SIZE + 4];

    size_t len = mm::buildArtDmxPacket(packet, 0, 42, data, 3);

    CHECK(len == mm::ARTNET_HEADER_SIZE + 4);   // Art-Net 4 asks for an even Length: three channels go out as four

    // "Art-Net\0" at offset 0
    CHECK(std::memcmp(packet, "Art-Net", 8) == 0);

    // OpCode: 0x5000 little-endian at offset 8
    CHECK(packet[8] == 0x00);
    CHECK(packet[9] == 0x50);

    // Protocol version: 14 big-endian at offset 10
    CHECK(packet[10] == 0x00);
    CHECK(packet[11] == 0x0e);

    // Sequence at offset 12
    CHECK(packet[12] == 42);

    // Physical at offset 13
    CHECK(packet[13] == 0);

    // Universe: 0 little-endian at offset 14
    CHECK(packet[14] == 0x00);
    CHECK(packet[15] == 0x00);

    // Length: 4 big-endian at offset 16, the three channels rounded up to even
    CHECK(packet[16] == 0x00);
    CHECK(packet[17] == 0x04);

    // Data at offset 18, then the zero channel that pads it
    CHECK(packet[18] == 255);
    CHECK(packet[19] == 0);
    CHECK(packet[20] == 128);
    CHECK(packet[21] == 0);
}

// Universe 259 (0x0103) is encoded little-endian (low byte first), matching the Art-Net wire format.
TEST_CASE("ArtNet packet with non-zero universe") {
    uint8_t data[6] = {1, 2, 3, 4, 5, 6};
    uint8_t packet[mm::ARTNET_HEADER_SIZE + 6];

    mm::buildArtDmxPacket(packet, 259, 0, data, 6);

    // Universe 259 = 0x0103, little-endian
    CHECK(packet[14] == 0x03);
    CHECK(packet[15] == 0x01);
}

// 256 RGB lights (768 bytes) split across exactly 2 universes (510 + 258), matching the 510-channel-per-universe cap.
TEST_CASE("ArtNet universe splitting for 256 RGB lights") {
    // 256 RGB lights = 768 bytes = 2 universes (510 + 258)
    constexpr size_t maxPerUniverse = mm::MAX_CHANNELS_PER_UNIVERSE;
    constexpr size_t totalBytes = 256 * 3;

    size_t universeCount = 0;
    size_t sent = 0;
    while (sent < totalBytes) {
        size_t chunk = totalBytes - sent;
        if (chunk > maxPerUniverse) chunk = maxPerUniverse;
        sent += chunk;
        universeCount++;
    }

    CHECK(universeCount == 2);
    CHECK(sent == totalBytes);
}

// The data-length field is encoded big-endian (high byte first), unlike the universe field, matching the Art-Net spec.
TEST_CASE("ArtNet packet length field is big-endian") {
    uint8_t data[510];
    std::memset(data, 0, sizeof(data));
    uint8_t packet[mm::ARTNET_HEADER_SIZE + 510];

    mm::buildArtDmxPacket(packet, 0, 0, data, 510);

    // 510 = 0x01FE, big-endian
    CHECK(packet[16] == 0x01);
    CHECK(packet[17] == 0xFE);
}

// The built E1.31 packet carries the exact ACN layout strict sACN receivers (and tools like xLights) validate. Identifier, the three flags+length fields, CID, source name, priority, universe, property count, start code.
TEST_CASE("E1.31 packet header format") {
    uint8_t cid[mm::E131_CID_LENGTH];
    for (uint8_t i = 0; i < mm::E131_CID_LENGTH; i++) cid[i] = static_cast<uint8_t>(0xC0 + i);
    uint8_t data[3] = {255, 0, 128};
    uint8_t pkt[mm::E131_HEADER_SIZE + 3];

    const size_t len = mm::buildE131Packet(pkt, 0x0103, 42, cid, data, 3);
    REQUIRE(len == mm::E131_HEADER_SIZE + 3);   // totalLen = 129

    // Root layer: preamble, ACN identifier, flags+length (0x7000 | 129-16), vector, CID.
    CHECK(pkt[0] == 0x00); CHECK(pkt[1] == 0x10);
    CHECK(std::memcmp(pkt + 4, "ASC-E1.17\0\0\0", 12) == 0);
    CHECK(pkt[16] == 0x70); CHECK(pkt[17] == 113);
    CHECK(pkt[21] == 0x04);
    CHECK(std::memcmp(pkt + 22, cid, mm::E131_CID_LENGTH) == 0);

    // Framing layer: flags+length (129-38=91), vector, source name, priority 100, sequence, universe big-endian.
    CHECK(pkt[38] == 0x70); CHECK(pkt[39] == 91);
    CHECK(pkt[43] == 0x02);
    CHECK(std::strcmp(reinterpret_cast<const char*>(pkt + 44), "MoonLight") == 0);
    CHECK(pkt[108] == 100);
    CHECK(pkt[111] == 42);
    CHECK(pkt[113] == 0x01); CHECK(pkt[114] == 0x03);

    // DMP layer: flags+length (129-115=14), vector, address/data type, increment, property count = 1 + 3, start code 0; then the data.
    CHECK(pkt[115] == 0x70); CHECK(pkt[116] == 14);
    CHECK(pkt[117] == 0x02);
    CHECK(pkt[118] == 0xA1);
    CHECK(pkt[122] == 0x01);
    CHECK(pkt[123] == 0x00); CHECK(pkt[124] == 4);
    CHECK(pkt[125] == 0x00);
    CHECK(pkt[126] == 255); CHECK(pkt[127] == 0); CHECK(pkt[128] == 128);
}

// The built DDP packet carries version+push bits, RGB data type, default destination, and big-endian offset/length.
TEST_CASE("DDP packet header format") {
    uint8_t data[3] = {255, 0, 128};
    uint8_t pkt[mm::DDP_HEADER_SIZE + 3];

    const size_t len = mm::buildDdpPacket(pkt, 0x01020304u, /*push=*/false, data, 3);
    REQUIRE(len == mm::DDP_HEADER_SIZE + 3);
    CHECK(pkt[0] == 0x40);                    // version 01, push clear
    CHECK(pkt[2] == 0x01);                    // RGB
    CHECK(pkt[3] == 0x01);                    // default display
    CHECK(pkt[4] == 0x01); CHECK(pkt[5] == 0x02);
    CHECK(pkt[6] == 0x03); CHECK(pkt[7] == 0x04);   // offset big-endian
    CHECK(pkt[8] == 0x00); CHECK(pkt[9] == 0x03);   // length big-endian
    CHECK(pkt[10] == 255);

    mm::buildDdpPacket(pkt, 0, /*push=*/true, data, 3);
    CHECK(pkt[0] == 0x41);                    // push set on the frame's last packet
}

// No receivers by default, so an unconfigured driver idles rather than broadcasting: a 128x128 grid's broadcast starved an ESP32 on the bench.
TEST_CASE("NetworkSendDriver: no destination by default: it idles, and says why") {
    mm::NetworkSendDriver d;
    CHECK(d.receivers[0] == '\0');            // blank, NOT an inherited broadcast address
    d.defineControls();
    d.prepare();
    CHECK(d.status() != nullptr);        // explains itself rather than idling silently
}

// The base places the window, so every driver that reads a slice shows it in the same spot.
TEST_CASE("NetworkSendDriver: start and count follow the correction block, before the driver's own controls") {
    mm::NetworkSendDriver d;
    d.defineControls();
    auto at = [&](const char* name) {
        for (uint8_t i = 0; i < d.controls().count(); i++)
            if (std::strcmp(d.controls()[i].name, name) == 0) return static_cast<int>(i);
        return -1;
    };
    REQUIRE(at("warmWhiteTemperature") > at("whiteMode"));   // the white LEDs' temperatures close the block
    CHECK(at("start") == at("warmWhiteTemperature") + 1);
    CHECK(at("count") == at("start") + 1);
    CHECK(at("protocol") == at("count") + 1);
}

// One driver feeds N tubes, each its own receiver and its own run of the window, the unicast shape Art-Net 4 requires.
TEST_CASE("NetworkSendDriver: a range fans the window out over its tubes, one slice each") {
    mm::Buffer src;
    src.allocate(300, 3);                     // 300 lights to spread over the tubes
    mm::NetworkSendDriver d;
    d.defineControls();
    std::snprintf(d.receivers, sizeof(d.receivers), "%s", "192.168.1.70-74");    // 5 tubes: .70 .71 .72 .73 .74
    d.setSourceBuffer(&src);
    d.prepare();

    REQUIRE(d.destinationCount() == 5);
    CHECK(d.destinationAt(0)[3] == 70);
    CHECK(d.destinationAt(4)[3] == 74);       // inclusive at BOTH ends: 70-74 is five tubes
    CHECK(d.destinationAt(2)[0] == 192);      // the typed-once subnet carries across the range
    CHECK(d.destinationAt(2)[2] == 1);

    // Blank lightsPerReceiver → the window splits evenly across the tubes (the ledsPerPin idiom).
    for (uint8_t i = 0; i < 5; i++) CHECK(d.lightsAt(i) == 60);   // 300 / 5
}

// The budget counts the lights the receivers take, so a short lightsPerReceiver keeps its lights bright under a window of many.
TEST_CASE("NetworkSendDriver budgets the lights its receivers take, not the whole window") {
    mm::Buffer src;
    src.allocate(300, 3);
    mm::NetworkSendDriver d;
    d.defineControls();
    d.setMaxCurrentForTest(2000);
    std::snprintf(d.receivers, sizeof(d.receivers), "%s", "10.0.0.1");
    std::snprintf(d.lightsPerReceiver, sizeof(d.lightsPerReceiver), "%s", "1");
    d.setSourceBuffer(&src);
    d.prepare();
    REQUIRE(d.lightsAt(0) == 1);
    CHECK(d.currentLimit() == 1.0f);   // one light at full white is 43 mA; the window's 300 would be 12.9 A
    d.release();
}

TEST_CASE("NetworkSendDriver: lightsPerReceiver follows the ledsPerPin idiom") {
    mm::Buffer src;
    src.allocate(300, 3);
    mm::NetworkSendDriver d;
    d.defineControls();
    std::snprintf(d.receivers, sizeof(d.receivers), "%s", "192.168.1.70,71,72");
    d.setSourceBuffer(&src);

    SUBCASE("one number = that many to EVERY tube") {
        std::snprintf(d.lightsPerReceiver, sizeof(d.lightsPerReceiver), "%s", "100");
        d.prepare();
        CHECK(d.lightsAt(0) == 100);
        CHECK(d.lightsAt(1) == 100);
        CHECK(d.lightsAt(2) == 100);
    }
    SUBCASE("a list = one per tube, by position") {
        std::snprintf(d.lightsPerReceiver, sizeof(d.lightsPerReceiver), "%s", "150,100,50");
        d.prepare();
        CHECK(d.lightsAt(0) == 150);          // tubes may differ in length
        CHECK(d.lightsAt(1) == 100);
        CHECK(d.lightsAt(2) == 50);
    }
}

// A typo in tube 3 of 5 idles the driver rather than sending to the valid prefix while the card shows an error.
TEST_CASE("NetworkSendDriver: a malformed receivers entry idles the driver, publishing no partial destination list") {
    mm::Buffer src;
    src.allocate(300, 3);
    mm::NetworkSendDriver d;
    d.defineControls();
    d.setSourceBuffer(&src);

    // A good run, so there IS prior state to leak.
    std::snprintf(d.receivers, sizeof(d.receivers), "%s", "192.168.1.70-74");
    d.prepare();
    REQUIRE(d.destinationCount() == 5);

    SUBCASE("a bad address after good ones publishes NOTHING") {
        std::snprintf(d.receivers, sizeof(d.receivers), "%s", "192.168.1.70,71,999,73");
        d.prepare();
        CHECK(d.destinationCount() == 0);          // not 2: the valid prefix must not go live
        CHECK(d.status() != nullptr);              // and the user is told
    }
    SUBCASE("a bad lightsPerReceiver publishes NOTHING either") {
        std::snprintf(d.receivers, sizeof(d.receivers), "%s", "192.168.1.70-74");
        std::snprintf(d.lightsPerReceiver, sizeof(d.lightsPerReceiver), "%s", "abc");
        d.prepare();
        CHECK(d.destinationCount() == 0);          // the receivers parsed fine, but the split did not
        CHECK(d.status() != nullptr);
    }
}

// A short lightsPerReceiver list splits the rest evenly, as ledsPerPin does, and a long one ignores the extras.
TEST_CASE("NetworkSendDriver: a lightsPerReceiver list that doesn't match the tube count still slices sanely") {
    mm::Buffer src;
    src.allocate(300, 3);
    mm::NetworkSendDriver d;
    d.defineControls();
    d.setSourceBuffer(&src);
    std::snprintf(d.receivers, sizeof(d.receivers), "%s", "192.168.1.70,71,72");   // 3 tubes

    SUBCASE("a SHORT list: the named tubes take their counts, the rest split the remainder") {
        std::snprintf(d.lightsPerReceiver, sizeof(d.lightsPerReceiver), "%s", "150");   // one value = every tube
        d.prepare();
        REQUIRE(d.destinationCount() == 3);
        CHECK(d.lightsAt(0) == 150);
        CHECK(d.lightsAt(1) == 150);
        CHECK(d.lightsAt(2) == 0);     // the 300-light window is exhausted: clamped, not wrapped
    }
    SUBCASE("a LONGER list than there are tubes: the extras are ignored, no overrun") {
        std::snprintf(d.lightsPerReceiver, sizeof(d.lightsPerReceiver), "%s", "50,60,70,80,90");
        d.prepare();
        REQUIRE(d.destinationCount() == 3);   // still 3 tubes: the list does not invent destinations
        CHECK(d.lightsAt(0) == 50);
        CHECK(d.lightsAt(1) == 60);
        CHECK(d.lightsAt(2) == 70);
    }
}

// sACN's group carries the universe, 239.255.{hi}.{lo} (E1.31 section 9.3.1), so a snooping switch filters per universe.
TEST_CASE("sACN multicast puts the universe number in the destination address") {
    uint8_t addr[4];
    mm::NetworkSendDriver::e131MulticastAddr(1, addr);
    CHECK(addr[0] == 239); CHECK(addr[1] == 255); CHECK(addr[2] == 0); CHECK(addr[3] == 1);

    mm::NetworkSendDriver::e131MulticastAddr(2, addr);
    CHECK(addr[3] == 2);                       // a different universe is a different group

    // The high byte carries universes past 255, which is where a big rig lives.
    mm::NetworkSendDriver::e131MulticastAddr(300, addr);
    CHECK(addr[2] == 1); CHECK(addr[3] == 44);  // 300 = 0x012C
}

// A universe carries exactly channels_per_universe channels, the way a receiver with the same setting reads them, so at 512 an RGB light straddles two.
TEST_CASE("NetworkSendDriver: each Art-Net universe carries exactly channels_per_universe channels") {
    for (uint16_t perUniverse : {uint16_t(510), uint16_t(512)}) {
        CAPTURE(perUniverse);
        mm::Buffer source;
        REQUIRE(source.allocate(300, 3));   // 900 bytes: a full universe and the rest
        mm::platform::UdpSocket rx;
        REQUIRE(rx.open());
        REQUIRE(rx.bind(mm::ARTNET_PORT));
        mm::NetworkSendDriver driver;
        mm::Correction correction;
        mm::rebuildFromPreset(correction, 255, mm::PresetOrder::RGB);
        driver.correctionForTest() = correction;
        driver.protocol = mm::NetworkSendDriver::kProtoArtNet;
        std::snprintf(driver.receivers, sizeof(driver.receivers), "%s", "127.0.0.1");
        driver.packetGap = 0;   // the burst from the tick, no task to wait for
        driver.channelsPerUniverse = perUniverse;
        driver.setSourceBuffer(&source);
        driver.applyState();
        mm::platform::setTestNowMs(1000);
        driver.tick();
        std::vector<uint16_t> lengths;
        uint8_t buf[1500];
        for (int i = 0; i < 5000 && lengths.size() < 2; i++) {
            const int n = rx.recvFrom(buf, sizeof(buf));
            uint16_t universe = 0, dataLen = 0;
            const uint8_t* data = nullptr;
            if (n > 0 && mm::parseArtDmxPacket(buf, static_cast<size_t>(n), universe, data, dataLen)) lengths.push_back(dataLen);
            else mm::platform::delayUs(100);
        }
        CHECK(lengths == std::vector<uint16_t>{perUniverse, static_cast<uint16_t>(900 - perUniverse)});
        driver.release();
        rx.close();
        mm::platform::setTestNowMs(0);
    }
}

// E1.31's multicast and Art-Net's broadcast are one stream of universes for the whole window, so the receiver list plays no part.
TEST_CASE("NetworkSendDriver: E1.31 multicast sends the whole window as one stream, whatever the receivers say") {
    mm::Buffer src;
    src.allocate(300, 3);
    mm::NetworkSendDriver d;
    d.defineControls();
    d.setSourceBuffer(&src);
    d.protocol = mm::NetworkSendDriver::kProtoE131;
    d.addressing = 1;
    CHECK(d.mode() == mm::Addressing::Multicast);
    d.prepare();
    REQUIRE(d.destinationCount() == 1);
    CHECK(d.lightsAt(0) == 300);
}

TEST_CASE("NetworkSendDriver: a protocol without the chosen mode falls back to unicast") {
    mm::NetworkSendDriver d;
    d.defineControls();
    d.protocol = mm::NetworkSendDriver::kProtoE131;
    d.addressing = 1;                         // multicast
    d.protocol = mm::NetworkSendDriver::kProtoDdp;                           // DDP has unicast only
    d.rebuildControls();                      // what every control write does
    CHECK(d.addressing == 0);
    CHECK(d.mode() == mm::Addressing::Unicast);
}

namespace {
bool panelAt80(const char* name, uint8_t* ip) {
    if (std::strcmp(name, "panel.local") != 0) return false;
    ip[0] = 192; ip[1] = 168; ip[2] = 1; ip[3] = 80;
    return true;
}
}  // namespace

// A name is looked up off the render thread, so it sends nothing until it resolves while the addresses beside it keep sending.
TEST_CASE("NetworkSendDriver: a named receiver waits for its address while the others send") {
    const mm::NameResolver::LookupForTest resolver(&panelAt80);
    mm::Buffer src;
    src.allocate(300, 3);
    mm::NetworkSendDriver d;
    d.defineControls();
    d.setSourceBuffer(&src);
    std::snprintf(d.receivers, sizeof(d.receivers), "%s", "192.168.1.70, panel.local");
    d.prepare();
    REQUIRE(d.destinationCount() == 2);
    CHECK(d.destinationAt(1)[3] == 0);                          // not resolved yet: skipped
    REQUIRE(d.status() != nullptr);
    CHECK(std::strstr(d.status(), "not resolved") != nullptr);  // and the card says so
    mm::NameResolver::passForTest();
    d.tick1s();
    CHECK(d.destinationAt(1)[3] == 80);
    REQUIRE(d.status() != nullptr);
    CHECK(std::strstr(d.status(), "not resolved") == nullptr);  // the warning clears, and the line reports the sending instead
}

// A light stream never falls back to broadcast on a network that drops multicast; the card says what to do instead.
TEST_CASE("NetworkSendDriver: E1.31 multicast on a network that drops it says to use unicast") {
    mm::Buffer src;
    src.allocate(300, 3);
    mm::NetworkSendDriver d;
    d.defineControls();
    d.setSourceBuffer(&src);
    d.protocol = mm::NetworkSendDriver::kProtoE131;
    d.addressing = 1;
    mm::NetworkPath::current().multicastDropped = true;
    d.prepare();
    const std::string status = d.status() ? d.status() : "";
    mm::NetworkPath::current().multicastDropped = false;
    CHECK(status.find("use unicast") != std::string::npos);
}

namespace {
// A sender of `lights` RGB lights aimed at this receiver over DDP, corrected so the frame is the task's to send.
struct PaceRig {
    mm::Buffer source;
    mm::NetworkSendDriver driver;
    mm::platform::UdpSocket rx;
    PaceRig(mm::nrOfLightsType lights, uint16_t gapUs, uint8_t fps, uint16_t port = mm::DDP_PORT) {
        REQUIRE(source.allocate(lights, 3));
        REQUIRE(rx.open());
        REQUIRE(rx.bind(port));   // a running desktop app holds 4048: don't run it and the tests at once
        driver.ddpPort = port;
        mm::Correction correction;
        mm::rebuildFromPreset(correction, 255, mm::PresetOrder::RGB);
        driver.correctionForTest() = correction;
        driver.protocol = mm::NetworkSendDriver::kProtoDdp;
        std::snprintf(driver.receivers, sizeof(driver.receivers), "%s", "127.0.0.1");
        driver.packetGap = gapUs;
        driver.fps = fps;
        driver.setSourceBuffer(&source);
        driver.applyState();
        mm::platform::setTestNowMs(1000);   // past the fps limiter, which a test starting at process launch is not
    }
    ~PaceRig() { driver.release(); rx.close(); mm::platform::setTestNowMs(0); }
    // The arrival time of each of `count` packets, polling up to about half a second.
    std::vector<uint32_t> arrivals(size_t count) {
        std::vector<uint32_t> at;
        uint8_t buf[1500];
        uint8_t ip[4];
        for (int i = 0; i < 5000 && at.size() < count; i++) {
            if (rx.recvFrom(buf, sizeof(buf), ip) > 0) at.push_back(mm::platform::micros());
            else mm::platform::delayUs(100);
        }
        return at;
    }
    // The DDP sequence byte of each packet over `frames` frames of `perFrame` packets, in arrival order.
    std::vector<uint8_t> ddpSequences(int frames, size_t perFrame) {
        std::vector<uint8_t> seqs;
        uint8_t buf[1500];
        uint8_t ip[4];
        for (int frame = 0; frame < frames; frame++) {
            mm::platform::setTestNowMs(1000 + 100 * (frame + 1));   // past the fps limiter each time
            driver.tick();
            for (int i = 0; i < 5000 && seqs.size() < perFrame * (frame + 1); i++) {
                if (rx.recvFrom(buf, sizeof(buf), ip) > 0) seqs.push_back(buf[1]);
                else mm::platform::delayUs(100);
            }
        }
        return seqs;
    }
};
}  // namespace

// A burst is what a receiver loses, so a packet gap spaces a frame's packets, and a task sends them so the render loop never waits.
TEST_CASE("NetworkSendDriver: a packet gap spaces a frame's packets, sent from a task") {
    PaceRig r(1000, 3000, 20);   // 3000 bytes: three DDP packets, 3 ms apart
    REQUIRE(r.driver.sendsInTask());
    const uint32_t sent = mm::platform::micros();
    r.driver.tick();
    const std::vector<uint32_t> at = r.arrivals(3);
    REQUIRE(at.size() == 3);
    // From the tick to the last arrival, a bound a slow poll only pushes later, where two packets read in one late poll arrive together.
    CHECK(at[2] - sent >= 4000);   // two 3 ms gaps, less scheduling slack
}

// A gap of 0 keeps the burst from the tick, with no task: the choice for a board that cannot spare one.
TEST_CASE("NetworkSendDriver: a packet gap of 0 sends the frame as one burst from the tick") {
    PaceRig r(1000, 0, 20);
    CHECK_FALSE(r.driver.sendsInTask());
    r.driver.tick();
    CHECK(r.arrivals(3).size() == 3);
}

// Issue #237: DDP sends to its own ddp_port, so several senders reach one device's receivers on 4049, 4050 and mix in its layers.
TEST_CASE("NetworkSendDriver: DDP sends to its ddp_port, shown only while the protocol is DDP") {
    mm::NetworkSendDriver d;
    d.defineControls();
    CHECK(mm::isHidden(d, "ddp_port"));    // Art-Net, the default, has its registered port
    d.protocol = mm::NetworkSendDriver::kProtoDdp;
    d.rebuildControls();
    CHECK(mm::isVisible(d, "ddp_port"));

    PaceRig r(10, 0, 50, 4049);   // a receiver on 4049 alone
    r.driver.tick();
    CHECK(r.arrivals(1).size() == 1);
}

// A gap too long for the frame rate is shortened so a frame's packets fit in 80% of its period, leaving the rest for the next.
TEST_CASE("NetworkSendDriver: a long packet gap is shortened so the frame fits its fps period") {
    PaceRig r(1000, 5000, 100);   // 10 ms per frame at 100 fps; three packets plus one destination
    CHECK(r.driver.effectiveGap(3000) == 8000 / 3);
    r.driver.fps = 10;            // 100 ms per frame: the configured gap fits as it is
    CHECK(r.driver.effectiveGap(3000) == 5000);
}

// A render slower than the fps cap would otherwise pack a frame into the cap's short period and go quiet after it: a burst the receiver drops.
TEST_CASE("NetworkSendDriver: a frame is paced across the period the render delivers, or the fps period when the render is faster") {
    using D = mm::NetworkSendDriver;
    CHECK(D::pacingPeriodUs(120, 20833) == 20833);   // a 48 fps render under a 120 cap: its own period
    CHECK(D::pacingPeriodUs(40, 8333) == 25000);     // a 120 fps render under a 40 cap: the cap's
    CHECK(D::pacingPeriodUs(40, 0) == 25000);        // before the first frame: the cap's
}

// A device carried to another network keeps its receivers' addresses; a receiver on none of its networks gets no frames, the card says so, and the check follows the device's own network within a second.
TEST_CASE("NetworkSendDriver: a receiver on no network the device holds gets no frames and the card names it, until the device is on its network") {
    const uint8_t travel[4] = {192, 168, 8, 150}, mask[4] = {255, 255, 255, 0};
    mm::platform::setTestOnLinkNetwork(travel, mask);   // the rig's receiver, 127.0.0.1, is on none of the device's networks
    PaceRig r(1000, 0, 20);
    r.driver.tick();
    CHECK(r.arrivals(1).empty());
    r.driver.tick1s();
    REQUIRE(r.driver.status() != nullptr);
    CHECK(std::string(r.driver.status()) == "127.0.0.1 not on this network: skipped");
    const uint8_t loopback[4] = {127, 0, 0, 1}, mask8[4] = {255, 0, 0, 0};
    mm::platform::setTestOnLinkNetwork(loopback, mask8);   // now on the receiver's network
    r.driver.tick1s();
    mm::platform::setTestNowMs(1100);   // past the fps limiter again
    r.driver.tick();
    CHECK(r.arrivals(3).size() == 3);
}

// A skipped receiver is skipped before its packets are built, so it costs the frame no packets and, paced, no slots.
TEST_CASE("NetworkSendDriver: a receiver off this device's networks costs the frame no packets") {
    const uint8_t loopback[4] = {127, 0, 0, 1}, mask8[4] = {255, 0, 0, 0};
    mm::platform::setTestOnLinkNetwork(loopback, mask8);
    PaceRig r(1000, 0, 20);
    r.driver.tick();
    REQUIRE(r.arrivals(1).size() == 1);
    CHECK(r.driver.packetsPerFrameForTest() > 0);
    const uint8_t travel[4] = {192, 168, 8, 150}, mask[4] = {255, 255, 255, 0};
    mm::platform::setTestOnLinkNetwork(travel, mask);
    r.driver.tick1s();   // the second's resolution reads the device's networks again
    mm::platform::setTestNowMs(1100);
    r.driver.tick();
    CHECK(r.driver.packetsPerFrameForTest() == 0);
}

// The card says what went out in the last second, so a rate a receiver reports can be told from the one the driver sends.
TEST_CASE("NetworkSendDriver: the status reports the frames sent last second, their packets and their spacing") {
    {
        PaceRig r(1000, 0, 20);   // 3000 bytes: three DDP packets in a burst from the tick
        r.driver.tick();
        REQUIRE(r.arrivals(3).size() == 3);
        r.driver.tick1s();
        REQUIRE(r.driver.status() != nullptr);
        CHECK(std::string(r.driver.status()) == "1 fps, 3 packets/s, 3 each, a burst");
    }
    {
        PaceRig r(1000, 1000, 20);   // the same three, 1 ms apart from the task
        r.driver.tick();
        REQUIRE(r.arrivals(3).size() == 3);
        mm::platform::delayMs(5);    // the task stores its counts as the frame ends
        r.driver.tick1s();
        REQUIRE(r.driver.status() != nullptr);
        CHECK(std::string(r.driver.status()) == "1 fps, 3 packets/s, 3 each, 1000 us apart");
    }
}

// A receiver counts a gap in the DDP sequence as lost packets, so each packet carries the next number, 1 to 15 and round again.
TEST_CASE("NetworkSendDriver: each DDP packet carries the next sequence number, wrapping from 15 to 1") {
    PaceRig r(3000, 0, 20);   // 9000 bytes: seven DDP packets a frame
    const std::vector<uint8_t> seqs = r.ddpSequences(3, 7);
    REQUIRE(seqs.size() == 21);
    for (size_t i = 0; i < seqs.size(); i++) CHECK(seqs[i] == i % 15 + 1);
}

// A receiver checks the sequence of the packets sent to it, so each destination of a fan-out counts its own, not the next one's after the other receiver's.
TEST_CASE("NetworkSendDriver: each DDP destination carries its own sequence") {
    PaceRig r(1000, 0, 20);   // 3000 bytes split over two receivers: two DDP packets each
    std::snprintf(r.driver.receivers, sizeof(r.driver.receivers), "%s", "127.0.0.1,127.0.0.1");
    r.driver.applyState();
    CHECK(r.ddpSequences(2, 4) == std::vector<uint8_t>{1, 2, 1, 2, 3, 4, 3, 4});
}

// A switched-off driver sends nothing, so its card shows no rate from before.
TEST_CASE("NetworkSendDriver: switching off clears the status") {
    PaceRig r(1000, 0, 20);
    r.driver.tick();
    REQUIRE(r.arrivals(3).size() == 3);
    r.driver.tick1s();
    REQUIRE(r.driver.status() != nullptr);
    r.driver.setEnabled(false);
    r.driver.applyState();
    CHECK(r.driver.status() == nullptr);
}

// A packet waits only for what remains of its slot, so a slow send eats into its own wait rather than adding to it, and a frame that runs late goes back to back.
TEST_CASE("NetworkSendDriver: a packet waits only for what remains until its slot") {
    using D = mm::NetworkSendDriver;
    CHECK(D::slotWait(1000, 3, 200, 1000) == 600);   // on time: the whole way to slot 3
    CHECK(D::slotWait(1000, 3, 200, 1450) == 150);   // the sends took 450 us: only the rest
    CHECK(D::slotWait(1000, 3, 200, 1600) == 0);     // at its slot
    CHECK(D::slotWait(1000, 3, 200, 2500) == 0);     // late: no wait, back to back
    CHECK(D::slotWait(0xFFFFFF00u, 2, 200, 0xFFFFFF80u) == 272);   // across micros() wrapping
}

// A receiver counts a gap in a universe's sequence as lost packets, so E1.31 wraps through 0 and Art-Net skips it, as each standard numbers them.
TEST_CASE("NetworkSendDriver: the universe sequence wraps to 0 in E1.31 and to 1 in Art-Net") {
    using D = mm::NetworkSendDriver;
    CHECK(D::nextSequence(1, D::kProtoE131) == 2);
    CHECK(D::nextSequence(255, D::kProtoE131) == 0);
    CHECK(D::nextSequence(0, D::kProtoE131) == 1);
    CHECK(D::nextSequence(254, D::kProtoArtNet) == 255);
    CHECK(D::nextSequence(255, D::kProtoArtNet) == 1);
}

// The send task reads the corrected buffer while it paces a frame, so a correction that grows the buffer waits the task out and restarts it; the next frame goes out whole, four channels a light.
TEST_CASE("NetworkSendDriver: a correction that grows the buffer under a paced send restarts the task safely") {
    PaceRig r(400, 1000, 20);   // 1200 bytes of RGB: one DDP packet
    REQUIRE(r.driver.sendsInTask());
    r.driver.tick();
    REQUIRE(r.arrivals(1).size() == 1);
    mm::rebuildFromPreset(r.driver.correctionForTest(), 255, mm::PresetOrder::RGBW);
    r.driver.onCorrectionChanged();   // 400 lights at four channels: the buffer reallocates
    CHECK(r.driver.sendsInTask());
    CHECK(r.driver.correctedBuffer().channelsPerLight() == 4);
    mm::platform::setTestNowMs(2000);  // past the fps limiter again
    r.driver.tick();
    uint8_t buf[1500];
    uint8_t ip[4];
    size_t bytes = 0;
    for (int i = 0; i < 5000 && bytes < 1600; i++) {
        const int n = r.rx.recvFrom(buf, sizeof(buf), ip);
        if (n > 0) bytes += static_cast<size_t>(n) - mm::DDP_HEADER_SIZE;
        else mm::platform::delayUs(100);
    }
    CHECK(bytes == 1600);   // 400 lights x 4 channels, all of it
}

// E1.31 has no universe 0, so with universe_start 0 the sender numbers E1.31 from 1, as standard receivers expect, and Art-Net from 0.
TEST_CASE("NetworkSendDriver: E1.31 starts at universe 1 when universe_start is 0, Art-Net at 0") {
    struct Case { uint8_t protocol; uint16_t port; uint16_t first; };
    for (const Case c : {Case{mm::NetworkSendDriver::kProtoE131, mm::E131_PORT, 1}, Case{mm::NetworkSendDriver::kProtoArtNet, mm::ARTNET_PORT, 0}}) {
        CAPTURE(c.protocol);
        mm::Buffer source;
        REQUIRE(source.allocate(300, 3));   // 900 bytes: two universes
        mm::platform::UdpSocket rx;
        REQUIRE(rx.open());
        REQUIRE(rx.bind(c.port));
        mm::NetworkSendDriver driver;
        driver.protocol = c.protocol;
        std::snprintf(driver.receivers, sizeof(driver.receivers), "%s", "127.0.0.1");
        driver.packetGap = 0;   // the burst from the tick, no task to wait for
        driver.setSourceBuffer(&source);
        driver.applyState();
        mm::platform::setTestNowMs(1000);
        driver.tick();
        std::vector<uint16_t> universes;
        uint8_t buf[1500];
        for (int i = 0; i < 5000 && universes.size() < 2; i++) {
            const int n = rx.recvFrom(buf, sizeof(buf));
            uint16_t universe = 0, dataLen = 0;
            const uint8_t* data = nullptr;
            const bool parsed = n > 0 && (c.protocol == mm::NetworkSendDriver::kProtoE131
                                              ? mm::parseE131Packet(buf, static_cast<size_t>(n), universe, data, dataLen)
                                              : mm::parseArtDmxPacket(buf, static_cast<size_t>(n), universe, data, dataLen));
            if (parsed) universes.push_back(universe);
            else mm::platform::delayUs(100);
        }
        CHECK(universes == std::vector<uint16_t>{c.first, static_cast<uint16_t>(c.first + 1)});
        driver.release();
        rx.close();
        mm::platform::setTestNowMs(0);
    }
}

// A receiver applies its own curve, so a sender correcting too darkens the low levels twice; a new Network Send starts linear, beside the RGB profile.
TEST_CASE("a new Network Send starts at the linear curve") {
    mm::NetworkSendDriver d;
    d.defineControls();
    const int i = mm::controlIndex(d, "curve");
    REQUIRE(i >= 0);
    CHECK(*static_cast<const uint8_t*>(d.controls()[static_cast<uint8_t>(i)].ptr) == static_cast<uint8_t>(mm::Correction::Curve::Linear));
}

// The send task spreads a frame over 80% of its period on purpose, so its headroom is the budget the configured gap leaves unused, not how long a send takes.
TEST_CASE("NetworkSendDriver: its headroom is the pacing budget the gap leaves unused, and none once the gap no longer fits") {
    {
        PaceRig rig(300, 15000, 40, 4063);   // 900 bytes: one DDP packet per receiver, two slots, one gap
        rig.driver.tick();
        rig.driver.tick1s();
        CHECK(rig.driver.headroom() == 25);   // 40 fps: a 20 ms budget, 15 ms of it the gap
    }
    PaceRig rig(300, 30000, 40, 4063);    // a rig of its own: the send task reads the gap, so a running one keeps it
    rig.driver.tick();
    rig.driver.tick1s();
    CHECK(rig.driver.headroom() == 0);    // the gap would overrun the budget, so the task squeezes it
}

TEST_CASE("NetworkSendDriver sends the lights its current budget carries and sends the rest black") {
    PaceRig rig(10, 0, 10, 4067);
    rig.driver.setMaxCurrentForTest(16);   // 10 lights idle at 10 mA, which leaves 6: one light at a tenth of 42 mA
    rig.driver.applyState();
    rig.driver.rampBrightness(255);   // the level the container pushes, which the limit caps
    REQUIRE(rig.driver.litLights() == 1);
    REQUIRE(rig.driver.status() != nullptr);
    CHECK(std::strstr(rig.driver.status(), "1 of 10 lights lit") != nullptr);
    std::memset(rig.source.data(), 255, 30);
    mm::platform::setTestNowMs(1200);
    rig.driver.tick();
    uint8_t buf[1500];
    uint8_t ip[4];
    int n = 0;
    for (int i = 0; i < 5000 && n <= 0; i++) {
        n = rig.rx.recvFrom(buf, sizeof(buf), ip);
        if (n <= 0) mm::platform::delayUs(100);
    }
    REQUIRE(n == 10 + 30);   // the DDP header, then every light of the window
    const uint8_t* lights = buf + 10;
    for (int b = 0; b < 3; b++) CHECK(lights[b] == static_cast<int>(255 * mm::DriverBase::kLimitFloor));   // a tenth of full white, rounded down
    for (int b = 3; b < 30; b++) CHECK(lights[b] == 0);
}
