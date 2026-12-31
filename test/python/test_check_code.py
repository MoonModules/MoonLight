"""The code check and the ratchet it shares with docgen and prose."""

import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "moondeck" / "check"))

import check_code  # noqa: E402
import _ratchet  # noqa: E402


def test_a_function_over_both_limits_counts_once_per_rule():
    """One row per rule a function breaks, so the per-rule table says WHICH limit, and a function under both earns nothing."""
    def fn(name, file="src/light/b.h", **k):
        f = {"nloc": 10, "ccn": 2, "params": 2, "file": file, "name": name, "start": 1, "nesting": 1}
        return dict(f, **k)
    funcs = [fn("mm::both", "src/core/a.cpp", nloc=70, ccn=15), fn("mm::branchy", "src/core/a.cpp", ccn=15),
             fn("mm::long", nloc=70), fn("mm::deep", nesting=5), fn("mm::wide", params=8),
             fn("mm::fine", nesting=3, params=7)]
    rows = check_code.findings(funcs)
    assert sorted(r[1] for r in rows) == ["complex function", "complex function", "deeply nested", "long function", "long function", "long parameter list"]
    assert check_code.counts(rows) == {"complex function": 2, "long function": 2, "deeply nested": 1, "long parameter list": 1, "(total)": 6}
    # The KPI and repo health count functions, once each however many limits one breaks.
    assert check_code.functions_over([dict(f, start=i) for i, f in enumerate(funcs)]) == 5


def test_a_large_file_is_a_finding_and_a_vendored_one_is_not(tmp_path, monkeypatch):
    """File length is counted on the files we own; a vendored header is not ours to shrink."""
    monkeypatch.setattr(check_code, "MAX_FILE_LINES", 3)
    rows = check_code.large_files()
    assert all(r[1] == "large file" and r[3] > 3 for r in rows)
    assert any(r[0] == "moondeck/check/check_code.py" for r in rows)
    assert not any(r[0].startswith("src/platform/host/vendor/") or r[0] == "test/doctest.h" for r in rows)
    # The same files feed the clone search, so a scenario's recorded JSON or an installer SVG never moves a code count.
    owned = check_code.owned_files()
    assert owned and not any(f.endswith((".json", ".svg", ".css", ".md")) for f in owned)
    # A file directly under a top folder counts, as `**` does in a shell.
    assert "src/main.cpp" in owned and "moondeck/moondeck.py" in owned and "test/scenario_runner.cpp" in owned


def test_the_counts_the_ratchet_reads_back_are_the_counts_the_run_recorded(tmp_path, monkeypatch):
    """A run records its counts per rule, in total and the duplicated lines, and the ratchet and the commit's account read them back, or the comparison compares nothing."""
    monkeypatch.setattr(check_code, "COUNTS", tmp_path / "code.json")
    rows = [("src/core/a.cpp", "complex function", "mm::x", 12), ("src/core/a.cpp", "long function", "mm::x", 70),
            ("src/light/b.h", "complex function", "mm::y", 11)]
    check_code.record(rows, (3.11, 4321))
    recorded = _ratchet.current_counts(check_code.COUNTS)
    assert recorded == {"complex function": 2, "long function": 1, "(total)": 3, check_code.DUPLICATED: 4321}
    monkeypatch.setattr(_ratchet, "committed", lambda path: (tmp_path / "code.json").read_text() if path == tmp_path / "code.json" else None)
    assert check_code.committed_counts() == recorded


def test_the_ratchet_refuses_a_rise_per_rule_and_in_total_over_the_union():
    """Per rule, so one rule cannot pay for another; in total, so a rule under its own baseline cannot absorb a new finding; over the union, so a rule the baseline never saw starts at zero."""
    base = {"complex function": 4, "long function": 2, "(total)": 6}
    assert _ratchet.risen(base, {"complex function": 4, "long function": 2, "(total)": 6}) == []
    assert _ratchet.risen(base, {"complex function": 2, "long function": 3, "(total)": 5}) == [("long function", 2, 3)]
    assert _ratchet.risen(base, {"complex function": 4, "long function": 2, "big file": 1, "(total)": 7}) == \
        [("(total)", 6, 7), ("big file", 0, 1)]
    assert _ratchet.risen(None, {"complex function": 9, "(total)": 9}) == [], "a first run records rather than refuses"


