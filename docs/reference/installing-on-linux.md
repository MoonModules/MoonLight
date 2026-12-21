# Running MoonLight on a Linux machine

MoonLight runs as an ordinary Linux application: the same effect pipeline, web UI and network drivers as on a board, with a real CPU behind them. A small always-on machine makes a good installation controller, whether a server, a Raspberry Pi or a NanoPi.

The facts follow; the steps are MoonWalk's. On a machine that is up and on the network, installing is one command, the package's `apt install` or the container's `docker run`: [Install MoonLight](../moonwalk.md#install) with Linux or Docker picked. [Prepare a Linux board](../moonwalk.md#prepare-linux-board), and [keep MoonLight running](../moonwalk.md#run-linux-board) on it. When a container exits at once: [Start the container on an overlay root](../moonwalk.md#container-overlay-root).

## The machine

- **Two architectures**, each with a package and the container image: `x86_64` (Intel or AMD, which releases name `amd64` or `x64`) and `aarch64` (arm64 boards: Pi, NanoPi, most SBCs). `uname -m` says which. No 32-bit build is published.
- **The package needs glibc 2.35**: Raspberry Pi OS Bookworm, Debian 12 and 13, Ubuntu 22.04 and later. apt refuses a package for the wrong architecture by name rather than installing something that cannot run. On an older system, build from source or run the container.
- **A Pi 4 or 5 has ample headroom.** A NanoPi R28S has two Gigabit ports, so it can sit between the house network and the lighting network, and 1 GB of RAM, which runs MoonLight comfortably. Which NanoPi to buy: [NanoPi boards](hardware/nanopi-boards.md).
- **The card is a fine home for it.** MoonLight writes to disk only when settings change; the risk is the operating system's own writes.
- **HDMI out** works on any machine whose kernel drives its HDMI port, a Pi, a Rockchip board or an Intel or AMD mini PC, through the kernel's display interface (DRM/KMS). Two conditions: no desktop holds the screen, so a Lite or server install, or a desktop install set to boot to the console (`sudo systemctl set-default multi-user.target`), and the user running MoonLight is in the `video` group, which Raspberry Pi OS's first user already is. The first connected HDMI port is the one shown.

## The service

The package installs MoonLight as `moonlight.service` and starts it, so the machine runs MoonLight from boot on, and the Devices map updates it as it updates a board.

| | |
|---|---|
| **Program** | `/var/lib/moonlight/bin/MoonLight`, copied from `/usr/lib/moonlight/MoonLight` on every install |
| **User** | `moonlight`, an unprivileged system user in the `video` group for HDMI out, the `audio` group for the sound cards and, on a Pi 5, the group that owns `/dev/pio0` for the HUB75 PIO output |
| **Rights** | Writes its own folder alone and holds one capability, `CAP_NET_RAW`, for the raw Ethernet frames a ColorLight card takes |
| **Config** | `/var/lib/moonlight/MoonLight/.config/` |
| **Logs** | `journalctl -u moonlight` |
| **Page** | `http://localhost:8080/`, which the menu entry opens |
| **mDNS** | avahi-daemon announces it as `_http._tcp` and `_wled._tcp` on 8080: a browser lists it under the device name, at the machine's host name, so MoonLightning and the Devices map find it. The package recommends avahi-daemon and libavahi-client3, and the Network card names the reason when either is missing or the daemon is down |

**Updating, as a board updates.** The service owns the folder its program runs from, so it installs a new version of itself through the same routes, Firmware card and map as a board, from the release's `firmware-host-linux-<arch>-v….bin`. It checks the image is a program for this processor and, from the map, against the SHA-256 GitHub publishes for it; it keeps the running program as `MoonLight.prev`, puts the new one in its place and restarts on it in place, the same process systemd started. Its `/api/system` says `update: self`. A package-managed program that updates itself is uncommon on Linux, where the textbook is an APT repository; that needs root to update from the map, and the network-facing service stays unprivileged, so the service owns a copy of the program the package seeds, as Syncthing does.

**Rolling back.** A new program stays pending, marked by `MoonLight.pending`, until it has run a minute. A pending program whose start fails gives way to `MoonLight.prev`, by the service's own `ExecStopPost` hook, run in its sandbox as its user; a confirmed one stays in place through its restarts, and five starts within two minutes stop the service until `sudo systemctl reset-failed moonlight && sudo systemctl start moonlight`. An `apt install` is the administrator's choice: it puts the package's program in place, older or newer, and drops `MoonLight.prev`.

**Audio input.** PipeWire and PulseAudio serve a user's session, which a system service has none of, so the server admits the service over TCP, as it admits a container ([Set up audio input](../moonwalk.md#audio-input)), and a drop-in names it: `sudo systemctl edit moonlight`, then `[Service]` and `Environment=PULSE_SERVER=tcp:127.0.0.1:4713`, then `sudo systemctl restart moonlight`, since a drop-in reaches the process at its next start. A server that starts after MoonLight is found the next time the Audio card's device list is read.

**Running it by hand**, to see its log in a terminal: `sudo systemctl stop moonlight`, then `/usr/lib/moonlight/MoonLight`, which keeps its settings in your own `~/.local/share/MoonLight/`. A workstation that runs it by hand alone keeps the program for this with `sudo systemctl disable --now moonlight`. The Audio card's `cpu` line and the terminal's first audio line name the backend the program holds, PulseAudio, ALSA, or Null where the system's audio libraries are missing. That copy sits in a folder only root writes, so it is updated by hand; the tarball unpacked in a folder of your own updates itself, restarting in its terminal window.

