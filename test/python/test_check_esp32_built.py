"""The ESP32 freshness check marks a firmware stale when anything it is built from changed, the UI included: the UI reaches the image as a generated header whose own inputs no compiler reads."""

import os
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "moondeck" / "check"))

import check_esp32_built as check  # noqa: E402


def test_the_ui_inputs_are_the_files_the_header_is_bundled_from():
    inputs = check.ui_inputs()
    # A module only the bundle reads, the vendored script and the bundler itself count as much as the page.
    assert {"src/ui/app.js", "src/ui/preview3d.js", "src/ui/index.html", "src/ui/style.css",
            "src/ui/vendor/prism.js", "moondeck/build/bundle_ui.py"} <= inputs
    assert all((ROOT / f).exists() for f in inputs)


def test_a_build_reading_the_ui_header_depends_on_the_ui_files():
    deps = check.with_ui({"src/main.cpp", "src/ui/ui_embedded.h"})
    assert "src/ui/app.js" in deps


def test_the_sources_a_firmware_reads_include_the_ui_files_its_header_embeds(tmp_path, monkeypatch):
    build = tmp_path / "build" / "esp32-x"
    build.mkdir(parents=True)
    (build / ".ninja_deps").write_bytes(b"")
    ninja = type("Ran", (), {"returncode": 0, "stdout": "output: x.o\n  ../../src/main.cpp\n  ../../src/ui/ui_embedded.h\n"})()
    monkeypatch.setattr(check, "ROOT", tmp_path)
    monkeypatch.setattr(check.subprocess, "run", lambda *a, **k: ninja)
    deps = check.compiled_sources("x")
    assert "src/main.cpp" in deps and "src/ui/app.js" in deps   # app.js is embedded through the header, which ninja lists


def test_a_build_without_the_ui_header_gains_nothing():
    assert check.with_ui({"src/main.cpp"}) == {"src/main.cpp"}


def _configured_build(tmp_path, monkeypatch, firmware="esp32c3"):
    """A build directory whose ninja database lists one compiled file and whose build.ninja names its configure inputs, escapes included."""
    build = tmp_path / "build" / f"esp32-{firmware}"
    build.mkdir(parents=True)
    (build / ".ninja_deps").write_bytes(b"")
    edge = (f"build build.ninja {build}/cmake_install.cmake: RERUN_CMAKE | {tmp_path}/esp32/CMakeLists.txt "
            f"{tmp_path}/esp32/main/idf_component.yml {tmp_path}/esp32/my$ partitions.csv /opt/esp/idf/CMakeLists.txt\n")
    (build / "build.ninja").write_text("rule RERUN_CMAKE\n  command = cmake\n" + edge, encoding="utf-8")
    ninja = type("Ran", (), {"returncode": 0, "stdout": "output: x.o\n  ../../src/main.cpp\n"})()
    monkeypatch.setattr(check, "ROOT", tmp_path)
    monkeypatch.setattr(check.subprocess, "run", lambda *a, **k: ninja)
    return build


def test_a_firmware_depends_on_its_configure_inputs_which_no_compiler_lists(tmp_path, monkeypatch):
    _configured_build(tmp_path, monkeypatch)
    deps = check.compiled_sources("esp32c3")
    # The regeneration edge's repo files, a ninja-escaped space unescaped, each relative to the repo; IDF's own files stay out.
    assert {"esp32/CMakeLists.txt", "esp32/main/idf_component.yml", "esp32/my partitions.csv"} <= deps
    assert not any(d.startswith("/") for d in deps)
    # The firmware's own fragments, which ESP-IDF reads and leaves off that edge, and only its own.
    assert {f"esp32/{f}" for f in check.FIRMWARES["esp32c3"]["fragments"]} <= deps
    assert "esp32/sdkconfig.defaults.esp32p4rev3" not in deps


def test_a_fragment_edited_after_the_build_makes_the_firmware_stale(tmp_path, monkeypatch):
    # A Kconfig change in a chip fragment, whose suffix (.esp32c3) is a chip name, newer than the binary and every compiled file.
    build = _configured_build(tmp_path, monkeypatch)
    fragment = tmp_path / "esp32" / "sdkconfig.defaults.esp32c3"
    fragment.parent.mkdir(parents=True)
    (tmp_path / "src").mkdir()
    (tmp_path / "src" / "main.cpp").write_text("", encoding="utf-8")
    binary = build / check.APP_BIN
    binary.write_bytes(b"")
    fragment.write_text("CONFIG_X=y\n", encoding="utf-8")
    os.utime(binary, (1000, 1000))
    os.utime(tmp_path / "src" / "main.cpp", (900, 900))
    newest, _ = check.newest_source(check.compiled_sources("esp32c3"))
    assert newest == fragment