def test_a_measurement_that_reads_nothing_is_a_failure_not_a_clean_report(tmp_path, monkeypatch):
    """A zero from a tool that read nothing looks like a sweep; lizard over an empty tree must answer None so the run fails loudly."""
    monkeypatch.setattr(check_code, "LIZARD_ROOT", [str(tmp_path)])
    assert check_code.measure() is None


def test_a_clone_counts_under_both_of_its_files_and_names_the_other():
    """Either file's edit clears its row, and the row says where the twin is; the headline carries jscpd's share of duplicated lines."""
    report = {"duplicates": [{"lines": 7, "tokens": 80,
                              "firstFile": {"name": "src/light/effects/A.h", "start": 10, "end": 16},
                              "secondFile": {"name": "src/light/effects/B.h", "start": 40, "end": 46}}],
              "statistics": {"total": {"percentage": 1.18, "duplicatedLines": 14}}}
    rows, duplicated = check_code.clone_rows(report)
    assert duplicated == (1.18, 14)
    assert [(r[0], r[1], r[3]) for r in rows] == [("src/light/effects/A.h", "duplicated block", 7), ("src/light/effects/B.h", "duplicated block", 7)]
    assert rows[0][2] == "lines 10-16, also in src/light/effects/B.h:40"   # the span from start and length, since jscpd's end field is unreliable
    assert rows[1][2] == "lines 40-46, also in src/light/effects/A.h:10"
    assert check_code.clone_rows({"duplicates": []}) == ([], (0.0, 0))


def test_the_clone_check_reads_files_of_any_length(monkeypatch):
    """jscpd skips a file over 1,000 lines unless told otherwise, which left the largest files uncompared (issue #252)."""
    seen = {}
    def run(args, **_kw):
        if args[0] == "npx":
            seen["args"] = args
        return type("Proc", (), {"stdout": "", "stderr": "", "returncode": 0})()
    monkeypatch.setattr(check_code.shutil, "which", lambda _name: "npx")
    monkeypatch.setattr(check_code.subprocess, "run", run)
    check_code.clones()
    args = seen["args"]
    assert int(args[args.index("--max-lines") + 1]) > 100_000
    assert args[args.index("--max-size") + 1].endswith("mb") and int(args[args.index("--max-size") + 1][:-2]) >= 100


def test_a_commit_account_shows_what_it_added_and_what_it_saved():
    """The commit message carries its own account, so a subtraction shows as a saving in the commit that made it."""
    lines = {"src": [120, 340], "test": [60, 0]}
    base = {"complex function": 5, "long function": 3, "(total)": 8}
    now = {"complex function": 3, "long function": 3, "deeply nested": 1, "(total)": 7}
    assert check_code.account_line(lines, base, now, 4321, 4290) == (
        "Commit: src +120/-340 lines | test +60/-0 lines"
        " | code findings 8 -> 7 (complex function -2, deeply nested +1)"
        " | duplicated lines 4321 -> 4290 (-31)")
    # A report this pass did not rewrite says nothing about the code, so it is left out rather than shown as measured; so is duplication without the clone pass.
    assert check_code.account_line({"src": [1, 1], "test": [0, 0]}, base, base, None, None) == (
        "Commit: src +1/-1 lines | test +0/-0 lines")


def test_a_blocking_call_on_the_render_path_is_a_row_per_site(monkeypatch):
    """Each site the compiler finds counts once under its file, a float conversion at formatTo included."""
    import check_nonblocking as nb
    monkeypatch.setattr(nb, "function_effects_enabled", lambda _d: True)
    monkeypatch.setattr(nb, "build_output", lambda _d: "out")
    monkeypatch.setattr(nb, "collect", lambda _out: [{"file": "src/core/a.h", "callee": "mm::platform::millis", "fn": "tick1s"},
                                                     {"file": "src/core/a.h", "callee": "printf", "fn": None}])
    monkeypatch.setattr(nb, "float_conversions_on_the_hot_path", lambda: ["src/light/b.h:42"])
    monkeypatch.setattr(nb.check_clang_tidy, "_host_build_dir", lambda: _ratchet.ROOT)
    monkeypatch.setattr(check_code.Path, "exists", lambda self: True)
    assert check_code.hotpath_rows(check_code.build_warnings()) == [
        ("src/core/a.h", check_code.HOT_PATH, "mm::platform::millis in tick1s", 1),
        ("src/core/a.h", check_code.HOT_PATH, "printf in ?", 1),
        ("src/light/b.h", check_code.HOT_PATH, "a float conversion at formatTo, line 42", 1)]
    # A host whose compiler cannot measure it skips the rule; a build that fails raises, never a clean zero.
    monkeypatch.setattr(nb, "build_output", lambda _d: None)
    with pytest.raises(check_code.BuildMissing):
        check_code.build_warnings()
    monkeypatch.setattr(nb, "function_effects_enabled", lambda _d: False)
    assert check_code.build_warnings() is None


