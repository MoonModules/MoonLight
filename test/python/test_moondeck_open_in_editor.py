# /// script
# requires-python = ">=3.11"
# dependencies = ["pytest"]
# ///
"""MoonDeck's open-in-editor endpoint: the MoonModel view's file links open the file in VS Code at its line, and only a file of the repository."""

import sys
from pathlib import Path
from urllib.parse import quote

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "moondeck"))

import moondeck  # noqa: E402


def opened(file, line=0, code="/usr/local/bin/code"):
    runs = []
    error = moondeck.open_in_editor(file, line, run=runs.append, which=lambda name: code)
    return error, runs


def test_a_repository_file_opens_in_vs_code_at_its_line():
    assert opened("moondeck/moondeck.py", 12) == (None, [["/usr/local/bin/code", "--goto", f"{(ROOT / 'moondeck/moondeck.py').as_posix()}:12"]])


def test_where_the_path_lacks_code_the_system_opens_vs_codes_url_at_the_line(monkeypatch):
    monkeypatch.setattr(moondeck.sys, "platform", "darwin")
    path = quote((ROOT / "moondeck/moondeck.py").as_posix().lstrip("/"), safe="/:")   # a space in the checkout's path is %20 in the URL
    assert opened("moondeck/moondeck.py", 12, code=None) == (None, [["open", f"vscode://file/{path}:12"]])


def test_a_path_outside_the_repository_or_missing_opens_nothing():
    for file in ["../outside.txt", "/etc/hosts", "no/such/file.py"]:
        error, runs = opened(file)
        assert error and runs == []


def test_a_name_the_filesystem_refuses_is_an_error_not_a_crash():
    error, runs = opened("src/a\0.h")
    assert error and runs == []


def test_a_post_from_another_sites_page_is_refused_and_moondecks_own_passes():
    assert moondeck.same_origin("http://localhost:8420", "localhost:8420")
    assert moondeck.same_origin(None, "localhost:8420")   # curl and scripts name no origin
    assert not moondeck.same_origin("https://example.com", "localhost:8420")
    assert not moondeck.same_origin("null", "localhost:8420")   # a sandboxed page, whose origin is opaque
