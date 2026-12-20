"""MoonDeck's /api/change: the change as an item of the model, its files, their items and the gates they trigger, per scope.

Git and the gate table are stand-ins, so the tests read no working tree. Run: `uv run moondeck/test/test_tooling.py --python`.
"""

import os
import subprocess
import time
from datetime import datetime

import moondeck
import moonmodel
import run_gates
import walk_status


class Built:
    """MoonModel's card call as a stand-in: the calls it gets, and the exit and error it answers with."""

    def __init__(self, code: int = 0, stderr: str = ""):
        self.calls, self.code, self.stderr = [], code, stderr

    def __call__(self, cmd, **kw):
        self.calls.append(cmd)
        return subprocess.CompletedProcess(cmd, self.code, "", self.stderr)


def built_model(monkeypatch, tmp_path, built_at: float, after: dict | None, build: Built | None = None):
    """A model whose trace started at `built_at`, over a tree in `tmp_path`; a build turns the next read into `after`."""
    graph = {"items": [], "links": [], "built": datetime.fromtimestamp(built_at).isoformat(timespec="seconds")}
    build = build or Built()
    monkeypatch.setattr(moondeck, "ROOT", tmp_path)
    monkeypatch.setattr(moondeck, "model_graph", lambda: after if build.calls and not build.code else graph)
    monkeypatch.setattr(moondeck.subprocess, "run", build)
    return graph, build


def touch(tmp_path, name: str, at: float) -> str:
    (tmp_path / name).write_text("x")
    os.utime(tmp_path / name, (at, at))
    return name


def test_an_unknown_scope_is_refused_by_name_with_the_scopes_it_takes():
    answer = moondeck.change(scope="both")
    assert "error" in answer and all(s in answer["error"] for s in walk_status.SCOPES)


def test_before_the_model_is_built_the_change_still_lists_its_files_and_gates_and_says_it_is_unbuilt(monkeypatch):
    monkeypatch.setattr(moondeck, "current_graph", lambda files: (None, None))
    monkeypatch.setattr(run_gates, "history", lambda: [])
    monkeypatch.setattr(walk_status, "touched", lambda base, now=None, scope="all": ["src/platform/host/host_mdns.h"])
    monkeypatch.setattr(walk_status, "tree_index", lambda: "index-tree")
    judged = []

    def gates(base, change=None, now=None):
        judged.append(now)
        return {"processes": {"commit": [{"id": "commit-code/build-host"}]}}
    monkeypatch.setattr(moondeck, "gates", gates)
    answer = moondeck.change(scope="staged")
    assert answer["built"] is None and answer["scope"] == "staged" and answer["base"] == "HEAD"
    assert answer["gates"] == [{"id": "commit-code/build-host", "seconds": None}]   # untimed
    moondeck.change(scope="all")
    assert judged == ["index-tree", None]   # a staged pass holds against what the commit takes, the others against the working tree


def test_a_changed_file_older_than_the_model_reads_the_model_as_built(monkeypatch, tmp_path):
    graph, build = built_model(monkeypatch, tmp_path, built_at=2000, after={"items": [{"id": "new"}], "links": []})
    assert moondeck.current_graph([touch(tmp_path, "a.h", 1000)]) == (graph, None) and not build.calls


def test_a_changed_file_newer_than_the_model_builds_it_again_by_the_cards_own_call(monkeypatch, tmp_path):
    after = {"items": [{"id": "module:PlaylistModule"}], "links": []}
    _, build = built_model(monkeypatch, tmp_path, built_at=1000, after=after)
    assert moondeck.current_graph([touch(tmp_path, "a.h", 2000)]) == (after, None)
    assert len(build.calls) == 1 and build.calls[0][:2] == ["uv", "run"] and build.calls[0][2].endswith("moonmodel/moonmodel.py")   # a process of its own, the tracer as it is on disk


def test_a_file_dated_ahead_of_the_clock_builds_nothing_so_a_skewed_clock_cannot_rebuild_on_every_read(monkeypatch, tmp_path):
    graph, build = built_model(monkeypatch, tmp_path, built_at=1000, after=None)
    assert moondeck.current_graph([touch(tmp_path, "a.h", time.time() + 3600)]) == (graph, None) and not build.calls


def test_a_model_with_no_trace_start_is_built_again(monkeypatch, tmp_path):
    graph, build = built_model(monkeypatch, tmp_path, built_at=1000, after={"items": [], "links": [], "built": "now"})
    del graph["built"]   # a model built before the trace stamped its start
    moondeck.current_graph([])
    assert len(build.calls) == 1


def test_a_build_that_fails_keeps_the_last_model_and_says_why(monkeypatch, tmp_path):
    graph, _ = built_model(monkeypatch, tmp_path, built_at=1000, after=None, build=Built(1, "Traceback\nyaml.YAMLError: mapping values are not allowed here"))
    assert moondeck.current_graph([touch(tmp_path, "a.h", 2000)]) == (graph, "yaml.YAMLError: mapping values are not allowed here")


def test_the_trace_is_stamped_with_its_start_so_a_file_saved_while_it_reads_is_newer(monkeypatch):
    clock = iter([datetime(2026, 12, 20, 1, 0, 0), datetime(2026, 12, 20, 1, 0, 7)])   # the trace's start, then its end

    class Clock:
        @staticmethod
        def now():
            return next(clock)
    monkeypatch.setattr(moonmodel, "datetime", Clock)
    monkeypatch.setattr(moonmodel, "collect", lambda model: (Clock.now(), {"items": [], "links": []})[1])
    assert moonmodel.trace()["built"] == "2026-12-20T01:00:00"


def test_a_gate_takes_the_time_of_its_last_passing_gate_run_and_an_unrun_gate_keeps_its_card_time(monkeypatch):
    monkeypatch.setattr(run_gates, "history", lambda: [
        {"gates": [{"id": "commit-code/build-host", "result": "PASS", "seconds": 300.0}]},
        {"gates": [{"id": "commit-code/build-host", "result": "PASS", "seconds": 240.0}, {"id": "host-tests/test", "result": "FAIL", "seconds": 9.0}]}])
    assert moondeck.gate_seconds() == {"commit-code/build-host": 240.0}
    monkeypatch.setattr(run_gates, "history", lambda: [[], {"gates": None}, {"gates": [None, {"id": "x", "result": "PASS", "seconds": 2.0}]}])
    assert moondeck.gate_seconds() == {"x": 2.0}   # a record of another shape is passed over
    monkeypatch.setattr(run_gates, "history", lambda: [
        {"gates": [{"id": "commit-code/build-host", "result": "PASS", "seconds": 300.0}]},
        {"gates": [{"id": "commit-code/build-host", "result": "PASS", "seconds": 240.0}]}])
    monkeypatch.setattr(moondeck, "current_graph", lambda files: (None, None))
    monkeypatch.setattr(walk_status, "touched", lambda base, now=None, scope="all": ["src/main.cpp"])
    monkeypatch.setattr(moondeck, "gates", lambda base, change=None, now=None: {"processes": {"commit": [
        {"id": "build-host", "process": "commit-code", "seconds": None}, {"id": "test", "process": "host-tests", "seconds": 61.0}]}})
    assert [g["seconds"] for g in moondeck.change()["gates"]] == [240.0, 61.0]