def test_the_platform_boundary_is_counted_where_the_architecture_draws_it():
    """Platform code belongs in src/platform; a comment or another folder crosses nothing."""
    find = lambda rel, text: [(r[1], r[2]) for r in check_code.boundary_findings(rel, text.splitlines())]
    assert find("src/light/a.h", '#include "light/drivers/Drivers.h"') == []
    assert find("src/light/a.h", "#include <esp_timer.h>\n#ifdef ESP_PLATFORM\nif constexpr (platform::hasWiFi) {}") == \
        [(check_code.PLATFORM, "line 1: #include <esp_timer.h>"), (check_code.PLATFORM, "line 2: #ifdef ESP_PLATFORM")]
    assert find("src/platform/esp32/a.cpp", "#include <esp_timer.h>") == []
    # Quoted SDK headers and #elif branches cross the same boundary.
    assert find("src/core/a.cpp", '#include "esp_timer.h"\n#elif defined(ESP_PLATFORM)') == \
        [(check_code.PLATFORM, 'line 1: #include "esp_timer.h"'), (check_code.PLATFORM, "line 2: #elif defined(ESP_PLATFORM)")]
    assert find("test/unit/a.cpp", "#include <esp_timer.h>") == []
    # The real tree: no platform code outside src/platform, which the old gate held at zero.
    assert not [r for r in check_code.boundary_rows() if r[1] == check_code.PLATFORM]


def _fake_builds(monkeypatch):
    """check_nonblocking with every build succeeding and the warning on, and the list of builds it asked for."""
    import check_nonblocking as nb
    import subprocess
    builds = []
    monkeypatch.setattr(nb.subprocess, "run", lambda cmd, **k: builds.append(cmd) or subprocess.CompletedProcess(cmd, 0, stdout="", stderr=""))
    monkeypatch.setattr(nb, "function_effects_enabled", lambda _d: True)
    return nb, builds


def _build_with(tmp_path, diags):
    """A build dir whose compile database names one object per entry in `diags`, each saved finding written when not None."""
    import json
    entries = []
    for i, text in enumerate(diags):
        obj = f"CMakeFiles/t.dir/f{i}.cpp.o"
        entries.append({"directory": str(tmp_path / "sub"), "file": f"f{i}.cpp", "output": obj, "command": "c++"})   # a subdirectory target: output stays relative to the top
        if text is not None:
            (tmp_path / obj).parent.mkdir(parents=True, exist_ok=True)
            (tmp_path / (obj + ".diag")).write_text(text, encoding="utf-8")
    (tmp_path / "compile_commands.json").write_text(json.dumps(entries), encoding="utf-8")


def test_the_tree_is_read_from_every_files_saved_findings_after_an_incremental_build(monkeypatch, tmp_path):
    """A file that did not recompile still speaks through its saved findings, so no clean rebuild is needed."""
    nb, builds = _fake_builds(monkeypatch)
    _build_with(tmp_path, ["a.h:1:2: warning: x [-Wfunction-effects]", ""])
    (tmp_path / "CMakeFiles/t.dir/gone.cpp.o.diag").write_text("stale [-Wfunction-effects]", encoding="utf-8")
    out = nb.build_output(tmp_path)
    assert "a.h:1:2" in out and "stale" not in out   # a source the build dropped leaves nothing behind
    assert builds == [["cmake", "--build", str(tmp_path), "--parallel", str(nb.build_jobs())]]   # incremental only