### HUB75 panels over GPIO on a Pi

The Pi 3/4 GPIO output ([Raspberry Pi 3/4](hardware/hub75-panels.md#raspberry-pi-34-pi-gpio)) opens `/dev/mem` and asks for a realtime thread, which the packaged service, unprivileged with one capability, cannot do. A Pi 5 drives panels through its PIO instead and needs no drop-in: the package's install gives the service user the node's group where the node exists then and its group is other than root; for a node that appears later, [Access to the node](hardware/hub75-panels.md#access-to-the-node) has the two commands. A Pi 3 or 4 that drives panels this way takes an opt-in drop-in, `/etc/systemd/system/moonlight.service.d/hub75-gpio.conf`:

```ini
[Service]
CapabilityBoundingSet=CAP_SYS_RAWIO CAP_DAC_OVERRIDE
AmbientCapabilities=CAP_SYS_RAWIO CAP_DAC_OVERRIDE
LimitRTPRIO=99
```

then `sudo systemctl daemon-reload` and `sudo systemctl restart moonlight`. `CAP_SYS_RAWIO` and `CAP_DAC_OVERRIDE` together grant write access to physical memory, which is root-equivalent, so only a machine that drives panels takes the drop-in. `LimitRTPRIO` lets the refresh thread ask for realtime scheduling, and its absence shows as a jitter warning in the status line.

## Docker

**Use `--network host`,** as `docker-compose.yml` does. Host networking is what lets a container find boards and be found by them: mDNS discovery is multicast and Art-Net's broadcast mode is broadcast, and a bridge network stops both. A bridge (`-p 8080:8080`) carries the web UI, and unicast fixture output with the Network card's `routedReceivers` on, since the fixtures sit behind the bridge's gateway. Verified on a NanoPi R28S driving a ColorLight card.

`:latest` follows the rolling prerelease, the same build the installer offers; a version tag such as `:6.0.0` pins one. The release workflow builds each image from the `.deb` that release ships, so the image and the package are the same build.

| | |
|---|---|
| **Config** | `/data/MoonLight/.config/` in the volume (`XDG_DATA_HOME=/data`) |
| **Identity** | `/data/MoonLight/.config/identity`, written on the first run |
| **User** | `nobody`, uid 65534, owner of `/data` |
| **Logs** | standard output, so `docker logs` |
| **mDNS** | the machine's avahi-daemon, through `/run/dbus` mounted read-only, as `docker-compose.yml` does |
| **Updates** | the host's, by Watchtower or Podman's auto-update; the Devices map says so rather than offering an update |
| **Output** | Art-Net UDP 6454, DDP 4048 (set by `ddp_port`), E1.31 5568, all outbound |
| **Capabilities** | [ColorLight panel frames](hardware/panel-cards.md#62-linux-including-raspberry-pi): file capability `cap_net_raw=ep`, with `NET_RAW` in the bounding set |
| **Audio input** | a PulseAudio server: [Set up audio input](../moonwalk.md#audio-input) |
| **HDMI out** | `--device /dev/dri --group-add $(getent group video \| cut -d: -f3)`, the machine's `video` group by number, which the image lacks by name, on a host with no desktop holding the screen |

**Several instances** run side by side: each container has its own ports and writes its own identity, so they are told apart on the network. CPU is the limit rather than memory, about one core each, since the host build renders as fast as it may; cap it with `cpus:` when running a fleet.

## Package or container: which to pick

| | Package (`.deb`) | Docker |
|---|---|---|
| Updates | from the Devices map, by itself | `docker pull` and recreate, or Watchtower |
| Survives a reboot | the service it installs | `--restart unless-stopped` |
| Runs on | Debian family, glibc 2.35+ | any Linux with Docker |
| Disk | the binary plus libraries the system already has | an image carrying its own libraries |
| Isolation | a systemd sandbox: its own user, the system read-only | its own filesystem and process space |
| ffmpeg (video files, HLS, RTSP) | recommended, so `apt install` brings it | none in the image |
| Debugging | logs in the terminal, files on disk | `docker logs`, and no shell inside the image |

**Take the package** on a board you own and administer. It updates itself from the Devices map as a board does, where a container waits for its host to pull a new image; it is also smaller, it starts faster, and its files are where you expect them.

**Take Docker** where you would rather not install anything permanent, where the machine already runs containers, or where the distribution is too old for the package's glibc floor. A container carries its own libraries, so the host's age stops mattering.

## Where else this runs

Docker widens the target from "a Debian-family board" to "anything that runs containers":

- **Raspberry Pi** (3, 4, 5, and Zero 2 W): arm64, so the same image and the same commands as a NanoPi.
- **A NAS**: Synology (Container Manager), QNAP (Container Station), Unraid, TrueNAS. Give it host networking, or mDNS and Art-Net broadcast will not leave the box.
- **A mini PC or home server**: amd64, the largest and least surprising target.
- **A router or firewall appliance** running OpenWrt or OPNsense with Docker: plausible where the device has the RAM, and its root filesystem is likely an overlay.
- **Kubernetes**: one pod, one volume. Multicast needs an L2 CNI rather than the default bridge. ColorLight: [panel cards §6.2](hardware/panel-cards.md#62-linux-including-raspberry-pi).

The realistic limits are architecture and memory, not the kind of device: 64-bit, arm64 or amd64. Memory is rarely the binding constraint: a container rendering a 16x16 grid measures 4.5 MB on a NanoPi. A large installation grows that by its buffers rather than by a fixed overhead.
