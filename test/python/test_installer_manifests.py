"""The web installer's per-release files must all be generatable and self-consistent.

The installer fetches, per release, one ESP Web Tools manifest per *shipping* firmware
(`/install/releases/<tag>/manifest-<firmware>.json`), and each manifest names the `.bin`
parts to flash. Those parts MUST be files the release workflow actually stages onto Pages —
the staging step (`.github/workflows/release.yml`) downloads them with these globs:

    moonlight-*.bin   shared-*.bin

A manifest that references a filename outside those globs points at a file that never reaches
Pages → the installer 404s at fetch-firmware. That exact mismatch (a manifest referencing a
file the deploy didn't stage, or a shipping firmware with no manifest at all) shipped a broken
v2.0.0 installer; this test pins the contract so it can't recur:

  1. every `ships: true` firmware in mooninstaller/firmwares.json generates a valid manifest, and
  2. every part path in every manifest matches one of the staged-file globs above.

Self-contained: it feeds generate_manifest.py a synthetic flasher_args.json for an ESP32 firmware
(the real one only exists after an ESP-IDF build), so it runs in plain CI with no firmware build.
A Teensy firmware's manifest needs no build input: it is the flat image at offset 0.
"""

import fnmatch
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent.parent
FIRMWARES_JSON = ROOT / "mooninstaller" / "firmwares.json"
GENERATE = ROOT / "moondeck" / "build" / "generate_manifest.py"

# The exact globs the deploy's `gh release download` stages onto Pages (release.yml,
# "Stage cumulative release content"). A manifest part must match one of these, or the
# installer fetches a file that isn't there. Keep in lockstep with that step's --pattern list,
# less its `partition-table-*.bin`, which only the releases up to v7.0.0 publish.
STAGED_GLOBS = ["moonlight-*.bin", "shared-*.bin"]
# shared-*.bin covers shared-ota-data.bin plus the MoonBase pair (shared-moonbase-<chip>.bin,
# shared-ota-data-slot0.bin); the same glob appears in release.yml's upload files and the
# Pages self-host download patterns, which is exactly the sync this test guards.

# A minimal but realistic IDF flasher_args.json — the four files every MoonLight build emits.
# generate_manifest.py maps these to the bundle names (moonlight-<F>-v<ver>.bin and its -bootloader and -partition-table parts).
FLASHER_ARGS = {
    "flash_files": {
        "0x1000": "bootloader/bootloader.bin",
        "0x8000": "partition_table/partition-table.bin",
        "0xe000": "ota_data_initial.bin",
        "0x10000": "MoonLight.bin",
    },
}

VERSION = "9.9.9"  # arbitrary; the test asserts the version flows into the filenames


def _rows():
    return json.loads(FIRMWARES_JSON.read_text(encoding="utf-8"))["firmwares"]


def _shipping_firmwares():
    # encoding='utf-8' — the JSON carries a fs/documentation-note character
    # (byte 0x8f is part of a UTF-8 multi-byte sequence for a non-ASCII glyph
    # in one of the comment fields) and Windows Python 3.14 defaults read_text
    # to cp1252, which fails with UnicodeDecodeError. Same class of Windows-
    # only encoding bug as verify_version's stdout crash.
    # A host row is a download, not a flashable image, so it has no manifest.
    return [f["name"] for f in _rows() if f.get("ships") and f["platform"] != "host"]


def _platform(firmware):
    return next(f["platform"] for f in _rows() if f["name"] == firmware)


def _generate(firmware, tmp_path, release_url="."):
    """Run generate_manifest.py for one firmware with a synthetic flasher_args; return the manifest."""
    args = []
    if _platform(firmware) == "esp32":
        flasher = tmp_path / f"flasher-{firmware}.json"
        flasher.write_text(json.dumps(FLASHER_ARGS))
        args = ["--flasher-args", str(flasher)]
    out = tmp_path / f"manifest-{firmware}.json"
    res = subprocess.run(
        [sys.executable, str(GENERATE),
         "--firmware", firmware,
         "--version", VERSION,
         "--release-url", release_url,  # "." gives relative paths, as the Pages installer needs
         *args,
         "--out", str(out)],
        capture_output=True, text=True,
    )
    assert res.returncode == 0, f"generate_manifest failed for {firmware}: {res.stdout}{res.stderr}"
    assert out.exists(), f"no manifest written for {firmware}"
    return json.loads(out.read_text(encoding="utf-8"))


def test_every_shipping_firmware_has_a_manifest_with_parts(tmp_path):
    firmwares = _shipping_firmwares()
    assert firmwares, "no shipping firmwares in firmwares.json — installer would have nothing to flash"
    for fw in firmwares:
        manifest = _generate(fw, tmp_path)
        assert manifest.get("builds"), f"{fw}: manifest has no builds[]"
        build = manifest["builds"][0]
        assert build.get("chipFamily"), f"{fw}: build missing chipFamily"
        assert build.get("parts"), f"{fw}: build has no parts[] (nothing to flash)"


