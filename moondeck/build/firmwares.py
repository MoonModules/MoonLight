#!/usr/bin/env python3
"""The firmware registry: every compiled binary variant, on every platform, as one dict.

Each platform's build script owns its slice, with that platform's build details beside the shared fields (`chip`, `eth_only`, `ships`, `description`, `installable`); this module joins the slices and tags each row with its `platform`, so the installer list, the release, CI and MoonDeck read one registry rather than a list per platform.
"""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_esp32  # noqa: E402
import build_teensy  # noqa: E402


def _host(label: str, assets: list[str], runs_on: str = "the computer") -> dict:
    """A host build, downloaded rather than flashed. `assets` are the release-asset name patterns (regexes) package_host.py and build_android.py write, the installer's own form first."""
    return {"chip": label.lower().replace(" ", "-"), "label": label, "eth_only": False, "ships": True, "assets": assets,
            "description": f"MoonLight for {label}, downloaded and run on {runs_on}."}


# The host slice: one row per platform the release's host jobs build, package_host.py's and build_android.py's. The name is `host-<chip>`, the key the installer's download list carries.
_HOST = {
    f"host-{spec['chip']}": spec
    for spec in (
        _host("macOS arm64", [r"^MoonLight-macos-arm64-v.+\.dmg$", r"^MoonLight-macos-arm64-v.+\.tar\.gz$"]),
        _host("Windows x64", [r"^MoonLight-windows-x64-v.+-setup\.exe$", r"^MoonLight-windows-x64-v.+\.zip$"]),
        _host("Linux x64", [r"^moonlight_.+_amd64\.deb$", r"^MoonLight-linux-x64-v.+\.tar\.gz$"]),
        _host("Linux arm64", [r"^moonlight_.+_arm64\.deb$", r"^MoonLight-linux-arm64-v.+\.tar\.gz$"]),
        _host("Android arm64", [r"^MoonLight-android-arm64-v.+\.apk$"], "a phone, a tablet or a headset"),
    )
}

# A platform's slice, in the order the installer lists them.
_SLICES = {"esp32": build_esp32.FIRMWARES, "teensy": build_teensy.FIRMWARES, "host": _HOST}

FIRMWARES: dict[str, dict] = {
    name: {**spec, "platform": platform}
    for platform, slice_ in _SLICES.items()
    for name, spec in slice_.items()
}

# Every chip family the installer knows, keyed by a registry row's `chip`: the vocabulary of a manifest's `chipFamily` and a catalog entry's `chip`.
TARGET_TO_FAMILY: dict[str, str] = {**build_esp32.TARGET_TO_FAMILY, **build_teensy.TARGET_TO_FAMILY,
                                    **{spec["chip"]: spec["label"] for spec in _HOST.values()}}


def chip_family(firmware: str) -> str:
    """The chip family a firmware installs onto."""
    return TARGET_TO_FAMILY[FIRMWARES[firmware]["chip"]]


# The host families a catalog entry's `chip` names for a computer: a machine class rather than a silicon family, so one host firmware serves several of them.
HOST_FAMILIES = ["Raspberry Pi", "Linux", "macOS", "Windows", "Android", "Docker"]


# The firmwares an installed device still asks for by an old name (`firmware-<name>-v<version>.bin`, before the firmware plan of 2026-11-21), each with the firmware that serves it now; every other name a device carried then serves itself under that prefix.
# Removed once MoonCloud stats show no device on an old name.
OLD_NAMES = {
    "esp32": "esp32-lite", "esp32-16mb": "esp32", "esp32-pico": "esp32", "esp32-eth": "esp32-ethonly",
    "esp32-wrover": "esp32-rev1-lite", "esp32s3-zero": "esp32s3-qspi-lite", "esp32s3-n8r2": "esp32s3-qspi",
    "esp32s3-n8r8": "esp32s3-opi", "esp32s3-n16r8": "esp32s3-opi", "esp32s3-n32r16": "esp32s3-opi-oflash",
    "esp32p4rev1-eth-wifi": "esp32p4rev1", "esp32p4rev3-eth-wifi": "esp32p4rev3", "esp32p4rev1-eth": "esp32p4rev1", "esp32p4rev3-eth": "esp32p4rev3",
}
