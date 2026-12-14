"""MoonModel, the metadata model: a rule declared by its section, a link declared at the item it leaves, and what the trace finds between them."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "moonmodel"))
import moonmodel as tr  # noqa: E402

KINDS = {"rule": {"title": "Rule"}, "check": {"title": "Check", "paths": ["moondeck/check/"]}, "test": {"title": "Test", "paths": ["test/"]}}
PAGE = "\n".join(["# Page", "", "## Hot path discipline", "", "No allocation per frame.", "", "Needs: check, test", "", "## Explanation", "", "Prose only."])
TAG = "// " + "@covers"   # spelled in two halves, so the trace reading this file finds no tag in it


def test_a_rule_is_a_section_that_closes_with_needs_its_id_the_docs_anchor():
    rules = tr.rules_in(PAGE, "moonmodule")
    assert [r["id"] for r in rules] == ["rule:moonmodule#hot-path-discipline"]
    assert rules[0]["needs"] == ["check", "test"] and rules[0]["line"] == 3


def test_a_tag_links_the_test_it_sits_on_to_the_rule_titled_by_the_tests_name():
    test = "\n".join([f"{TAG} rule:moonmodule#hot-path-discipline", "// sizes the buffer once", 'TEST_CASE("sizes in prepare, not in tick") {'])
    g = tr.build(tr.rules_in(PAGE, "moonmodule"), {"test/unit/a.cpp": test}, KINDS)
    source = "test:test/unit/a.cpp:1"
    assert g["links"] == [{"from": source, "to": "rule:moonmodule#hot-path-discipline", "rel": "covers"}]
    assert next(i for i in g["items"] if i["id"] == source)["title"] == "sizes in prepare, not in tick"


def test_a_rule_a_needed_kind_does_not_cover_is_uncovered_naming_that_kind():
    check = "\n".join(["# " + "@covers rule:moonmodule#hot-path-discipline", 'HOT_PATH = "blocking call on the render path"'])
    g = tr.build(tr.rules_in(PAGE, "moonmodule"), {"moondeck/check/check_code.py": check}, KINDS)
    assert g["uncovered"] == [{"id": "rule:moonmodule#hot-path-discipline", "missing": ["test"], "unknown": []}]


def test_a_link_to_an_item_that_does_not_exist_is_broken():
    g = tr.build([], {"test/unit/a.cpp": f"{TAG} rule:moonmodule#no-such-rule\nTEST_CASE(\"x\") {{"}, KINDS)
    assert g["links"] == [] and g["broken"] == [{"from": "test:test/unit/a.cpp:1", "to": "rule:moonmodule#no-such-rule", "rel": "covers"}]


def test_a_tag_in_a_folder_no_kind_owns_is_reported_outside_the_metamodel():
    g = tr.build([], {"src/core/x.h": f"{TAG} rule:moonmodule#hot-path-discipline\nint x;"}, KINDS)
    assert g["outside"] == [{"file": "src/core/x.h", "line": 1, "to": "rule:moonmodule#hot-path-discipline"}] and g["links"] == []


def test_an_old_mechanism_shows_its_lines_while_present_and_gone_once_deleted(tmp_path):
    (tmp_path / "old.py").write_text("def keep():\n    pass\n\n\ndef old_check(x):\n    return x\n", encoding="utf-8")
    entries = [{"file": "old.py", "functions": ["old_check"]}, {"file": "gone.py"}]
    status = tr.legacy_status(entries, tmp_path)
    assert [(s["present"], s["lines"]) for s in status] == [(True, 2), (False, 0)]


def test_uses_lists_every_item_that_links_to_one_the_impact_of_changing_it():
    test = f"{TAG} rule:moonmodule#hot-path-discipline\nTEST_CASE(\"a\") {{"
    check = "# " + "@covers rule:moonmodule#hot-path-discipline\nHOT = 1"
    g = tr.build(tr.rules_in(PAGE, "moonmodule"), {"test/a.cpp": test, "moondeck/check/c.py": check}, KINDS)
    assert sorted(i["kind"] for i in tr.uses(g, "rule:moonmodule#hot-path-discipline")) == ["check", "test"]
    assert g["uncovered"] == []


def test_the_view_carries_the_graph_inline_so_it_opens_without_a_server(tmp_path):
    g = tr.build(tr.rules_in(PAGE, "moonmodule"), {}, KINDS)
    page = tr.write_view({**g, "legacy": [], "root": "/r"}, tmp_path).read_text(encoding="utf-8")
    assert "rule:moonmodule#hot-path-discipline" in page and "/*GRAPH*/null" not in page
    assert (tmp_path / "graph.json").exists()


def test_a_module_carries_its_help_and_functions_and_links_to_the_modules_it_names():
    mapped = {"A": {"files": ["src/a.h"], "names": ["B"], "size": 10, "complexity": 3, "most_complex": "tick", "overrides": ["tick"], "additions": []},
              "B": {"files": ["src/b.h"], "names": [], "size": 5, "complexity": 1, "most_complex": "", "overrides": [], "additions": []}}
    items, links = tr.modules({"A": {"line": "Does a.", "role": "effect", "controls": {"speed": {"line": "How fast."}}}}, mapped)
    a = next(i for i in items if i["id"] == "module:A")
    assert a["help"]["line"] == "Does a." and a["overrides"] == ["tick"] and a["file"] == "src/a.h"
    assert links == [{"from": "module:A", "to": "module:B", "rel": "names"}]


def test_a_test_covers_its_modules_primary_first_and_keeps_a_subject_that_is_no_module(tmp_path):
    unit = {"path": tmp_path / "test/unit/unit_A.cpp", "module": "A", "also": ["Scheduler", "B"], "file_description": "About A.",
            "cases": [("does a", None)], "case_lines": [7]}
    items, links = tr.tests([unit], [], {"A", "B"}, tmp_path)
    assert [(l["to"], l["primary"]) for l in links] == [("module:A", True), ("module:B", False)]
    assert items[0]["subjects"] == ["Scheduler"] and items[0]["cases"] == [{"name": "does a", "line": 7, "desc": None}]
