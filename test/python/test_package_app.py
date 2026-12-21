# /// script
# dependencies = ["pytest"]
# ///
"""The macOS app bundle's Info.plist: it parses, and it names the reason for each permission macOS asks the user for, so the prompt says why."""

import plistlib
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "moondeck" / "ci"))
import package_host as pd  # noqa: E402


def info_plist(tmp_path, monkeypatch):
    """The Info.plist make_app_bundle writes, built on any machine: no icon and no signing."""
    binary = tmp_path / "MoonLight"
    binary.write_text("program")
    monkeypatch.setattr(pd, "make_icns", lambda dest: None)
    monkeypatch.setattr(pd, "adhoc_sign", lambda path: None)
    app = pd.make_app_bundle(binary, "9.0.0-dev.1", tmp_path)
    return plistlib.loads((app / "Contents" / "Info.plist").read_bytes())


def test_the_local_network_prompt_names_its_reason(tmp_path, monkeypatch):
    assert "network" in info_plist(tmp_path, monkeypatch)["NSLocalNetworkUsageDescription"]


def test_the_microphone_prompt_names_its_reason(tmp_path, monkeypatch):
    assert "Audio" in info_plist(tmp_path, monkeypatch)["NSMicrophoneUsageDescription"]


def test_the_bundle_carries_its_version(tmp_path, monkeypatch):
    assert info_plist(tmp_path, monkeypatch)["CFBundleShortVersionString"] == "9.0.0-dev.1"
