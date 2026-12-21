# Home automation

Bring a MoonLight device into your smart home, or have it drive your smart lights: the steps are the [Bring the device into a smart home](../moonwalk.md#smart-home) process, and the reference behind them follows: the MQTT topics, the Homebridge accessory, presets in Home Assistant, the infrastructure setup and troubleshooting. The device uses the [MQTT module](../moonmodules/core/system.md#mqtt) (or, for some hubs, the built-in WLED compatibility). It exposes on/off, brightness, and color; a platform adopts it and drives those from its own app, voice assistant, and automations.

Integration goes **both directions**:

- **Your smart home controlling the device**: a hub such as Home Assistant or Homebridge drives its on/off, brightness and color from the hub's app and automations.
- **The device controlling smart-home lights**: MoonLight drives **Philips Hue** bulbs as effect pixels, so your existing smart bulbs become part of a show.

The process assumes the hub and (where relevant) an MQTT broker are already running. If any of that infrastructure isn't there yet, follow [Set up a smart-home hub](../moonwalk.md#smart-home-hub) for HA-with-Mosquitto and standalone-Homebridge, then come back. The facts behind it are under [Set up the infrastructure](#set-up-the-infrastructure) at the end.

- **[Adopt in Home Assistant](#adopt-in-home-assistant)**: HA discovers the device, or auto-creates the entity from HA's broker. Optionally bridge that entity into Apple Home via HA's HomeKit Bridge.
- **[Adopt in Homebridge](#adopt-in-homebridge)**: standalone Apple-Home-only path when HA isn't wanted: add one `mqttthing` accessory, pair in Home.
- **[Drive Hue lights](#drive-hue-lights)**: point an effect at your Hue bulbs.
- **[Other platforms](#other-platforms)**: Node-RED, openHAB, and other MQTT hubs reach the device through the same topics.

The control surface these integrations drive is documented once: the MQTT controls on the [MQTT module's card](../moonmodules/core/system.md#mqtt), and the topics and accessory config in [The MQTT topics](#the-mqtt-topics) below. The effect list Home Assistant shows is [Presets in Home Assistant](#presets-in-home-assistant).

## Prerequisites

- A MoonLight device on your WiFi/Ethernet. The MQTT paths (HA MQTT discovery, Homebridge) need the [MQTT module](../moonmodules/core/system.md#mqtt), which ships on boards whose catalog entry includes it. The WLED-only HA path needs none: HA reaches the device over its always-present `/json` endpoint.
- The device's **MAC suffix**: the last 6 hex digits of its MAC, its stable MQTT topic id (`MoonLight/<suffix>`), which also identifies it to HA on the WLED path. Read it from the MQTT module's `mqtt_status`, or once the device is talking to the broker, `mosquitto_sub -t 'MoonLight/#'`. The examples below use `563cfe`; substitute yours.
- A running hub, with what each path needs:
  - **HA + Mosquitto broker add-on**: for MQTT auto-discovery (richer state + HomeKit Bridge). [Set up HA + Mosquitto](../moonwalk.md#smart-home-hub).
  - **HA alone (no broker)**: for the WLED-integration path. The same HA install, without the Mosquitto add-on.
  - **Homebridge + a Mosquitto broker**: for the standalone Apple-Home-only path. [Set up standalone Homebridge + Mosquitto](../moonwalk.md#smart-home-hub).

## Adopt in Home Assistant

<img src="../assets/core/ha-integration.png" width="600" alt="MoonLight devices as 💫-marked lights in a Home Assistant dashboard">

HA discovers a MoonLight device automatically over the WLED path, with no broker and nothing to configure, and lists it as a light with color, palette, and brightness. The 💫 in each name marks it as MoonLight among any plain WLED devices. An optional step brings that entity into Apple Home via HA's own HomeKit Bridge: no Homebridge needed. Turn the `haDiscovery` control on only for the MQTT path (broker-only or cross-subnet setups); see [How HA creates the entity](#how-ha-creates-the-entity) below.

The chain:

```
Apple Home ──HAP──▶ HA (HomeKit Bridge) ──MQTT──▶ Mosquitto ◀──MQTT── MoonLight device
                             └── HA app / voice / automations
```

### How HA creates the entity

Nothing to configure: HA discovers the device automatically over the WLED path. Two paths exist; the WLED one is the default and the richer of the two, so a device appears in HA **once** out of the box:

- **WLED integration**, the default and recommended path: HA finds the device over zeroconf and reads its WLED-compatible `/json` API, with **color, palette, brightness and diagnostic sensors** and no broker.
- **MQTT auto-discovery** (opt-in, uses the Mosquitto add-on): turn `haDiscovery` on for a broker-only or cross-subnet setup where zeroconf can't reach HA. The device announces itself on the retained `homeassistant/light/…/config` topic, and HA **auto-creates a light entity** with **on/off and brightness**. The discovery config declares no color. It grays out when the device drops offline. Color/palette control stays on the separate `hsv/set` topic: not the auto-created entity.

**Why is MQTT discovery off by default?** Because the WLED path alone already gives HA a richer light (color, palette, sensors) with zero infrastructure, and running both lists the device **twice** (one WLED entity, one MQTT entity). So WLED is the default and MQTT discovery is opt-in, reserved for what WLED's zeroconf can't do: reach across VLANs/guest nets or a broker-only network, sit next to other MQTT devices (Tasmota, ESPHome, Zigbee2MQTT) under one convention, or push state with retained-across-offline latency. On a flat LAN with only MoonLight devices, WLED alone is the whole story; a segmented network or an existing MQTT estate is where turning `haDiscovery` on earns its slot. The two never announce the same device to the same hub by default, so HA never double-lists it, and toggling `haDiscovery` re-announces or retracts live: an empty retained config removes the MQTT entity, with no reconnect. A device that wants both cards can still have them, deliberately.

The MQTT control surface (topics, HSV → palette mapping, retained state) is in [The MQTT topics](#the-mqtt-topics) below.

**Not this:** do **not** hand-configure HA's generic *MQTT light* against `homeassistant/light/<slug>/…`: that's HA's own discovery topic schema, not a control API. The device answers via the auto-discovery above.

### Apple Home through HA

HA can act as its own HomeKit bridge, so the light reaches Apple Home driven end-to-end through HA: same outcome as the standalone Homebridge recipe, one fewer service to run.

## Adopt in Homebridge

Standalone Apple-Home-only path, for when HA isn't wanted. It assumes Homebridge and a Mosquitto broker are running, usually together on a Pi; a Mac or PC works for a test. [Set up standalone Homebridge + Mosquitto](../moonwalk.md#smart-home-hub) covers installing them. Find the broker's LAN IP with `hostname -I` (Pi/Linux), `ipconfig getifaddr en0` (macOS), or `ipconfig` (Windows). The accessory is in [The Homebridge accessory](#the-homebridge-accessory).

```
Apple Home ──HAP──▶ Homebridge ──MQTT──▶ Mosquitto ◀──MQTT── MoonLight device
```

## Drive Hue lights

The other direction: instead of a hub controlling the device, the **device controls your Philips Hue bulbs**, treating each color bulb as a pixel of an effect. Your existing smart lights join the show, an effect's colors glide across them alongside (or instead of) an LED strip. It is a MoonLight **output driver** rather than a hub integration: the device talks straight to the Hue bridge over its LAN HTTP API, with no broker.

Because Hue is a rate-limited HTTP hub (~10 commands/s), this is **smooth ambient color**, not fast strobing: the driver paces itself to the bridge and lets it fade between colors. Full behavior, controls, and the wire contract are in the driver reference: [Drivers › Hue](../moonmodules/light/drivers.md#hue).

**Recommended layout:** set up a **one-dimensional grid: width 1, height = the number of Hue lights** you want to control. Each pixel of that column maps to one bulb, in order, so a 1×N grid gives exactly N lights with none wasted. 1D effects such as a rainbow or a chase read naturally across the bulbs. Sizing the grid to your bulb count keeps the effect and the driver in step.

The driver lists the bridge's color-capable, reachable bulbs and its rooms. A bulb is driven when it is an "Extended color light" and reachable: a white-only bulb, a plug, or a powered-off light is skipped. For true real-time (fast) Hue, the [Hue Entertainment API](https://developers.meethue.com/develop/hue-entertainment/) (DTLS streaming) is out of scope for this driver, which targets the standard API's ambient-color sweet spot.

## Other platforms

Home Assistant and Homebridge above are the worked examples; other home-automation platforms adopt the same device through the same primitives. The building blocks are shared: the [MQTT control surface](#the-mqtt-topics) (broker + the `on`/`brightness`/`hsv` topics) and, for hubs that speak it, the device's WLED compatibility. So a new integration is a new front-end on top, not new device work.

**Node-RED, openHAB, voice assistants via a hub.** Anything that speaks MQTT drives the device through the [control topics](#the-mqtt-topics), with the same [Mosquitto install](../moonwalk.md#smart-home-hub).

The shared MQTT reference lives once in [The MQTT topics](#the-mqtt-topics).

## The MQTT topics

The topic prefix is `MoonLight/<mac>`, a **stable** identifier (the last 6 hex of the device's MAC), fixed for the device's life. Renaming the device does **not** change its topics, so a hub's config never breaks on a rename (the WLED, Tasmota and Home Assistant convention). The prefix is derived, not a stored control.

For a device whose MAC ends `563cfe`, the device subscribes to the `set` topics. It publishes the `get` topics on connect and on change, so a controller never reads "No Response". It also publishes its friendly `deviceName` on the retained `name` topic, so a hub can show the human name while the topics stay MAC-stable.

| Direction | Topic | Payload |
|---|---|---|
| set → device | `MoonLight/563cfe/on/set` | `true` / `false` |
| device → get | `MoonLight/563cfe/on/get` | `true` / `false` |
| set → device | `MoonLight/563cfe/brightness/set` | `0`–`100` |
| device → get | `MoonLight/563cfe/brightness/get` | `0`–`100` |
| set → device | `MoonLight/563cfe/hsv/set` | `h,s,v` (hue `0`–`359`, sat/val `0`–`100`) |
| device → get | `MoonLight/563cfe/hsv/get` | `h,s,v` |
| device → get | `MoonLight/563cfe/name` | the friendly `deviceName` (retained) |
| device → get | `MoonLight/563cfe/update/state` | `{"installed_version":…,"latest_version":…,"release_url":…,"title":…}` (retained; the Home Assistant update entity) |
| set → device | `MoonLight/563cfe/update/set` | target version string (empty = install latest); triggers an OTA against the matching GitHub release asset |

HomeKit's color wheel knows no palettes, so `hsv/set`'s hue and saturation pick the built-in palette whose color is **nearest**, and the value drives brightness. The color wheel becomes a natural palette selector.

### The Homebridge accessory

With [`homebridge-mqttthing`](https://github.com/arachnetech/homebridge-mqttthing) installed, add a `lightbulb` accessory. Use the device's own MAC suffix in place of `563cfe` (read it from `mqtt_status`, or with `mosquitto_sub -t 'MoonLight/#'`):

```json
{
  "accessory": "mqttthing",
  "type": "lightbulb",
  "name": "MoonLight",
  "url": "mqtt://<broker>:1883",
  "username": "<user>",
  "password": "<pass>",
  "topics": {
    "getOn": "MoonLight/563cfe/on/get",
    "setOn": "MoonLight/563cfe/on/set",
    "getBrightness": "MoonLight/563cfe/brightness/get",
    "setBrightness": "MoonLight/563cfe/brightness/set",
    "getHSV": "MoonLight/563cfe/hsv/get",
    "setHSV": "MoonLight/563cfe/hsv/set"
  },
  "onValue": "true",
  "offValue": "false"
}
```

## Presets in Home Assistant

Looks reach Home Assistant two ways, and only **Effects** presets travel either of them.

- **The WLED integration** (`/presets.json`) is the native path: Home Assistant renders looks in its own preset dropdown, shows which one is applied, and applies one when it is chosen. This is what Home Assistant calls a preset.
- **MQTT discovery** publishes the same looks as the light entity's **effect list**. Home Assistant has no preset concept over MQTT, so they arrive as effects: the same result from the user's side, reached through a different mechanism.

Home Assistant caches the preset list and re-fetches it only when the device's `info.fs.pmt` value changes. The device reports a revision counter there, bumped on every preset save, rename and delete, so two changes inside one second still read as two. A constant there would leave Home Assistant showing the list it read at setup forever; over MQTT the same revision re-announces the effect list mid-session.

Only looks are exposed, on both paths. A `Drivers` or `Layouts` preset rewires pins or geometry, which must not be reachable from something that believes it is choosing a color scheme. The restriction is enforced where a preset is applied, not merely by omitting them from the list. There is no cap on the number of looks: the discovery buffers grow and shrink as presets are added and removed.

Home Assistant's WLED integration connects on **port 80 only**, whatever port the device announces: its host field rejects a port and python-wled under it builds every address on 80. The WLED app drops the announced port when it discovers a device, though an address typed in by hand may carry a port (`host:8080`), which it uses. A computer serves on 8080 and announces that port over mDNS, as DNS-SD ([RFC 6763](https://www.rfc-editor.org/rfc/rfc6763)) carries it, which leaves 80 to the other web servers a computer hosts, such as a reverse proxy. Home Assistant and a device the WLED app discovers reach it with `--port 80`, which on Linux needs root:

```sh
sudo uv run moondeck/run/run_host.py --port 80
```

## Set up the infrastructure

Steps: [Set up a smart-home hub](../moonwalk.md#smart-home-hub).

[Bring the device into a smart home](../moonwalk.md#smart-home) assumes the hub is running, and for an MQTT path the broker too; Home Assistant's default WLED path needs no broker. The recommended path is **Home Assistant + Mosquitto** with the HomeKit bridge included; **standalone Homebridge + Mosquitto** serves Apple Home alone.

- **Home Assistant OS (HAOS) in a VM** is the only image that supports the Add-on Store, where Mosquitto and its friends install with one click. Container and core installs work, but every add-on becomes a separate `docker run`. A Windows host runs it in Hyper-V; other hypervisors and a Raspberry Pi 4 or 5 follow [installation.home-assistant.io](https://www.home-assistant.io/installation/).
- **Wired Ethernet on the host is strongly recommended.** WiFi-bridged VMs tend to disconnect for a few seconds every few minutes when the bridge re-associates; the device on the LAN sees the broker vanish and reconnect on the same cadence, which surfaces as entities flapping to "unavailable" in HA. A wired external switch on Hyper-V (or ProxMox / ESXi) is stable indefinitely.
- **The Mosquitto add-on and the MQTT integration are separate:** the add-on runs the broker, the integration is HA's client to it.
- **Mosquitto 2.x listens only on `localhost` by default.** The device reaches the broker over the LAN, so a standalone broker needs the `listener 1883 0.0.0.0` line the process gives per platform. Confirm the broker sees the device at any point with `mosquitto_sub -t 'MoonLight/#' -v`.
- **A Raspberry Pi is the natural permanent home** for Homebridge, since its services survive a reboot; a Mac or PC fits a throwaway test, and tearing it down leaves no service behind.

### Reach a USB Zigbee coordinator from the VM

Steps: [Reach a USB Zigbee coordinator from a Hyper-V VM](../moonwalk.md#zigbee-over-tcp).

Only relevant with Zigbee devices. **Hyper-V has no USB passthrough**, so a coordinator plugged into the Windows host cannot be handed to the HAOS VM as it can on ProxMox or a bare-metal Pi. The coordinator's serial port goes over the network and Zigbee2MQTT points at that instead of a COM port. The bridge accepts one client at a time and logs the bytes moved in each direction per connection: that log is what makes the failure under [Troubleshooting](#troubleshooting) diagnosable.

Windows powers down an idle USB port by default, and a coordinator between messages looks idle. The device stays enumerated and the COM port stays open, so nothing reports an error; the coordinator just stops answering. Both the power plan and the per-hub checkbox have to be cleared. With Fast Startup on, **Shut down** resumes a saved kernel session rather than cold-booting, so it does not power-cycle a wedged coordinator; **Restart** does.

## Troubleshooting

- **`mqtt_status` stuck on `connecting`**: the device can't reach the broker. The broker address is your computer's LAN IP (`127.0.0.1` is the device itself), the firewall lets `1883` through, and the broker listens on all interfaces: the HA add-on does, and Windows Mosquitto needs the `listener 1883 0.0.0.0` line above.
- **HA entities flap "unavailable" every few minutes**: the VM's network drops, most often because the HA VM sits on a WiFi-bridged NIC that re-associates (see the HA install section). Move it to a wired external switch, which Hyper-V, Proxmox and ESXi all offer, or run HAOS on a wired Pi.
- **Every Zigbee entity is `unavailable` and Zigbee2MQTT will not start**: work down the chain. `binary_sensor.zigbee2mqtt_bridge_connection_state` reading `off` rather than `unavailable` means MQTT and the integration are healthy. On a [network coordinator](../moonwalk.md#zigbee-over-tcp), a bridge log of `to-serial 16 B / from-serial 0 B` means the coordinator hangs: unplug it for ten seconds and plug it back, run `Restart-Service ZigbeeBridge -Force` from an elevated PowerShell, since the bridge holds the handle it opened at startup, then restart the Zigbee2MQTT add-on, which stays stopped after a failed adapter start. Turning off USB selective suspend keeps it from recurring.
- **Devices report briefly after each Zigbee2MQTT restart, then go quiet, and commands fail**: the coordinator loses power once its radio transmits, while it stays enumerated and answers simple queries. Move it to another USB socket or a powered hub before considering a re-flash, then restart the bridge service and the add-on as above. Pairings kept and the mesh reforming on its own show the coordinator was intact.
- **HA created two light entities with the same slug (`light.<slug>_<slug>`)**: a stale MQTT-discovery config is still retained on the broker. Delete the retained topic (`mosquitto_pub -h <broker> -t 'homeassistant/light/MoonLight_<mac6>/config' -r -n`) and let the device republish; HA cleans up the entity within a few seconds.
- **HA WLED integration fails with "Cannot connect", or the entity shows partial state**: HA reads two endpoints, both on the device's HTTP port (default **80** on ESP32, **8080** on host builds), so probe both:

  ```bash
  curl http://<device-ip>/json           # full {state, info, effects, palettes}
  curl http://<device-ip>/presets.json   # `{"0":{}}`: truthy-empty is correct
  ```

  A 404 on `/json`, or a `/json` missing `info.fs`, `state.nl`, `state.udpn` or `state.lor` (HA then reports HTTP 500 on `light.turn_on`), is firmware older than the WLED shim: reflash. A 404 on `/presets.json` with `/json` working keeps the entity "unavailable" while the light responds, and a reflash fixes it too.
- **Homebridge shows "No Response"**: the accessory's topics differ from the device's MAC suffix, or the `url` points at another broker. Confirm the suffix with `mosquitto_sub -t 'MoonLight/#'`, and that the device's `broker` control and the accessory `url` name the same broker.
- **HomeKit color wheel lands on a nearby color.** HomeKit sends a full-precision hue and the device snaps it to the nearest built-in palette, through HA's HomeKit Bridge and standalone Homebridge alike. See the palette note in the [MQTT reference](../moonmodules/core/system.md#mqtt).
