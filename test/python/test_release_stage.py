# /// script
# dependencies = ["pytest"]
# ///
"""release_stage tests: the release pipeline's tag, file names and firmware selection, pinned so a CI step and a local run stage the same release."""

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "moondeck" / "ci"))
import release_stage as rs  # noqa: E402

REGISTRY = {"firmwares": [
    {"name": "esp32", "platform": "esp32", "chip": "esp32", "ships": True},
    {"name": "esp32s3-n16r8", "platform": "esp32", "chip": "esp32s3", "ships": True},
    {"name": "esp32-dev", "platform": "esp32", "chip": "esp32", "ships": False},
    {"name": "teensy41", "platform": "teensy", "chip": "imxrt1062", "ships": True},
    {"name": "host-macos-arm64", "platform": "host", "chip": "macos-arm64", "ships": True},
]}


def test_a_dispatch_input_tag_wins_over_the_ref():
    assert rs.resolve_tag("v7.0.1", "refs/heads/main", "main") == "v7.0.1"


def test_a_push_to_main_releases_as_latest():
    assert rs.resolve_tag("", "refs/heads/main", "main") == "latest"


def test_a_pull_request_builds_as_the_next_latest_never_as_a_stable_version():
    assert rs.resolve_tag("", "refs/pull/250/merge", "250/merge") == "latest"


def test_a_version_tag_push_releases_under_its_own_name():
    assert rs.resolve_tag("", "refs/tags/v7.1.0-rc1", "v7.1.0-rc1") == "v7.1.0-rc1"


def test_a_branch_other_than_main_releases_under_its_ref_name():
    assert rs.resolve_tag("", "refs/heads/next-iteration", "next-iteration") == "next-iteration"


def test_the_esp32_matrix_lists_only_shipping_esp32_firmwares_as_compact_json():
    assert rs.esp32_matrix(REGISTRY) == '[{"firmware":"esp32","chip":"esp32"},{"firmware":"esp32s3-n16r8","chip":"esp32s3"}]'


def test_manifests_cover_every_shipping_firmware_except_host():
    assert rs.shipping(REGISTRY, lambda platform: platform != "host") == ["esp32", "esp32s3-n16r8", "teensy41"]


def test_the_teensy_build_covers_only_shipping_teensy_firmwares():
    assert rs.shipping(REGISTRY, lambda platform: platform == "teensy") == ["teensy41"]


def test_an_esp32_firmware_stages_under_the_release_names():
    assert rs.esp32_stage_plan("esp32", "7.0.0") == [
        ("MoonLight.bin", "moonlight-esp32-v7.0.0.bin"),
        ("bootloader/bootloader-8mb.bin", "moonlight-esp32-v7.0.0-bootloader-8mb.bin"),
        ("partition_table/partition-table-8mb.bin", "moonlight-esp32-v7.0.0-partition-table-8mb.bin"),
        ("bootloader/bootloader-16mb.bin", "moonlight-esp32-v7.0.0-bootloader-16mb.bin"),
        ("partition_table/partition-table-16mb.bin", "moonlight-esp32-v7.0.0-partition-table-16mb.bin"),
        ("ota_data_initial.bin", "shared-ota-data.bin"),
        ("flasher_args.json", "flasher-esp32.json")]


def test_the_pause_rehearsal_migrate_image_never_ships():
    images = [Path("build/migrate-esp32/MoonLight-migrate.bin"), Path("build/migrate-esp32-pause/MoonLight-migrate.bin"),
              Path("build/migrate-esp32s3/MoonLight-migrate.bin")]
    assert [chip for _, chip in rs.migrate_chips(images)] == ["esp32", "esp32s3"]


def test_staging_a_firmware_copies_its_files_and_the_shared_images_once_per_chip(tmp_path, monkeypatch):
    monkeypatch.setattr(rs, "ROOT", tmp_path)
    monkeypatch.setattr(rs, "DIST", tmp_path / "dist")
    build = tmp_path / "build"
    for source, _ in rs.esp32_stage_plan("esp32", "1.0.0"):
        (build / "esp32-esp32" / source).parent.mkdir(parents=True, exist_ok=True)
        (build / "esp32-esp32" / source).write_bytes(source.encode())
    for image in ("moonbase-esp32/MoonLight-moonbase.bin", "migrate-esp32/MoonLight-migrate.bin", "migrate-esp32-pause/MoonLight-migrate.bin"):
        (build / image).parent.mkdir(parents=True)
        (build / image).write_bytes(b"x")
    rs.stage_esp32("esp32", "1.0.0")
    assert sorted(p.name for p in (tmp_path / "dist").iterdir()) == sorted([
        "moonlight-esp32-v1.0.0-bootloader-8mb.bin", "moonlight-esp32-v1.0.0-bootloader-16mb.bin", "moonlight-esp32-v1.0.0-partition-table-8mb.bin",
        "moonlight-esp32-v1.0.0-partition-table-16mb.bin", "moonlight-esp32-v1.0.0.bin",
        "flasher-esp32.json", "shared-moonbase-esp32.bin", "shared-migrate-esp32.bin", "shared-ota-data-slot0.bin", "shared-ota-data.bin"])