def test_a_build_from_before_the_launcher_is_rebuilt_clean_once(monkeypatch, tmp_path):
    nb, builds = _fake_builds(monkeypatch)
    _build_with(tmp_path, [None])
    (tmp_path / "CMakeFiles/t.dir").mkdir(parents=True)
    (tmp_path / "CMakeFiles/t.dir/build.make").write_text("diag_launcher.py c++ -c a.cpp", encoding="utf-8")
    assert nb.build_output(tmp_path) is None   # still nothing saved: the build needs reconfiguring, never a silent zero
    assert builds[-1][-1] == "--clean-first" and len(builds) == 2


def test_a_build_running_another_launcher_is_told_to_reconfigure_without_a_clean_rebuild(monkeypatch, tmp_path):
    nb, builds = _fake_builds(monkeypatch)
    _build_with(tmp_path, [None])
    (tmp_path / "CMakeFiles/t.dir").mkdir(parents=True)
    (tmp_path / "CMakeFiles/t.dir/build.make").write_text("ccache c++ -c a.cpp", encoding="utf-8")
    assert nb.build_output(tmp_path) is None
    assert builds == [["cmake", "--build", str(tmp_path), "--parallel", str(nb.build_jobs())]]   # minutes of clean rebuild that could save no finding are skipped


def test_silence_with_the_warning_on_is_a_measured_zero_and_without_it_unmeasured(monkeypatch, tmp_path):
    nb, _ = _fake_builds(monkeypatch)
    _build_with(tmp_path, [""])
    assert nb.build_output(tmp_path) == ""
    monkeypatch.setattr(nb, "function_effects_enabled", lambda _d: False)
    assert nb.build_output(tmp_path) is None


def test_the_launcher_keeps_what_the_compiler_said_beside_the_object(tmp_path):
    sys.path.insert(0, str(ROOT / "moondeck" / "build"))
    import diag_launcher
    obj = tmp_path / "f.cpp.o"
    rc = diag_launcher.main([sys.executable, "-c", "import sys; sys.stderr.write('w: x [-Wfunction-effects]')", "-o", str(obj)])
    assert rc == 0
    assert (tmp_path / "f.cpp.o.diag").read_text() == "w: x [-Wfunction-effects]"
    assert diag_launcher.object_path(["cc", "-c", "a.cpp", "-ob.o"]) == "b.o"
    assert diag_launcher.object_path(["cc", "-E", "a.cpp"]) is None


def test_the_baseline_is_read_from_the_last_commit_and_a_report_never_committed_is_a_first_run():
    assert _ratchet.committed(_ratchet.ROOT / "docs/reference/metrics/repo-health.json")
    assert _ratchet.committed(_ratchet.ROOT / "docs/reference/metrics/no-such-report.md") is None
    assert _ratchet.committed_counts(_ratchet.ROOT / "docs/reference/metrics/no-such-report.md") is None


def _tree(tmp_path, monkeypatch, files: dict):
    """A miniature repository the file rules read, in place of the real one."""
    for rel, text in files.items():
        (tmp_path / rel).parent.mkdir(parents=True, exist_ok=True)
        (tmp_path / rel).write_text(text)
    monkeypatch.setattr(check_code, "ROOT", tmp_path)
    monkeypatch.setattr(check_code, "owned_files", lambda: list(files))


def test_a_module_type_named_in_the_ui_is_a_finding_and_a_container_is_not(tmp_path, monkeypatch):
    _tree(tmp_path, monkeypatch, {"src/ui/app.js": "if (m.type === 'NoiseEffect') x('Drivers'); // 'GradientEffect'\n",
                                  "src/core/x.h": "const char* a = \"NoiseEffect\";\n"})
    rows = check_code.ui_type_rows({"NoiseEffect", "GradientEffect", "Drivers"})
    assert rows == [("src/ui/app.js", check_code.UI_TYPE, "line 1: 'NoiseEffect'", 1)]


def test_a_type_named_beyond_its_own_files_spreads_onto_its_header(tmp_path, monkeypatch):
    monkeypatch.setattr(check_code, "MAX_SPREAD", 2)
    files = {"src/light/Foo.h": "class Foo {};\n", "test/unit/unit_Foo.cpp": "Foo f;\n",
             "src/module_types.cpp": "registerType<Foo>(\"Foo\");\n"}
    files.update({f"src/a{i}.h": "Foo* p;\n" for i in range(3)})
    _tree(tmp_path, monkeypatch, files)
    assert check_code.spread_rows({"Foo"}) == [("src/light/Foo.h", check_code.SPREAD, "Foo in 3 files", 3)]
    monkeypatch.setattr(check_code, "MAX_SPREAD", 3)
    assert check_code.spread_rows({"Foo"}) == []


