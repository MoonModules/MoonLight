# MoonLight as a container: the host firmware, which is the whole system without an ESP32.
#
# The host build is not a simulator. It runs the same effect pipeline, the same web UI and the
# same driver stack as a board, and it drives real fixtures over Art-Net, DDP and E1.31, so a
# container is a complete live installation for anyone whose fixtures are on the network.
#
# It INSTALLS the released .deb rather than building from source, deliberately. The release already
# produces that package; building here would be a second build path to keep working, and the two
# would drift. The image is packaging, not a build.
#
#   docker build -t moonlight .                              # the rolling prerelease (default)
#   docker build --build-arg RELEASE=stable -t moonlight .   # the newest stable release
#   docker build --build-arg RELEASE=v4.0.0 -t moonlight .   # a specific tag
#   docker run --rm -p 8080:8080 -v moonlight:/data moonlight
#
# Then open http://localhost:8080/.
#
# **Network.** Run it with host networking (`--network host`, or an L2 CNI on Kubernetes): the
# container joins the machine's network, so mDNS discovery, Art-Net broadcast and its receivers'
# network work as on the machine. The machine's avahi-daemon announces it over mDNS, through the
# machine's D-Bus socket mounted into the container (docker-compose.yml). A bridge network carries the web UI on 8080 and unicast output
# (Art-Net UDP 6454, DDP 4048, E1.31 5568), whose fixtures sit behind the bridge's gateway, so the
# Network card's `routedReceivers` must be on. Verified on a NanoPi R28S (arm64, Debian 13)
# through `--network host`. On macOS and Windows, Docker
# Desktop runs a Linux VM, and host networking joins the VM rather than the machine's LAN.
#
# **Capabilities.** File capability `cap_net_raw=ep` for ColorLight panel frames (`AF_PACKET`);
# how the runtime grants `NET_RAW`: docs/reference/hardware/panel-cards.md §6.2.
#
# **User.** The program runs as `nobody`, uid 65534, the least privilege it needs: a port above
# 1024, its own /data, and NET_RAW through the file capability. The machine's D-Bus then sees an
# ordinary user: avahi-daemon lets it announce, and systemd treats it as unprivileged. The uid is
# 65534 because nearly every Linux machine has an account for it, and the system bus serves only
# a uid with an account there, which distroless's `nonroot`, 65532, lacks.
#
# **Audio input through PulseAudio.** The image carries libpulse, so a PulseAudio server takes audio
# in from the network, squeezelite or sendspin for instance, and MoonLight listens to it. How to point
# the container at a server, and how that server lets it in: the Set up audio input process (moonwalk/06-advanced.yaml).
# Without a server it runs as before, with no audio input.
#
# **amd64 and arm64.** The release builds a .deb for each, so `docker build` on an arm64 host
# (a Pi, a NanoPi, an Apple-silicon Mac running Docker Desktop) fetches the arm64 package by
# itself: the stage below resolves the asset from the architecture it is building for.

# --- stage 1: fetch the release and unpack it -------------------------------------------------
# A full Debian image, used only to resolve and extract the .deb. None of it reaches the result.
FROM debian:trixie-slim AS fetch

# BuildKit sets TARGETARCH to amd64 or arm64, the same two suffixes the release writes, so the
# asset is selected by the architecture being built rather than hardcoded. A plain `docker build`
# on any host therefore produces an image that runs there.
ARG TARGETARCH

# WHICH release to install, and the default is the ROLLING PRERELEASE, matching what the installer
# page offers rather than the last tagged version: MoonLight ships from `main` continuously, so a
# tagged release can be months behind what a board would be flashed with, and an image that lagged
# the firmware would be the wrong thing to test against.
#
# `latest` here is a real git TAG carrying that rolling build, not GitHub's "latest release" idea.
# `stable` is the special value asking for GitHub's newest NON-prerelease, and anything else is
# taken as a literal tag. The two words genuinely differ, which is why both exist.
ARG RELEASE=latest
ARG REPO=MoonModules/MoonLight

