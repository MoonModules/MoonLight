"""MoonDeck's /api/change: the change as an item of the model, its files, their items and the gates they trigger, per scope.

Git and the gate table are stand-ins, so the tests read no working tree. Run: `uv run moondeck/test/test_tooling.py --python`.
"""

import moondeck
import walk_status


def test_an_unknown_scope_is_refused_by_name_with_the_scopes_it_takes():
    answer = moondeck.change(scope="both")
    assert "error" in answer and all(s in answer["error"] for s in walk_status.SCOPES)


def test_before_the_model_is_built_the_change_still_lists_its_files_and_gates_and_says_it_is_unbuilt(monkeypatch):
    monkeypatch.setattr(moondeck, "model_graph", lambda: None)
    monkeypatch.setattr(walk_status, "touched", lambda base, now=None, scope="all": ["src/platform/host/host_mdns.h"])
    monkeypatch.setattr(walk_status, "tree_index", lambda: "index-tree")
    judged = []

    def gates(base, change=None, now=None):
        judged.append(now)
        return {"processes": {"commit": [{"id": "commit-code/build-host"}]}}
    monkeypatch.setattr(moondeck, "gates", gates)
    answer = moondeck.change(scope="staged")
    assert answer["built"] is None and answer["scope"] == "staged" and answer["base"] == "HEAD"
    assert answer["gates"] == [{"id": "commit-code/build-host"}]
    moondeck.change(scope="all")
    assert judged == ["index-tree", None]   # a staged pass holds against what the commit takes, the others against the working tree