def test_a_large_frame_is_a_row_per_function_and_only_ours_count(tmp_path, monkeypatch):
    _tree(tmp_path, monkeypatch, {"src/core/a.h": "", "src/platform/host/vendor/v.h": ""})
    monkeypatch.setattr(check_code, "owned_files", lambda: ["src/core/a.h"])
    out = "\n".join([
        f"{tmp_path}/src/core/a.h:40:17: warning: stack frame size (1056) exceeds limit (512) in 'bool mm::F::reg<mm::X>(char const*)' [-Wframe-larger-than]",
        f"{tmp_path}/src/core/a.h:40:17: warning: stack frame size (1056) exceeds limit (512) in 'bool mm::F::reg<mm::X>(char const*)' [-Wframe-larger-than]",
        f"{tmp_path}/src/core/a.h:40:17: warning: stack frame size (600) exceeds limit (512) in 'bool mm::F::reg<mm::Y>(char const*)' [-Wframe-larger-than]",
        f"{tmp_path}/src/platform/host/vendor/v.h:9:1: warning: stack frame size (4000) exceeds limit (512) in 'f()' [-Wframe-larger-than]",
        "/Library/SDK/thread.h:9:1: warning: stack frame size (700) exceeds limit (512) in 'g()' [-Wframe-larger-than]"])
    rows = sorted(check_code.stack_rows(out))
    assert rows == [("src/core/a.h", check_code.STACK, "F::reg<mm::X>, line 40", 1056),
                    ("src/core/a.h", check_code.STACK, "F::reg<mm::Y>, line 40", 600)]


def test_a_hand_buffer_in_light_is_a_finding_and_a_factory_or_a_comment_is_not(tmp_path, monkeypatch):
    _tree(tmp_path, monkeypatch, {
        "src/light/a.h": "auto* p = new uint8_t[n];\nbuf = static_cast<T*>(platform::alloc(n));\n// malloc(n) in a comment\n"
                         "reg([]() -> P* { return new Peripheral(); });\nnew (slot) T();\n",
        "src/core/b.h": "auto* p = new uint8_t[n];\n"})
    assert [r[2] for r in check_code.raw_alloc_rows()] == ["line 1: auto* p = new uint8_t[n];",
                                                          "line 2: buf = static_cast<T*>(platform::alloc(n));"]


def test_a_nothrow_array_new_in_light_is_a_hand_buffer_too(tmp_path, monkeypatch):
    _tree(tmp_path, monkeypatch, {"src/light/a.h": "auto* p = new (std::nothrow) uint8_t[n];\nnew (slot) T[n];\n"})
    assert [r[2] for r in check_code.raw_alloc_rows()] == ["line 1: auto* p = new (std::nothrow) uint8_t[n];"]


def test_a_mutable_static_in_core_or_light_is_a_finding_and_a_constant_or_function_is_not(tmp_path, monkeypatch):
    _tree(tmp_path, monkeypatch, {
        "src/core/a.h": "static int counter = 0;\nstatic constexpr int kMax = 4;\nstatic const char* kName = \"x\";\n"
                        "static void helper(int x) {\n    static char buf[16];\n    static_assert(true);\n}\nstatic inline Foo* inst_ = nullptr;\n",
        "src/platform/b.h": "static int counter = 0;\n"})
    assert [r[2] for r in check_code.mutable_static_rows()] == ["line 1: static int counter = 0;", "line 5: static char buf[16];",
                                                               "line 8: static inline Foo* inst_ = nullptr;"]


def test_two_overloads_with_large_frames_stay_two_findings(tmp_path, monkeypatch):
    _tree(tmp_path, monkeypatch, {"src/core/a.h": ""})
    monkeypatch.setattr(check_code, "owned_files", lambda: ["src/core/a.h"])
    out = "\n".join([
        f"{tmp_path}/src/core/a.h:10:1: warning: stack frame size (700) exceeds limit (512) in 'void mm::f(int)' [-Wframe-larger-than]",
        f"{tmp_path}/src/core/a.h:20:1: warning: stack frame size (800) exceeds limit (512) in 'void mm::f(float)' [-Wframe-larger-than]"])
    assert sorted(r[3] for r in check_code.stack_rows(out)) == [700, 800]