def test_an_esp32_manifest_takes_its_offsets_from_the_flasher_args_when_the_build_staged_them(tmp_path):
    (tmp_path / "flasher-esp32.json").write_text("{}")
    command = rs.manifest_command("esp32", "7.0.0", "https://x/y", tmp_path)
    assert command[2:] == ["--firmware", "esp32", "--version", "7.0.0", "--release-url", "https://x/y",
                           "--flasher-args", str(tmp_path / "flasher-esp32.json"), "--out", str(tmp_path / "manifest-esp32.json")]


def test_a_teensy_manifest_is_the_flat_image_without_flasher_args(tmp_path):
    assert "--flasher-args" not in rs.manifest_command("teensy41", "7.0.0", "https://x/y", tmp_path)


def test_the_image_path_is_lowercase_because_a_registry_path_must_be():
    assert rs.image_name("MoonModules/MoonLight") == "ghcr.io/moonmodules/moonlight"


def test_a_step_output_is_appended_to_the_github_output_file(tmp_path, monkeypatch, capsys):
    out = tmp_path / "out"
    monkeypatch.setenv("GITHUB_OUTPUT", str(out))
    rs.emit("tag", "latest")
    assert out.read_text() == "tag=latest\n"
    assert capsys.readouterr().out == "tag=latest\n"


def test_a_step_output_prints_alone_outside_github(monkeypatch, capsys):
    monkeypatch.delenv("GITHUB_OUTPUT", raising=False)
    rs.emit("version", "7.0.0")
    assert capsys.readouterr().out == "version=7.0.0\n"


def test_the_teensy_toolchain_cache_key_reads_the_pinned_gcc_version():
    assert rs.gcc_version() == "15.3.rel2"


def test_gathering_moves_every_artifact_file_flat_into_dist(tmp_path, monkeypatch):
    monkeypatch.setattr(rs, "ROOT", tmp_path)
    monkeypatch.setattr(rs, "DIST", tmp_path / "dist")
    for job, name in (("esp32-a", "firmware-a.bin"), ("esp32-b", "shared-ota-data.bin"), ("esp32-a", "shared-ota-data.bin")):
        (tmp_path / "artifacts" / job).mkdir(parents=True, exist_ok=True)
        (tmp_path / "artifacts" / job / name).write_bytes(b"1")
    rs.gather()
    assert sorted(p.name for p in (tmp_path / "dist").iterdir()) == ["firmware-a.bin", "shared-ota-data.bin"]


def test_the_release_dockerfile_selects_its_package_by_target_architecture():
    assert "COPY moonlight_$TARGETARCH.deb" in rs.DOCKERFILE and rs.DOCKERFILE.endswith('ENTRYPOINT ["/usr/bin/MoonLight"]\n')
    assert json.dumps(rs.ARCHITECTURES) == '["amd64", "arm64"]'


