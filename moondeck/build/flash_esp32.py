#!/usr/bin/env python3
"""Flash a built ESP32 firmware to a device.

Reads the app image in ``build/esp32-<firmware>/``. The per-firmware build dir
(written by ``build_esp32.py``) makes "which firmware am I flashing" an
on-disk fact rather than an in-memory marker — switching firmwares is a
``--firmware`` change, not a clean-rebuild.

Prints the artifact size + age before flashing so a stale build (one
from yesterday vs an edit five minutes ago) is visible in the log.
"""

import argparse
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
ESP32_DIR = ROOT / "esp32"

sys.path.insert(0, str(Path(__file__).resolve().parent))
from build_esp32 import FIRMWARES, build_dir_for, APP_BIN
from idf_env import find_idf, idf_env
sys.path.insert(0, str(ROOT / "moondeck"))
import _usb  # noqa: E402


CATALOG = ROOT / "mooninstaller" / "deviceModels.json"
# MoonDeck / CLI flashing defaults FAST: this path is the DIY bench, where the operator
# knows their board and the USB bridge is almost always a modern one that sustains 921600
# (~2x faster). A board with a flaky bridge opts DOWN via its catalog `flashBaud` (e.g. a
# CH340 clone that stalls at 921600). This is the opposite of the web installer, which
# defaults to the safe 460800 because it serves unknown walk-up hardware (see
# install-orchestrator.js) — same catalog, different audience, different default.
DEFAULT_FLASH_BAUD = 921600