# libcurl4t64 is installed, not merely downloaded: the release binary links it (the one outbound
# HTTPS call), so the image must carry it AND everything it in turn needs. Letting apt resolve that
# is the point: the chain runs deep (TLS, Kerberos, LDAP, SASL, libssh2, compression), and a
# hand-written COPY list would be wrong the first time any of them changed. libpulse0 and
# libavahi-client3 likewise: the audio input and the mDNS responder load them at runtime rather than
# linking them, so ldd on the binary cannot see them and the sweep below asks for them by name.
RUN apt-get update \
 && apt-get install -y --no-install-recommends ca-certificates curl libcurl4t64 libpulse0 libavahi-client3 libcap2-bin \
 && if [ "$RELEASE" = "stable" ]; then \
        api="https://api.github.com/repos/${REPO}/releases/latest"; \
    else \
        api="https://api.github.com/repos/${REPO}/releases/tags/${RELEASE}"; \
    fi \
 && url=$(curl -fsSL "$api" | grep -o "https://[^\"]*_${TARGETARCH}\.deb" | head -1) \
 && test -n "$url" || { echo "no ${TARGETARCH} .deb in release ${RELEASE}" >&2; exit 1; } \
 && curl -fsSL -o /tmp/moonlight.deb "$url" \
 && dpkg-deb -x /tmp/moonlight.deb /rootfs \
 # The program wherever the release's package keeps it, found rather than named, so every tag builds whatever its layout.
 && program=$(find /rootfs/usr -type f -name MoonLight | head -1) \
 && test -n "$program" \
 && mv "$program" /MoonLight \
 # File capability for panel frames: panel-cards.md §6.2.
 && setcap cap_net_raw=ep /MoonLight \
 && getcap /MoonLight | grep -q 'cap_net_raw=ep' \
 # The package's copyright file. A release from before the file existed has none, and then the image has none.
 && mkdir -p /doc \
 && { cp /rootfs/usr/share/doc/moonlight/copyright /doc/copyright || echo "this release's package has no copyright file"; } \
 # The data folder, empty, for the image to own as its user.
 && mkdir -p /data \
 # Every shared object the binary resolves to, gathered by asking the loader rather than by
 # listing names: ldd walks the whole transitive chain, so this stays correct as that chain moves.
 # The four the distroless base already carries (libc, libstdc++, libm, libgcc_s) are EXCLUDED
 # rather than copied over: the base and this trixie stage are pinned independently, so shipping
 # both would put two glibc builds in one image and let the loader pick by path order.
 && mkdir -p /deps \
 && pulse=$(find /usr/lib -name libpulse.so.0 | head -1) \
 && avahi=$(find /usr/lib -name libavahi-client.so.3 | head -1) \
 && test -n "$pulse" && test -n "$avahi" \
 # Captured first, so a failing ldd, or one naming a library it cannot find, stops the build here.
 && ldd /MoonLight > /tmp/deps \
 && ldd "$pulse" >> /tmp/deps \
 && ldd "$avahi" >> /tmp/deps \
 && ! grep -q "not found" /tmp/deps \
 && echo "libpulse.so.0 => $pulse (0)" >> /tmp/deps \
 && echo "libavahi-client.so.3 => $avahi (0)" >> /tmp/deps \
 && awk '/=> \//{print $3}' /tmp/deps | sort -u | grep -vE '/(libc|libm|libstdc\+\+|libgcc_s)\.so' | xargs -I{} cp -L {} /deps/

# --- stage 2: the image that ships ------------------------------------------------------------
# Distroless: the binary plus the shared libraries it resolves, with no shell and no package
# manager, so the attack surface is the application rather than a distribution.
#
# It used to be four libraries (libstdc++, libm, libgcc_s, libc), all of them in the base. Linking
# libcurl for the one outbound HTTPS call added a chain of its own (TLS, Kerberos, LDAP, compression),
# which is why the fetch stage now collects what the loader actually resolves instead of the image
# relying on the base to happen to carry it.
#
# **debian13.** The release builds both architectures on Ubuntu 22.04, so each binary needs glibc
# 2.35 at most, which the release checks (moondeck/ci/check_glibc_floor.py) before it publishes;
# debian13 carries 2.41. A binary built on a newer system dies at startup with "GLIBC_2.xx not
# found" from libc and libm, as an amd64 package built on `ubuntu-latest` once did here.
# Pinned by digest, not by tag: `cc-debian13` is mutable, so an unpinned base means two
# builds of the same commit can ship different runtimes. Re-pin deliberately when picking
# up base updates (docker buildx imagetools inspect gcr.io/distroless/cc-debian13:latest).
FROM gcr.io/distroless/cc-debian13@sha256:9b615fff20e1a4fad29c2b30562580b212c7dd5e2225236735cca0070ed11c78

COPY --from=fetch /MoonLight /usr/bin/MoonLight
# The libraries the loader resolved in the fetch stage, collected there rather than named here.
# Without this the container starts and dies immediately on "libcurl.so.4: cannot open shared
# object file"; the release runs each image before it publishes one.
COPY --from=fetch /deps/ /usr/lib/
# The package's copyright file travels with the binary.
COPY --from=fetch /doc/ /usr/share/doc/moonlight/

# WHERE THE CONFIG LIVES, and why this line is required rather than a convenience. The host
# build resolves its data directory from the environment (platform_host.cpp, userDataDir): on
# Linux XDG_DATA_HOME first, then HOME/.local/share. A container has NEITHER, and the function then
# returns empty, so without this the app has nowhere defined to write. Setting it explicitly also
# gives the volume one documented path instead of a guess: config lands in /data/MoonLight/.config.
ENV XDG_DATA_HOME=/data
# Owned by the user below, so a new volume starts writable by it.
COPY --from=fetch --chown=65534:65534 /data /data
VOLUME /data

EXPOSE 8080
USER 65534:65534

ENTRYPOINT ["/usr/bin/MoonLight"]