def test_a_header_must_guard_with_pragma_once_and_never_say_using_namespace():
    import check_code as c
    assert c.header_findings("src/core/A.h", "#pragma once\nnamespace mm {}\n") == []
    assert [r[1] for r in c.header_findings("src/core/A.h", "#ifndef A_H\n#define A_H\n#endif\n")] == [c.NO_PRAGMA]
    assert [r[1] for r in c.header_findings("src/core/A.h", "#pragma once\nusing namespace mm;\n")] == [c.HEADER_USING]
    assert c.header_findings("src/core/A.cpp", "using namespace mm;\n") == []   # a .cpp may, at file scope


def test_an_include_path_through_dot_or_dot_dot_is_a_finding_so_the_include_root_holds_the_boundaries():
    import check_code as c
    assert [r[1] for r in c.relative_include_findings("src/core/A.h", ['#include "../../light/drivers/Drivers.h"'])] == [c.RELATIVE_INCLUDE]
    assert [r[1] for r in c.relative_include_findings("src/core/A.h", ['#include "core/../light/x.h"', '#include "./B.h"'])] == [c.RELATIVE_INCLUDE] * 2
    assert c.relative_include_findings("src/core/A.h", ['#include "core/util/B.h"', '#include "B.h"', '#include <cstdint>', '// #include "../x.h"']) == []
    assert c.relative_include_findings("test/unit/light/a.cpp", ['#include "../core/x.h"']) == []   # tests are outside src/
    # The real tree: every firmware include is named from src/ or beside its includer.
    assert not [r for r in c.style_rows() if r[1] == c.RELATIVE_INCLUDE]


def test_the_type_double_is_a_finding_in_firmware_and_a_word_in_a_string_or_a_comment_is_not():
    import check_code as c
    assert [r[1] for r in c.double_findings("src/core/A.h", ["double v = 1;\n"])] == [c.FIRMWARE_DOUBLE]
    assert c.double_findings("src/core/A.h", ['const char* s = "a double test"; // a double comment\n']) == []
    assert c.double_findings("src/platform/host/p.cpp", ["double v;\n"]) == []   # the host's own code is not firmware
    assert [r[1] for r in c.double_findings("src/core/A.h", ['const char* u = "http://a"; double v;\n'])] == [c.FIRMWARE_DOUBLE], "a // inside a string is no comment"
    assert c.double_findings("src/core/A.h", ["/* the old\n", "   double here\n", "*/ int v;\n"]) == [], "a block comment is no code, across its lines"
    assert [r[1] for r in c.double_findings("src/core/A.h", ["/* a */ double v;\n"])] == [c.FIRMWARE_DOUBLE], "code after a closed block comment counts"
    assert [r[1] for r in c.double_findings("src/core/A.h", ['/* " */ double value; const char* unit = "mm";\n'])] == [c.FIRMWARE_DOUBLE], "a quote inside a comment opens no string"
    assert c.double_findings("src/core/A.h", ['char q = \'"\'; // a double here is comment\n']) == [], "a quote character literal opens no string"


def test_a_finding_of_a_rule_swept_to_zero_fails_the_check_whatever_the_committed_counts_say():
    double = ("src/core/A.h", check_code.FIRMWARE_DOUBLE, "line 1: double v;", 1)
    complex_fn = ("src/core/B.cpp", "complex function", "f", 12)
    assert check_code.errors_in([double, complex_fn]) == [double]


def test_every_rule_held_as_an_error_is_at_zero_in_the_recorded_counts():
    counts = _ratchet.current_counts(check_code.COUNTS) or {}
    assert {r: counts[r] for r in check_code.ERROR_RULES if counts.get(r)} == {}


def test_every_rule_the_coding_standards_say_check_code_checks_is_a_rule_it_reports():
    import re
    import check_code as c
    text = (Path(__file__).resolve().parents[2] / "docs" / "contributing" / "coding-standards.md").read_text(encoding="utf-8")
    marks = re.findall(r"Checked by `check_code`, rule `([^`]+)`", text)
    assert len(marks) >= 3
    assert [m for m in marks if m not in c.RULES] == []


