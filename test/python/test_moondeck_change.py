"""MoonDeck's /api/change: the change as an item of the model, its files, their items and the gates they trigger, per scope.

Git and the gate table are stand-ins, so the tests read no working tree. Run: `uv run moondeck/test/test_tooling.py --python`.
"""

import subprocess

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


def built_model(monkeypatch, traced_from: str | None, after: dict | None, build: Built | None = None):
    """A model traced from the tree `traced_from` (none stamped when None); a build turns the next read into `after`."""
    graph = {"items": [], "links": [], "built": "2026-12-20T01:00:00", **({"tree": traced_from} if traced_from else {})}
    build = build or Built()
    monkeypatch.setattr(moondeck, "model_graph", lambda: after if build.calls and not build.code else graph)
    monkeypatch.setattr(moondeck.subprocess, "run", build)
    return graph, build


def test_an_unknown_scope_is_refused_by_name_with_the_scopes_it_takes():
    answer = moondeck.change(scope="both")
    assert "error" in answer and all(s in answer["error"] for s in walk_status.SCOPES)


def test_before_the_model_is_built_the_change_still_lists_its_files_and_gates_and_says_it_is_unbuilt(monkeypatch):
    monkeypatch.setattr(moondeck, "current_graph", lambda tree: (None, None))
    monkeypatch.setattr(run_gates, "history", lambda: [])
    monkeypatch.setattr(walk_status, "touched", lambda base, now=None, scope="all": ["src/platform/host/host_mdns.h"])
    monkeypatch.setattr(walk_status, "tree_index", lambda: "index-tree")
    monkeypatch.setattr(walk_status, "tree_now", lambda: "work-tree")
    judged = []

    def gates(base, change=None, now=None):
        judged.append(now)
        return {"processes": {"commit": [{"id": "commit-code/build-host"}]}}
    monkeypatch.setattr(moondeck, "gates", gates)
    answer = moondeck.change(scope="staged")
    assert answer["built"] is None and answer["scope"] == "staged" and answer["base"] == "HEAD"
    assert answer["gates"] == [{"id": "commit-code/build-host", "seconds": None}]   # untimed
    moondeck.change(scope="all")
    assert judged == ["index-tree", "work-tree"]   # a staged pass holds against what the commit takes, the others against the working tree


def test_a_model_traced_from_the_working_tree_reads_as_built():
    graph = {"items": [], "links": [], "tree": "t1"}
    assert not moondeck.stale(graph, "t1")


def test_a_model_traced_from_another_tree_builds_again_by_the_cards_own_call(monkeypatch):
    after = {"items": [{"id": "module:PlaylistModule"}], "links": [], "tree": "t2"}
    _, build = built_model(monkeypatch, "t1", after)
    assert moondeck.current_graph("t2") == (after, None)
    assert len(build.calls) == 1 and build.calls[0][:2] == ["uv", "run"] and build.calls[0][2].endswith("moonmodel/moonmodel.py")   # a process of its own, the tracer as it is on disk


def test_a_trace_stamped_with_another_tree_than_the_request_is_returned_with_a_note(monkeypatch):
    after = {"items": [], "links": [], "tree": "t3"}   # a file was saved while the model was traced
    built_model(monkeypatch, "t1", after)
    assert moondeck.current_graph("t2") == (after, "the tree changed while the model was traced")


def test_a_model_traced_from_the_same_tree_builds_nothing(monkeypatch):
    graph, build = built_model(monkeypatch, "t1", None)
    assert moondeck.current_graph("t1") == (graph, None) and not build.calls


def test_a_model_with_no_tree_stamp_is_built_again(monkeypatch):
    _, build = built_model(monkeypatch, None, {"items": [], "links": [], "tree": "t1"})
    moondeck.current_graph("t1")
    assert len(build.calls) == 1


def test_a_build_that_fails_keeps_the_last_model_and_says_why(monkeypatch):
    graph, _ = built_model(monkeypatch, "t1", None, build=Built(1, "Traceback\nyaml.YAMLError: mapping values are not allowed here"))
    assert moondeck.current_graph("t2") == (graph, "yaml.YAMLError: mapping values are not allowed here")


def test_a_read_that_waited_on_a_build_of_an_older_tree_builds_again(monkeypatch):
    mine = {"items": [], "links": [], "tree": "t3"}
    build = Built()
    reads = iter([{"items": [], "links": [], "tree": "t1"}, {"items": [], "links": [], "tree": "t2"}])   # the other read's build traced t2
    monkeypatch.setattr(moondeck, "model_graph", lambda: mine if build.calls else next(reads))
    monkeypatch.setattr(moondeck.subprocess, "run", build)
    assert moondeck.current_graph("t3") == (mine, None) and len(build.calls) == 1


def test_a_read_that_waited_on_a_build_of_its_own_tree_builds_nothing(monkeypatch):
    theirs = {"items": [], "links": [], "tree": "t2"}
    build = Built()
    reads = iter([{"items": [], "links": [], "tree": "t1"}, theirs])
    monkeypatch.setattr(moondeck, "model_graph", lambda: next(reads))
    monkeypatch.setattr(moondeck.subprocess, "run", build)
    assert moondeck.current_graph("t2") == (theirs, None) and not build.calls


def test_the_trace_is_stamped_with_the_tree_it_started_from_so_a_file_saved_while_it_reads_builds_again(monkeypatch):
    trees = iter(["tree-at-start", "tree-at-end"])
    monkeypatch.setattr(moonmodel.walk_status, "tree_now", lambda: next(trees))
    monkeypatch.setattr(moonmodel, "collect", lambda model: {"items": [], "links": []})
    assert moonmodel.trace()["tree"] == "tree-at-start"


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
    monkeypatch.setattr(moondeck, "current_graph", lambda tree: (None, None))
    monkeypatch.setattr(walk_status, "touched", lambda base, now=None, scope="all": ["src/main.cpp"])
    monkeypatch.setattr(moondeck, "gates", lambda base, change=None, now=None: {"processes": {"commit": [
        {"id": "build-host", "process": "commit-code", "seconds": None}, {"id": "test", "process": "host-tests", "seconds": 61.0}]}})
    assert [g["seconds"] for g in moondeck.change()["gates"]] == [240.0, 61.0]