def _catalog_flash_baud(firmware: str, device_model: str | None = None) -> int:
    """The flash baud to use, from the deviceModel catalog.

    A deviceModel pins its own baud with a `flashBaud` field — down for a flaky bridge
    (a CH340 clone at 460800) or up/explicit for a verified one (the S31 at 921600).

    Resolution:
      - When the EXACT `device_model` is known (MoonDeck passes the board a map node reports, or the ESP32 tab's pick):
        that entry's `flashBaud` if it sets one, else DEFAULT_FLASH_BAUD. Keying on the
        exact board stops a per-model opt-down leaking to firmware-siblings — the LOLIN's
        460800 must not slow the Dig-Uno, which shares the `esp32` firmware but has a fine
        bridge and no flashBaud of its own (so it gets the fast default, not the LOLIN's).
      - When no device_model is given (a plain --firmware flash): the LOWEST `flashBaud`
        among models sharing this firmware, so an opt-down still protects a board flashed
        without a known model; else DEFAULT_FLASH_BAUD.
    An unreadable catalog always yields DEFAULT_FLASH_BAUD.
    """
    import json
    try:
        catalog = json.loads(CATALOG.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return DEFAULT_FLASH_BAUD
    if device_model:
        for e in catalog:
            if isinstance(e, dict) and e.get("name") == device_model:
                b = e.get("flashBaud")
                return b if isinstance(b, int) else DEFAULT_FLASH_BAUD
        # device_model given but not in the catalog — fall through to firmware/default.
    bauds = {
        e["flashBaud"] for e in catalog
        if isinstance(e, dict) and firmware in (e.get("firmwares") or [])
        and isinstance(e.get("flashBaud"), int)
    }
    return min(bauds) if bauds else DEFAULT_FLASH_BAUD


def _fmt_age(seconds: float) -> str:
    """Compact human-readable age (5s, 12m, 3h, 2d)."""
    s = int(seconds)
    if s < 60:    return f"{s}s"
    if s < 3600:  return f"{s // 60}m"
    if s < 86400: return f"{s // 3600}h"
    return f"{s // 86400}d"


def _bootloader(port: str, py: str, env: dict) -> tuple[str, str]:
    """The port the board answers on in its bootloader, and esptool's report of it there (chip, MAC, flash chip); the ROM is left waiting
    for the write, which a chip serving its own USB port needs, since a second reset there starts its app. A board that left `port` as
    esptool reset it (_usb.moved_port) is asked once more on the port it moved to."""
    def ask(on: str) -> subprocess.CompletedProcess:
        return subprocess.run([py, "-m", "esptool", "--port", on, "--no-stub", "--after", "no-reset", "flash-id"],
                              capture_output=True, text=True, env=env)
    before = set(_usb.list_serial_ports())
    out = ask(port)
    deadline = time.monotonic() + 5   # a bootloader port appears a second or two after the app port goes
    while out.returncode and port not in (now := set(_usb.list_serial_ports())) and time.monotonic() < deadline:
        if moved := _usb.moved_port(port, before, now):
            print(f"==> the board left {port} for {moved} as it entered its bootloader: flashing there")
            port, out = moved, ask(moved)
            break
        time.sleep(0.25)
    return port, out.stdout + out.stderr


def _way_in(report: str) -> str:
    """esptool's `--before` for the commands after `report`: a chip on its own USB-OTG port is joined as it waits, since a second reset
    there starts its app; any other board is reset into its bootloader again, its bridge wiring making that safe. Pure."""
    return "no-reset" if re.search(r"USB mode:\s*USB-OTG", report) else "default-reset"


def _flash_mb(report: str) -> int | None:
    """The board's flash size in MB as esptool read it from the flash chip's ID, or None when the chip reports none. Pure."""
    m = re.search(r"Detected flash size:\s*(\d+)MB", report)
    return int(m.group(1)) if m else None


def layout_for(layouts: list[int], measured: int | None) -> tuple[int | None, str]:
    """The layout size to install for a board measuring `measured` MB among the firmware's `layouts`, and a note for the log: the
    measured size where the firmware has it, else the largest that fits; None when none fits. Unread flash takes the smallest."""
    if measured is None:
        return min(layouts), f"flash size unread: the smallest layout, {min(layouts)} MB"
    if measured in layouts:
        return measured, f"{measured} MB flash: the {measured} MB layout"
    fitting = [s for s in layouts if s <= measured]
    if not fitting:
        return None, f"{measured} MB flash, and this firmware installs into {', '.join(map(str, layouts))} MB: a 4 MB board takes a -lite firmware"
    return max(fitting), f"{measured} MB flash: the largest layout this firmware has, {max(fitting)} MB"


def _moonbase_flash_cmd(build_dir, firmware: str, port: str, baud: int, env: dict, size: int, before: str = "default-reset") -> list[str]:
    """The explicit write list for a MoonBase-layout flash, moonbase_flash_files() is the one
    place that knows the corrected layout (app remapped to ota_0, slot-0 otadata so the fresh
    flash boots the app, MoonBase at factory), here with the `size` MB layout's bootloader and
    table. `before` is esptool's way in: "no-reset" for a bootloader already waiting. idf.py flash cannot be used here: IDF's own
    flash_args stages the app at the factory offset."""
    from build_esp32 import layout_images, moonbase_flash_files
    py = shutil.which("python", path=env.get("PATH", "")) or sys.executable
    try:
        writes = moonbase_flash_files(firmware, build_dir, (size, *layout_images(firmware, size, py, env)))
    except FileNotFoundError as e:
        print(f"MoonBase flash: {e}")
        sys.exit(1)
    chip_m = re.search(r'CONFIG_IDF_TARGET="([^"]+)"', (build_dir / "sdkconfig").read_text())
    if not chip_m:
        print(f"MoonBase flash: no CONFIG_IDF_TARGET in {build_dir / 'sdkconfig'}; rebuild first.")
        sys.exit(1)
    cmd = [py, "-m", "esptool", "--chip", chip_m.group(1), "--port", port, "--baud", str(baud), "--before", before,
           "write-flash"]
    for off, path in writes:
        cmd += [off, str(path)]
    return cmd

def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--port", required=True, help="Serial port")
    parser.add_argument("--firmware", required=True, choices=sorted(FIRMWARES),
                        help="Firmware variant to flash. The build for this "
                             "firmware must exist at build/esp32-<firmware>/ — "
                             "i.e. you must have run Build with the same "
                             "--firmware first.")
    parser.add_argument("--baud", type=int, default=None,
                        help="esptool flash baud rate. When omitted, defaults to 921600 "
                             "(~2x faster — the DIY-bench assumption is a modern bridge), "
                             "unless the deviceModel's catalog 'flashBaud' pins it lower "
                             "for a flaky bridge (a CH340 clone that stalls at 921600 with "
                             "'chip stopped responding'). Pass --baud to override either. "
                             "(The web installer defaults to 460800 instead — it serves "
                             "unknown walk-up hardware.)")
    parser.add_argument("--device-model", dest="device_model", default=None,
                        help="The deviceModel of the board being flashed (MoonDeck passes "
                             "the board its map node reports, or the ESP32 tab's pick). Lets "
                             "the baud resolve by the EXACT board so a per-model flashBaud "
                             "opt-down doesn't leak to firmware-siblings. Optional: omitted "
                             "flashes resolve by firmware then the fast default.")
    parser.add_argument("--flash-size", dest="flash_size", type=int, choices=[4, 8, 16, 32], default=None,
                        help="The board's flash in MB, for a board whose flash chip reports none. "
                             "Omitted, esptool reads it from the flash chip's ID.")
    parser.add_argument("--mac", default=None,
                        help="The MAC of the board meant (MoonDeck passes it when it found the "
                             "port by that MAC). esptool reads the board's MAC before anything "
                             "is written, and the flash stops on another board.")
    args = parser.parse_args()

    # Default fast (921600) for the DIY bench; a deviceModel with a flaky bridge pins its
    # own `flashBaud` in the catalog to slow down. An explicit --baud always wins; else the
    # catalog value (exact deviceModel first, then lowest across firmware-siblings) applies;
    # else the fast default. Data-driven per-board, like the rest of deviceModels.json.
    baud = args.baud if args.baud is not None \
        else _catalog_flash_baud(args.firmware, args.device_model)

    if not ESP32_DIR.exists():
        print(f"ESP32 project directory not found: {ESP32_DIR}")
        sys.exit(1)

    build_dir = build_dir_for(args.firmware)
    image = build_dir / APP_BIN

    if not image.exists():
        print(f"ERROR: no build for {args.firmware!r} at "
              f"{build_dir.relative_to(ROOT)}/.")
        print(f"       Run Build with --firmware {args.firmware} first, then "
              f"Flash again.")
        sys.exit(2)

    size_kb = image.stat().st_size // 1024
    age = _fmt_age(time.time() - image.stat().st_mtime)
    print(f"==> flashing {args.firmware} build ({size_kb} KB, built {age} ago) "
          f"to {args.port}")

    idf_path = find_idf()
    if not idf_path:
        print("ESP-IDF not found. Install it or set IDF_PATH.")
        sys.exit(1)

    env = idf_env(idf_path)
    # The esptool flash baud defaults to 460800; --baud 921600 matches the web installer for ~2x speed, but isn't the
    # default because some USB bridges can't sustain it (see --baud help).
    print(f"==> flash baud: {baud}")
    # `idf.py flash` cannot place a MoonBase layout: with a factory + ota_0 table, IDF stages the
    # application at the FACTORY offset (0x10000), which is MoonBase's slot and too small for it.
    # The parts are placed at explicit offsets instead, the same shape the mooninstaller manifest
    # uses, with each offset read from the built partition table rather than hardcoded.
    # The layout follows the board's flash, measured here, the build carrying its smallest: one app serves every layout it lists.
    py = shutil.which("python", path=env.get("PATH", "")) or sys.executable
    port, report = _bootloader(args.port, py, env)
    before = _way_in(report)

    def release():   # any esptool command ends by restarting the chip, which is how a board the flash stops on leaves its bootloader
        subprocess.run([py, "-m", "esptool", "--port", port, "--before", before, "read-mac"], capture_output=True, env=env)

    if args.mac and (stranger := _stranger(port, args.mac, _usb.parse_esptool_probe(report).get("mac", ""))):
        print(stranger)
        release()
        sys.exit(3)
    size, note = layout_for(FIRMWARES[args.firmware]["layouts"], args.flash_size or _flash_mb(report))
    print(f"==> layout: {note}")
    if size is None:
        release()
        sys.exit(2)
    flash_cmd = _moonbase_flash_cmd(build_dir, args.firmware, port, baud, env, size, before)
    sys.exit(subprocess.run(flash_cmd, cwd=ESP32_DIR, env=env).returncode)


def _stranger(port: str, mac: str, found: str) -> str:
    """Why the flash stops: the board on `port`, whose MAC reads `found`, is not the one with `mac`, or none answers; "" when it is that board."""
    if not found:
        return f"STOP: no board answers on {port}, so its MAC could not be checked against {mac}; nothing was written."
    if not _usb.mac_matches(found, mac):
        return f"STOP: the board on {port} is {found}, not {mac}; nothing was written. Identify it again from its node on the Live tab's map."
    return ""


if __name__ == "__main__":
    main()