def test_every_old_name_an_installed_device_asks_for_gets_the_firmware_that_serves_it_now():
    dist = ["moonlight-esp32-v8.0.0.bin", "moonlight-esp32-lite-v8.0.0.bin", "moonlight-esp32c3-v8.0.0.bin",
            "moonlight-esp32-lite-v8.0.0-bootloader.bin", "moonlight-teensy41-v8.0.0.hex", "moonlight-host-linux-x64-v8.0.0.bin"]
    plan = dict((old, new) for new, old in rs.old_name_plan(dist, "8.0.0"))
    # The old 4 MB `esp32` gets the 4 MB tier: the new full `esp32` shares its name and needs 8 MB.
    assert plan["firmware-esp32-v8.0.0.bin"] == "moonlight-esp32-lite-v8.0.0.bin"
    assert plan["firmware-esp32-16mb-v8.0.0.bin"] == "moonlight-esp32-v8.0.0.bin"
    assert plan["firmware-esp32s3-n16r8-v8.0.0.bin"] == "moonlight-esp32s3-opi-v8.0.0.bin"
    # Every P4 runs the one image of its revision, C6 fitted or not.
    assert plan["firmware-esp32p4rev1-eth-v8.0.0.bin"] == plan["firmware-esp32p4rev1-eth-wifi-v8.0.0.bin"] == "moonlight-esp32p4rev1-v8.0.0.bin"
    # A name the plan kept serves itself under the old prefix, a board's and a host's image and a Teensy's hex alike.
    assert plan["firmware-esp32c3-v8.0.0.bin"] == "moonlight-esp32c3-v8.0.0.bin"
    assert plan["firmware-teensy41-v8.0.0.hex"] == "moonlight-teensy41-v8.0.0.hex"
    assert plan["firmware-host-linux-x64-v8.0.0.bin"] == "moonlight-host-linux-x64-v8.0.0.bin"


def test_every_renamed_firmware_gets_its_successors_manifest_under_the_old_name_so_an_older_firmware_card_lists_it():
    # A v7 Firmware card offers a firmware only when the release holds both firmware-<name>-v<ver>.bin and manifest-<name>.json (2026-12-10, a v7 S3 saw none in dev.321).
    plan = dict((old, new) for new, old in rs.old_name_plan([], "8.0.0"))
    assert plan["manifest-esp32s3-n16r8.json"] == "manifest-esp32s3-opi.json"
    assert all(f"manifest-{old}.json" in plan for old in rs.OLD_NAMES if old not in rs.ESP32_FIRMWARES)


def test_an_old_name_that_still_ships_keeps_its_own_manifest_so_the_web_installer_flashes_that_firmware():
    # esp32 is both v7's name for esp32-lite and a v8 firmware: a copy would put esp32-lite's parts behind the installer's esp32 entry.
    plan = dict((old, new) for new, old in rs.old_name_plan([], "8.0.0"))
    assert "esp32" in rs.ESP32_FIRMWARES and "manifest-esp32.json" not in plan
    assert plan["firmware-esp32-v8.0.0.bin"] == "moonlight-esp32-lite-v8.0.0.bin"


def test_staging_old_names_refuses_to_overwrite_a_file_already_in_dist(tmp_path, monkeypatch):
    monkeypatch.setattr(rs, "DIST", tmp_path)
    (tmp_path / "moonlight-esp32-lite-v8.0.0.bin").write_bytes(b"lite")
    (tmp_path / "firmware-esp32-v8.0.0.bin").write_bytes(b"shipping")
    monkeypatch.setattr(rs, "old_name_plan", lambda names, version: [("moonlight-esp32-lite-v8.0.0.bin", "firmware-esp32-v8.0.0.bin")])
    try:
        rs.stage_old_names("8.0.0")
        refused = False
    except SystemExit:
        refused = True
    assert refused and (tmp_path / "firmware-esp32-v8.0.0.bin").read_bytes() == b"shipping"


def test_a_new_name_and_an_install_part_get_no_old_name_copy():
    dist = ["moonlight-esp32-lite-v8.0.0.bin", "moonlight-esp32-lite-v8.0.0-bootloader.bin"]
    olds = [old for _, old in rs.old_name_plan(dist, "8.0.0")]
    assert "firmware-esp32-lite-v8.0.0.bin" not in olds
    assert not any("bootloader" in o for o in olds)


def test_the_release_dockerfile_grants_the_program_net_raw_as_a_file_capability():
    assert "setcap cap_net_raw=ep" in rs.DOCKERFILE


def test_the_release_image_carries_each_library_the_program_loads_at_runtime_as_the_dockerfile_does():
    root = (ROOT / "Dockerfile").read_text(encoding="utf-8")
    for package, library in (("libpulse0", "libpulse.so.0"), ("libavahi-client3", "libavahi-client.so.3")):
        assert package in root and package in rs.DOCKERFILE
        assert f'echo "{library} => ' in rs.DOCKERFILE   # ldd cannot see a dlopen, so the sweep is told


def test_both_container_recipes_run_the_program_as_nobody_owning_its_data():
    for recipe in ((ROOT / "Dockerfile").read_text(encoding="utf-8"), rs.DOCKERFILE):
        assert "USER 65534:65534" in recipe and "--chown=65534:65534 /data /data" in recipe