def test_manifest_parts_match_staged_file_globs(tmp_path):
    """Every part the installer would fetch must be a file the release workflow stages on Pages."""
    for fw in _shipping_firmwares():
        manifest = _generate(fw, tmp_path)
        for part in manifest["builds"][0]["parts"]:
            # relative manifest → path is "./<filename>" (or "<filename>"); take the basename
            name = part["path"].rsplit("/", 1)[-1]
            assert any(fnmatch.fnmatch(name, g) for g in STAGED_GLOBS), (
                f"{fw}: manifest references '{name}', which matches none of the staged globs "
                f"{STAGED_GLOBS} — the installer would 404 fetching it. Either the deploy's "
                f"download patterns or generate_manifest.py's output drifted."
            )


def test_the_pages_staging_makes_every_release_asset_url_relative(tmp_path):
    """A release uploads manifests with absolute github.com URLs, which a browser cannot fetch (no CORS),
    so the deploy rewrites them before Pages serves them. Every URL the installer fetches is rewritten:
    the parts and each layout's bootloader and table, which replace the parts on a measured flash size.
    Runs the deploy's own jq expression, read from release.yml, on a manifest generated as the release does."""
    jq = shutil.which("jq")
    assert jq, "jq is needed to run the deploy's manifest rewrite"
    workflow = (ROOT / ".github" / "workflows" / "release.yml").read_text(encoding="utf-8")
    rewrite = re.search(r"jq '(walk\(.+\))' \"\$M\"", workflow)
    assert rewrite, "release.yml's manifest rewrite (jq 'walk(...)' \"$M\") not found"
    release_url = "https://github.com/MoonModules/MoonLight/releases/download/latest"
    for fw in _shipping_firmwares():
        manifest = _generate(fw, tmp_path, release_url)
        staged = json.loads(subprocess.run([jq, rewrite.group(1)], input=json.dumps(manifest),
                                           capture_output=True, text=True, check=True).stdout)
        build = staged["builds"][0]
        urls = [p["path"] for p in build["parts"]]
        urls += [layout[k] for layout in build.get("layouts", []) for k in ("bootloader", "partitionTable") if layout.get(k)]
        assert all(u.startswith("./") and "/" not in u[2:] for u in urls), f"{fw}: not relative after staging: {urls}"


def test_app_and_bootloader_carry_the_version(tmp_path):
    """The per-firmware app + bootloader filenames must embed the firmware key and version, so a
    release dir's files line up with the manifest the same dir serves (the v<ver> stamp is what
    differs per release)."""
    fw = next(f for f in _shipping_firmwares() if _platform(f) == "esp32")
    manifest = _generate(fw, tmp_path)
    names = [p["path"].rsplit("/", 1)[-1] for p in manifest["builds"][0]["parts"]]
    assert f"moonlight-{fw}-v{VERSION}.bin" in names, f"{fw}: app part not named for firmware+version: {names}"
    smallest = int(manifest["builds"][0]["layouts"][0]["flashSize"].removesuffix("MB"))
    assert f"moonlight-{fw}-v{VERSION}-bootloader-{smallest}mb.bin" in names, f"{fw}: bootloader part misnamed: {names}"


def test_every_firmware_names_its_own_bootloader_and_table_per_flash_size_with_the_smallest_as_default(tmp_path):
    """Each manifest lists a bootloader and a table per flash size the firmware installs into, for the installer to pick by the flash it measures; the default parts are the smallest's, which boot on every board the firmware serves. Each firmware names its own, so each install writes the images built beside its own app, the bootloader's size and digest made at build time."""
    for fw in (f for f in _shipping_firmwares() if _platform(f) == "esp32"):
        build = _generate(fw, tmp_path)["builds"][0]
        sizes = [int(layout["flashSize"].removesuffix("MB")) for layout in build["layouts"]]
        assert sizes == sorted(sizes) and sizes, f"{fw}: layouts not listed smallest first: {sizes}"
        named = [layout["partitionTable"].rsplit("/", 1)[-1] for layout in build["layouts"]]
        assert named == [f"moonlight-{fw}-v{VERSION}-partition-table-{size}mb.bin" for size in sizes], named
        default = next(p["path"].rsplit("/", 1)[-1] for p in build["parts"] if p["offset"] == 0x8000)
        assert default == named[0], f"{fw}: default table {default} is not the smallest layout's"
        loaders = [layout["bootloader"].rsplit("/", 1)[-1] for layout in build["layouts"]]
        assert loaders == [f"moonlight-{fw}-v{VERSION}-bootloader-{size}mb.bin" for size in sizes], loaders
        default_loader = build["parts"][0]["path"].rsplit("/", 1)[-1]
        assert default_loader == loaders[0], f"{fw}: default bootloader {default_loader} is not the smallest layout's"


# @covers rule:mooninstaller#one-manifest-a-writer-per-chip-family
def test_a_teensy_manifest_is_its_flat_image_at_offset_zero(tmp_path):
    """The installer's Teensy writer takes one image starting at the flash base, so the manifest names the release's `.bin` at 0 under the Teensy family."""
    teensy = [f for f in _shipping_firmwares() if _platform(f) == "teensy"]
    assert teensy, "no shipping Teensy firmware"
    for fw in teensy:
        build = _generate(fw, tmp_path)["builds"][0]
        assert build["chipFamily"] == "Teensy 4.1"
        assert [(p["path"].rsplit("/", 1)[-1], p["offset"]) for p in build["parts"]] == [(f"moonlight-{fw}-v{VERSION}.bin", 0)]