def test_a_constant_written_as_a_macro_is_a_finding_and_a_macro_the_preprocessor_tests_is_a_flag():
    import check_code as c
    tested = c.tested_names(["#ifdef MM_FLAG\n#endif\n#if defined(OTHER) && X > 1\n#endif\n"])
    assert tested >= {"MM_FLAG", "OTHER", "X"}
    assert [r[1] for r in c.define_findings("src/core/A.h", ["#define MM_CAPTIVE_WIDTH 63\n"], tested)] == [c.DEFINE_CONSTANT]
    assert c.define_findings("src/core/A.h", ["#define MM_FLAG 1\n", "#define MM_SQUARE(x) ((x)*(x))\n"], tested) == []
    assert c.define_findings("src/platform/esp32/p.h", ["#define A 1\n"], tested) == []   # the platform layer owns its flags


def test_dynamic_cast_and_typeid_are_findings_in_firmware_and_a_comment_saying_them_is_not():
    import check_code as c
    assert [r[1] for r in c.rtti_findings("src/core/A.cpp", ["auto* d = dynamic_cast<D*>(b);\n"])] == [c.RTTI]
    assert c.rtti_findings("src/core/A.cpp", ["// absent: no dynamic_cast here\n"]) == []


def test_an_untracked_file_named_with_a_space_is_owned_whole(monkeypatch):
    """git lists names NUL-separated, so `New Device.h` is one file and not two fragments no glob matches."""
    import subprocess
    name = "src/core/New Device.h"
    def fake(cmd, **k):
        if "--others" in cmd:
            assert "-z" in cmd                                    # git lists one name per line and quotes an odd one unless given -z, so the exact lookup would miss
        return subprocess.CompletedProcess(cmd, 0, stdout=(f"{name}\0" if "--others" in cmd else ""), stderr="")
    monkeypatch.setattr(check_code.subprocess, "run", fake)
    monkeypatch.setattr(check_code, "NAMED", [name])
    monkeypatch.setattr(Path, "exists", lambda self: True)
    assert check_code.owned_files() == [name]


def _files_run(tmp_path, monkeypatch, capsys, files: dict, named: str, funcs):
    """`check_code.py --files <named>` over a miniature repository, lizard answering `funcs`; its exit code and what it printed."""
    _tree(tmp_path, monkeypatch, files)
    monkeypatch.setattr(check_code, "ROOT", tmp_path.resolve())
    monkeypatch.setattr(check_code, "NAMED", [])
    monkeypatch.setattr(check_code, "measure", lambda extra=None, targets=None: funcs)
    monkeypatch.setattr(check_code, "registered_types", lambda: set())
    monkeypatch.setattr(sys, "argv", ["check_code.py", "--files", str(tmp_path / named)])
    code = check_code.main()
    return code, capsys.readouterr()


def test_a_header_written_while_lizard_fails_still_gets_its_file_rules_and_the_exit_says_the_functions_were_not_measured(tmp_path, monkeypatch, capsys):
    code, out = _files_run(tmp_path, monkeypatch, capsys, {"src/core/New.h": "class New {};\n"}, "src/core/New.h", None)
    assert check_code.NO_PRAGMA in out.out and code == 2          # the missing pragma shows; the exit names the incomplete measurement


def test_the_write_time_view_leaves_a_types_whole_tree_spread_to_the_commit_gate(tmp_path, monkeypatch, capsys):
    files = {"src/light/Foo.h": "#pragma once\nclass Foo {};\n", **{f"src/a{i}.h": "#pragma once\nFoo* p;\n" for i in range(check_code.MAX_SPREAD + 1)}}
    monkeypatch.setattr(check_code, "registered_types", lambda: {"Foo"})
    _tree(tmp_path, monkeypatch, files)
    assert check_code.spread_rows({"Foo"})                         # the whole tree shows it
    code, out = _files_run(tmp_path, monkeypatch, capsys, files, "src/light/Foo.h", [])
    assert check_code.SPREAD not in out.out and code == 0


def test_a_per_file_rule_reads_only_the_named_files_while_the_flag_context_reads_them_all(tmp_path, monkeypatch):
    _tree(tmp_path, monkeypatch, {"src/core/a.h": "#pragma once\ndouble x;\n", "src/core/b.h": "#pragma once\ndouble y;\n"})
    monkeypatch.setattr(check_code, "NAMED", ["src/core/a.h"])
    assert [r[0] for r in check_code.style_rows() if r[1] == check_code.FIRMWARE_DOUBLE] == ["src/core/a.h"]
    assert check_code.scoped_files() == ["src/core/a.h"]


def test_lizard_file_names_come_back_with_forward_slashes(tmp_path, monkeypatch):
    import subprocess
    row = "5,1,20,8,6,f@1-6@src\\core\\New.cpp,src\\core\\New.cpp,f,f(),1,6,1\n"
    monkeypatch.setattr(check_code.subprocess, "run", lambda cmd, **k: subprocess.CompletedProcess(cmd, 0, stdout=row, stderr=""))
    assert check_code.measure()[0]["file"] == "src/core/New.cpp"
    assert check_code.findings(check_code.measure())[0][0] == "src/core/New.cpp"   # the `--files` filter keys on this spelling


def test_a_test_object_is_recognized_whether_the_database_records_its_file_absolute_or_relative():
    root = check_code.ROOT
    build = root / "build" / "macos"
    assert check_code._is_test_object({"directory": str(build), "file": str(root / "test" / "unit" / "a.cpp")})
    assert check_code._is_test_object({"directory": str(build), "file": "../../test/unit/a.cpp"})
    assert not check_code._is_test_object({"directory": str(build), "file": "../../src/core/a.cpp"})
    assert not check_code._is_test_object({"directory": str(build), "file": str(root / "src" / "core" / "a.cpp")})


def test_a_file_whose_content_is_unchanged_is_measured_once_and_an_edit_measures_it_again(tmp_path, monkeypatch):
    """Lizard's result per file is kept by the file's content, so a rerun over an unchanged tree reads no file and an edited file alone is read again."""
    monkeypatch.setattr(check_code, "ROOT", tmp_path)
    (tmp_path / "a.h").write_text("int a() { return 1; }\n", encoding="utf-8")
    (tmp_path / "b.h").write_text("int b() { return 2; }\n", encoding="utf-8")
    read = []

    def run(files, extra):
        read.append(list(files))
        return [{"file": f, "name": f[0], "ccn": 1} for f in files]

    cache = tmp_path / "cache.json"
    first = check_code.measure_cached(["a.h", "b.h"], run, cache)
    again = check_code.measure_cached(["a.h", "b.h"], run, cache)
    (tmp_path / "b.h").write_text("int b() { return 3; }\n", encoding="utf-8")
    edited = check_code.measure_cached(["a.h", "b.h"], run, cache)
    assert read == [["a.h", "b.h"], ["b.h"]]
    assert [f["name"] for f in first] == [f["name"] for f in again] == [f["name"] for f in edited] == ["a", "b"]


def test_a_file_edited_while_lizard_reads_it_returns_that_measurement_and_is_read_again(tmp_path, monkeypatch):
    """The run returns what lizard read, and the cache keeps a file only once its content held still while lizard read it, so the next run reads a moved one again."""
    monkeypatch.setattr(check_code, "ROOT", tmp_path)
    (tmp_path / "a.h").write_text("int a() { return 1; }\n", encoding="utf-8")
    read = []

    def run(files, extra):
        read.append(list(files))
        (tmp_path / "a.h").write_text(f"int a() {{ return {len(read) + 1}; }}\n", encoding="utf-8")   # saved while lizard reads it
        return [{"file": f, "name": f"a{len(read)}", "ccn": 1} for f in files]

    cache = tmp_path / "cache.json"
    assert [f["name"] for f in check_code.measure_cached(["a.h"], run, cache)] == ["a1"]
    assert [f["name"] for f in check_code.measure_cached(["a.h"], run, cache)] == ["a2"]
    assert read == [["a.h"], ["a.h"]]


def test_a_failed_lizard_run_is_no_measurement_and_caches_nothing(tmp_path, monkeypatch):
    """A broken run must fail loudly rather than leave an empty result in the cache for the next run to trust."""
    monkeypatch.setattr(check_code, "ROOT", tmp_path)
    (tmp_path / "a.h").write_text("int a();\n", encoding="utf-8")
    cache = tmp_path / "cache.json"
    assert check_code.measure_cached(["a.h"], lambda files, extra: None, cache) is None
    assert not cache.exists()
