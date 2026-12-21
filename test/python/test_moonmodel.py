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


def test_a_rule_is_described_by_its_sections_first_paragraph():
    page = "\n".join(["# Page", "", "## Hot path", "", "No allocation", "per frame.", "", "More prose.", "", "Needs: test"])
    assert tr.rules_in(page, "moonmodule")[0]["about"] == "No allocation per frame."
    listed = "\n".join(["# Page", "", "## Hot path", "", "- one", "- two", "", "No allocation.", "", "Needs: test"])
    assert tr.rules_in(listed, "moonmodule")[0]["about"] == "No allocation."
    bold = "\n".join(["# Page", "", "## Hot path", "", "**No allocation** per frame.", "", "Needs: test"])
    assert tr.rules_in(bold, "moonmodule")[0]["about"] == "**No allocation** per frame."
    continued = "\n".join(["# Page", "", "## Hot path", "", "- **One** item", "", "  **continued** text.", "", "Prose after.", "", "Needs: test"])
    assert tr.rules_in(continued, "moonmodule")[0]["about"] == "Prose after."   # a list item's indented continuation is no description


def test_a_base_class_is_described_by_its_class_doc_comment():
    mapped = {"EffectBase": {"type": "", "chain": [], "files": ["src/e.h"], "names": [], "size": 1, "complexity": 1, "most_complex": "", "overrides": [], "additions": []}}
    items, _ = tr.modules({}, mapped, {"src/e.h": "#pragma once\n/// What every effect shares.\nclass EffectBase {};\n"})
    assert items[0]["about"] == "What every effect shares."
    items, _ = tr.modules({}, mapped, {"src/e.h": "/// The file.\n#pragma once\n/// A template's own.\n\ntemplate <class D>\nclass EffectBase {};\n"})
    assert items[0]["about"] == "A template's own."


def test_a_script_is_described_by_its_docstrings_first_paragraph_and_one_that_does_not_parse_by_nothing():
    items, _ = tr.processes({}, {"moondeck/a.py": '"""Build the host.\n\nUsage: a.py"""\n', "moondeck/b.py": "def (:"})
    assert [i["about"] for i in items] == ["Build the host.", ""]


def test_a_module_carries_its_help_and_functions_and_links_to_the_modules_it_names():
    mapped = {"A": {"type": "A", "chain": [], "files": ["src/a.h"], "names": ["B"], "size": 10, "complexity": 3, "most_complex": "tick", "overrides": ["tick"], "additions": []},
              "B": {"type": "B", "chain": [], "files": ["src/b.h"], "names": [], "size": 5, "complexity": 1, "most_complex": "", "overrides": [], "additions": []}}
    items, links = tr.modules({"A": {"line": "Does a.", "role": "effect", "controls": {"speed": {"line": "How fast."}}}}, mapped)
    a = next(i for i in items if i["id"] == "module:A")
    assert a["help"]["line"] == "Does a." and a["overrides"] == ["tick"] and a["file"] == "src/a.h"
    assert links == [{"from": "module:A", "to": "module:B", "rel": "names"}]


def test_a_test_covers_its_modules_primary_first_and_keeps_a_subject_that_is_no_module(tmp_path):
    unit = {"path": tmp_path / "test/unit/unit_A.cpp", "module": "A", "also": ["Scheduler", "B"], "file_description": "About A.",
            "cases": [("does a", None)], "case_lines": [7]}
    items, links = tr.tests([unit], [], {"A": "module:A", "B": "module:B"}, tmp_path)
    assert [(l["to"], l["primary"]) for l in links] == [("module:A", True), ("module:B", False)]
    assert items[0]["subjects"] == ["Scheduler"] and items[0]["cases"] == [{"name": "does a", "line": 7, "desc": None}]


def test_the_classes_form_a_tree_each_extending_its_nearest_base_and_a_test_may_cover_a_base(tmp_path):
    entry = {"files": [], "names": [], "size": 1, "complexity": 1, "most_complex": "", "overrides": [], "additions": []}
    mapped = {"Bars": {**entry, "type": "Bars", "chain": ["EffectBase", "MoonModule"]},
              "EffectBase": {**entry, "type": "", "chain": ["MoonModule"]}, "MoonModule": {**entry, "type": "", "chain": []}}
    items, links = tr.modules({}, mapped)
    assert {i["id"]: i["kind"] for i in items} == {"module:Bars": "module", "base:EffectBase": "base", "base:MoonModule": "base"}
    assert [(l["from"], l["to"]) for l in links if l["rel"] == "extends"] == [("module:Bars", "base:EffectBase"), ("base:EffectBase", "base:MoonModule")]
    unit = {"path": tmp_path / "test/unit/unit_EffectBase.cpp", "module": "EffectBase", "also": [], "file_description": "",
            "cases": [], "case_lines": []}
    _, test_links = tr.tests([unit], [], {cls: tr.class_id(cls, m) for cls, m in mapped.items()}, tmp_path)
    assert [l["to"] for l in test_links] == ["base:EffectBase"]


def test_a_failed_module_map_stops_the_run_and_keeps_the_last_view(monkeypatch, capsys):
    import module_map
    monkeypatch.setattr(module_map, "repo_map", lambda: None)
    monkeypatch.setattr(tr, "write_view", lambda *a, **k: (_ for _ in ()).throw(AssertionError("the view was replaced")))
    monkeypatch.setattr(sys, "argv", ["moonmodel.py"])
    assert tr.main() == 1
    assert "module map is unavailable" in capsys.readouterr().err


STAGE = """stage: Develop
processes:
  - id: build
    title: Build it
    goal: A binary.
    steps:
      - id: compile
        say: Compile.
        when: { run: { script: moondeck/build/build_host.py, args: "--tests" } }
        detail: Then `uv run moondeck/check/check_code.py` reads it.
      - id: gone
        say: Run the old tool.
        when: { run: { command: "uv run moondeck/old_tool.py --all" } }
"""


def test_a_process_contains_its_steps_and_a_step_runs_the_script_its_action_runs_and_names_the_ones_its_text_mentions():
    items, links = tr.processes({"moonwalk/10-develop.yaml": STAGE}, dict.fromkeys(["moondeck/build/build_host.py", "moondeck/check/check_code.py"], ""))
    step = next(i for i in items if i["id"] == "step:build/compile")
    assert step["title"] == "Compile." and step["line"] == 7
    assert {"from": "process:build", "to": "step:build/compile", "rel": "contains"} in links
    assert {"from": "step:build/compile", "to": "script:moondeck/build/build_host.py", "rel": "runs"} in links
    assert {"from": "step:build/compile", "to": "script:moondeck/check/check_code.py", "rel": "names"} in links


def test_a_step_that_runs_a_script_that_is_gone_is_a_broken_link():
    items, links = tr.processes({"moonwalk/10-develop.yaml": STAGE}, dict.fromkeys(["moondeck/build/build_host.py", "moondeck/check/check_code.py"], ""))
    g = tr.build(items, {}, KINDS, links)
    assert g["broken"] == [{"from": "step:build/gone", "to": "script:moondeck/old_tool.py", "rel": "runs"}]


def test_each_relation_counts_its_links_and_a_link_no_relation_declares_is_undeclared():
    test = f"{TAG} rule:moonmodule#hot-path-discipline\nTEST_CASE(\"a\") {{"
    check = "# " + "@covers rule:moonmodule#hot-path-discipline\nHOT = 1"
    relations = [{"from": "test", "rel": "covers", "to": "rule"}]
    g = tr.build(tr.rules_in(PAGE, "moonmodule"), {"test/a.cpp": test, "moondeck/check/c.py": check}, KINDS, relations=relations)
    assert g["relations"] == [{"from": "test", "rel": "covers", "to": "rule", "links": 1}]
    assert g["undeclared"] == [{"from": "check:moondeck/check/c.py:1", "to": "rule:moonmodule#hot-path-discipline", "rel": "covers"}]


def test_every_relation_in_the_metamodel_joins_two_of_its_kinds_once():
    import yaml
    model = yaml.safe_load(tr.METAMODEL.read_text(encoding="utf-8"))
    triples = [(r["from"], r["rel"], r["to"]) for r in model["relations"]]
    assert len(triples) == len(set(triples))
    assert [t for t in triples if t[0] not in model["kinds"] or t[2] not in model["kinds"]] == []


def test_a_kind_carries_its_title_and_about_from_the_metamodel_so_the_view_can_show_its_page():
    kinds = {"test": {"title": "Test", "about": "A unit test file.", "paths": ["test/"]}, "rule": {"title": "Rule"}}
    assert tr.build([], {}, kinds)["kinds"] == {"test": {"title": "Test", "about": "A unit test file."}, "rule": {"title": "Rule", "about": ""}}


def test_a_component_is_a_header_with_its_cpp_that_no_module_holds_linked_to_what_it_includes_and_found_by_its_names():
    sources = {
        "src/core/util/psram_rule.h": "#pragma once\n/// Which PSRAM mode a chip runs.\nstruct PsramMode {};\n",
        "src/core/util/psram_rule.cpp": '#include "core/util/psram_rule.h"\n#include "core/util/math16.h"\n',
        "src/core/util/math16.h": "#pragma once\n#include <cstdint>\n\n/// Sixteen-bit math.\nclass Math16 {};\n",
        "src/light/effects/Rain.h": '#include "core/util/math16.h"\n',
    }
    items, links, names = tr.components(sources, {"src/light/effects/Rain.h": "module:Rain"})
    assert [(i["id"], i["files"], i["about"]) for i in items] == [
        ("component:src/core/util/math16.h", ["src/core/util/math16.h"], "Sixteen-bit math."),
        ("component:src/core/util/psram_rule.h", ["src/core/util/psram_rule.h", "src/core/util/psram_rule.cpp"], "Which PSRAM mode a chip runs.")]
    assert links == [{"from": "component:src/core/util/psram_rule.h", "to": "component:src/core/util/math16.h", "rel": "includes"},
                     {"from": "module:Rain", "to": "component:src/core/util/math16.h", "rel": "includes"}]
    assert names[tr.squash("PsramRule")] == "component:src/core/util/psram_rule.h" and names[tr.squash("PsramMode")] == names[tr.squash("PsramRule")]


def test_a_check_rule_is_read_from_its_checks_rules_and_links_the_architecture_rule_its_standard_names(tmp_path, monkeypatch):
    text = 'def rules():\n    return {"raw alloc": {"reason": "No new in light.", "standard": "docs/explanation/architecture/moonlight.md#invariants"},\n' \
           '            "double": {"reason": "Float only.", "standard": "docs/contributing/coding-standards.md#values"}}\nRAW = "raw alloc"\n'
    (tmp_path / "check_fake.py").write_text(text, encoding="utf-8")
    monkeypatch.syspath_prepend(str(tmp_path))
    items, links = tr.check_rules({"moondeck/check/check_fake.py": text}, ["docs/explanation/architecture/*.md"])
    assert [(i["id"], i["line"], i["about"]) for i in items] == [("check:check_fake/raw alloc", 2, "No new in light."), ("check:check_fake/double", 3, "Float only.")]
    assert links == [{"from": "check:check_fake/raw alloc", "to": "rule:moonlight#invariants", "rel": "covers"}]


def test_a_tag_on_the_line_that_holds_a_declared_items_label_leaves_that_item():
    rule = {"id": "check:check_code/hot", "kind": "check", "title": "hot", "file": "moondeck/check/check_code.py", "line": 2}
    check = "# " + "@covers rule:moonmodule#hot-path-discipline\nHOT = \"hot\"\n"
    g = tr.build(tr.rules_in(PAGE, "moonmodule") + [rule], {"moondeck/check/check_code.py": check}, KINDS)
    assert g["links"] == [{"from": "check:check_code/hot", "to": "rule:moonmodule#hot-path-discipline", "rel": "covers"}]


def test_every_check_that_records_findings_lists_its_rules_at_import():
    import importlib
    folder = Path(tr.ROOT) / "moondeck" / "check"
    sys.path.insert(0, str(folder))
    recording = sorted(p.stem for p in folder.glob("check_*.py") if "_findings.write(" in p.read_text(encoding="utf-8"))
    assert recording and [c for c in recording if not callable(getattr(importlib.import_module(c), "rules", None))] == []


def test_a_standard_naming_a_section_that_states_no_rule_links_nothing_and_one_naming_no_heading_is_a_broken_link(tmp_path, monkeypatch):
    text = 'def rules():\n    return {"a": {"standard": "docs/contributing/coding-standards.md#casts"},\n' \
           '            "b": {"standard": "docs/contributing/coding-standards.md#static-checks"},\n' \
           '            "c": {"standard": "docs/contributing/coding-standards.md#gone"}}\n'
    (tmp_path / "check_three.py").write_text(text, encoding="utf-8")
    monkeypatch.syspath_prepend(str(tmp_path))
    anchors = {"coding-standards#casts": True, "coding-standards#static-checks": False}
    _, links = tr.check_rules({"moondeck/check/check_three.py": text}, ["docs/contributing/coding-standards.md"], anchors)
    assert [l["to"] for l in links] == ["rule:coding-standards#casts", "rule:coding-standards#gone"]


def test_a_step_covers_the_rule_its_text_links_the_review_a_standards_rule_needs():
    stage = STAGE.replace("reads it.", "reads it, by [the defaults](contributing/coding-standards.md#defaults), [a note](contributing/coding-standards.md#static-checks)"
                          " and [a namesake page](reference/coding-standards.md#defaults).")
    _, links = tr.processes({"moonwalk/10-develop.yaml": stage}, {}, {"docs/contributing/coding-standards.md#defaults": "rule:coding-standards#defaults"})
    assert [l for l in links if l["rel"] == "covers"] == [{"from": "step:build/compile", "to": "rule:coding-standards#defaults", "rel": "covers"}]


def test_a_link_two_places_declare_counts_once():
    rule = {"id": "check:check_code/hot", "kind": "check", "title": "hot", "file": "moondeck/check/check_code.py", "line": 2}
    check = "# " + "@covers rule:moonmodule#hot-path-discipline\nHOT = \"hot\"\n"
    declared = [{"from": "check:check_code/hot", "to": "rule:moonmodule#hot-path-discipline", "rel": "covers"}]
    g = tr.build(tr.rules_in(PAGE, "moonmodule") + [rule], {"moondeck/check/check_code.py": check}, KINDS, declared)
    assert len(g["links"]) == 1


def test_a_link_from_an_item_that_does_not_exist_is_broken_rather_than_stopping_the_model():
    g = tr.build(tr.rules_in(PAGE, "moonmodule"), {}, KINDS, [{"from": "module:Gone", "to": "rule:moonmodule#hot-path-discipline", "rel": "covers"}], [])
    assert g["links"] == [] and g["broken"] == [{"from": "module:Gone", "to": "rule:moonmodule#hot-path-discipline", "rel": "covers"}]


def test_a_check_that_fails_to_load_shows_on_its_own_item(tmp_path, monkeypatch):
    (tmp_path / "check_broken.py").write_text("raise ValueError('half written')\n", encoding="utf-8")
    monkeypatch.syspath_prepend(str(tmp_path))
    items, links = tr.check_rules({"moondeck/check/check_broken.py": ""}, [])
    assert [(i["id"], i["about"]) for i in items] == [("check:check_broken", "Its rules() fails: ValueError: half written")] and links == []


def test_an_empty_stage_file_and_a_step_without_an_id_add_nothing():
    stage = "stage: Build\nprocesses:\n  - id: build\n    steps:\n      - say: Compile.\n"
    items, _ = tr.processes({"moonwalk/empty.yaml": "", "moonwalk/10-develop.yaml": stage}, {})
    assert [i["id"] for i in items] == ["process:build"]


def test_a_components_description_is_its_first_paragraph_up_to_a_tag_with_a_cross_reference_read_as_its_label():
    text = "/// Parses an H.264 stream, see @xref{nal-units|its units}.\n/// @technical\n/// ## NAL units\n#pragma once\nstruct Other {};\n"
    assert tr.described(text, "H264Bitstream") == "Parses an H.264 stream, see its units."


def test_a_components_description_may_open_inside_its_namespace():
    assert tr.described("#pragma once\nnamespace mm {\n/// The DDP layout.\n///\n/// More.\ninline constexpr int kPort = 4048;\n}\n", "DdpPacket") == "The DDP layout."


def test_a_tag_above_a_python_test_takes_the_functions_name():
    assert tr.title_after(["# tag", "def test_it_works(tmp_path):"], 0) == "test_it_works"


def _node_and_view():
    """node, or a skip where it is not installed, and the committed view's page."""
    import shutil
    import pytest
    node = shutil.which("node")
    if not node:
        pytest.skip("node is not installed")
    return node, (Path(__file__).resolve().parents[2] / "moonmodel" / "view.html").read_text(encoding="utf-8")


def test_the_views_script_parses_so_the_page_starts(tmp_path):
    import re
    import subprocess
    node, page = _node_and_view()
    script = tmp_path / "view.js"
    script.write_text("\n".join(re.findall(r"<script>(.*?)</script>", page, re.S)), encoding="utf-8")
    run = subprocess.run([node, "--check", str(script)], capture_output=True, text=True)
    assert run.returncode == 0, run.stderr


def _view_links(tmp_path, graph, protocol):
    """docHref, imageSrc and vscode from the committed view, run in node with the graph and the page's address given, then the classes the page took."""
    import json
    import re
    import subprocess
    node, page = _node_and_view()
    helpers = re.search(r"^const SITE = .*?^const vscode = .*?;$", page, re.S | re.M).group(0)
    script = tmp_path / "links.js"
    script.write_text(f"""const G = {json.dumps(graph)}, location = {{ protocol: "{protocol}" }}, window = {{ top: null }};
const classes = [], document = {{ head: {{ insertAdjacentHTML() {{}} }}, documentElement: {{ classList: {{ add: c => classes.push(c) }} }} }}, esc = s => String(s);
{helpers}
console.log(JSON.stringify([docHref("reference/tests.md#a"), imageSrc("https://moonmodules.org/MoonLight/assets/a.png"), vscode("src/a.h", 12), classes]));
""", encoding="utf-8")
    return json.loads(subprocess.run([node, str(script)], capture_output=True, text=True, check=True).stdout)


def test_on_the_docs_site_the_view_links_the_sites_pages_and_source_on_github_and_stays_dark(tmp_path):
    assert _view_links(tmp_path, {"root": "", "site": {"blob": "https://github.com/o/r/blob/b"}}, "https:") == [
        "../reference/tests.html#a", "../assets/a.png", "https://github.com/o/r/blob/b/src/a.h#L12", ["site"]]


def test_opened_from_disk_the_view_links_the_published_pages_and_the_editor(tmp_path):
    assert _view_links(tmp_path, {"root": "/repo"}, "file:") == [
        "https://moonmodules.org/MoonLight/reference/tests.html#a", "https://moonmodules.org/MoonLight/assets/a.png", "vscode://file//repo/src/a.h:12", []]


def test_in_moondeck_the_view_opens_source_through_its_server(tmp_path):
    assert _view_links(tmp_path, {"root": "/repo"}, "http:")[2] == "/api/open-in-editor?file=src%2Fa.h&line=12"


def test_a_tag_in_a_file_declared_as_one_item_leaves_that_item():
    test = {"id": "test:test/unit/a.cpp", "kind": "test", "title": "A", "file": "test/unit/a.cpp", "line": 1}
    tagged = {"test/unit/a.cpp": f'{TAG} rule:moonmodule#hot-path-discipline\nTEST_CASE("one") {{\n{TAG} rule:moonmodule#hot-path-discipline\nTEST_CASE("two") {{'}
    g = tr.build(tr.rules_in(PAGE, "moonmodule") + [test], tagged, KINDS)
    assert [i["id"] for i in g["items"] if i["kind"] == "test"] == ["test:test/unit/a.cpp"]
    assert g["links"] == [{"from": "test:test/unit/a.cpp", "to": "rule:moonmodule#hot-path-discipline", "rel": "covers"}]


def test_the_sites_view_links_source_on_github_and_carries_no_path_of_the_machine_that_built_it(tmp_path):
    g = tr.build(tr.rules_in(PAGE, "moonmodule"), {}, KINDS)
    page = tr.for_site({**g, "legacy": [], "root": "/Users/someone/MoonLight"}, tmp_path).read_text(encoding="utf-8")
    assert "/Users/someone" not in page and '"blob": "https://github.com/MoonModules/MoonLight/blob/' in page


def test_a_change_lights_its_files_items_and_the_items_linking_to_them_one_hop_away():
    graph = {"items": [{"id": "component:Buffer.h", "file": "src/core/Buffer.h"}, {"id": "module:Layer", "file": "src/light/Layer.h"},
                       {"id": "test:unit_Buffer", "file": "test/unit/core/unit_Buffer.cpp"}, {"id": "module:Effects", "file": "src/light/Effects.h"}],
             "links": [{"from": "module:Layer", "to": "component:Buffer.h", "rel": "includes"},
                       {"from": "test:unit_Buffer", "to": "component:Buffer.h", "rel": "covers"},
                       {"from": "module:Effects", "to": "module:Layer", "rel": "contains"}]}
    got = tr.impact(graph, ["src/core/Buffer.cpp", "notes.txt"])
    assert got["files"] == [{"file": "src/core/Buffer.cpp", "items": ["component:Buffer.h"]}, {"file": "notes.txt", "items": []}]   # a source file is its header's
    assert got["changed"] == ["component:Buffer.h"]
    assert got["affected"] == ["module:Layer", "test:unit_Buffer"]   # the direct dependents; Effects is two hops away


def test_a_module_split_over_several_sources_is_lit_by_each_of_them():
    graph = {"items": [{"id": "module:HttpServerModule", "file": "src/core/system/HttpServerModule.h",
                        "files": ["src/core/system/HttpServerModule.h", "src/core/system/HttpServerWled.cpp"]},
                       {"id": "test:unit_Http", "file": "test/unit/core/unit_Http.cpp"}],
             "links": [{"from": "test:unit_Http", "to": "module:HttpServerModule", "rel": "covers"}]}
    got = tr.impact(graph, ["src/core/system/HttpServerWled.cpp"])
    assert got["changed"] == ["module:HttpServerModule"] and got["affected"] == ["test:unit_Http"]


def test_the_view_is_published_whole_so_a_reader_mid_build_reads_the_last_build(tmp_path, monkeypatch):
    g = tr.build(tr.rules_in(PAGE, "moonmodule"), {}, KINDS)
    tr.write_view({**g, "legacy": [], "root": "/r"}, tmp_path)
    before = (tmp_path / "graph.json").read_text(encoding="utf-8")
    monkeypatch.setattr(tr.os, "replace", lambda src, dst: (_ for _ in ()).throw(OSError("stopped")))   # a build stopped before it publishes
    try:
        tr.write_view({**g, "legacy": [], "root": "/other"}, tmp_path)
    except OSError:
        pass
    assert (tmp_path / "graph.json").read_text(encoding="utf-8") == before


def test_only_the_newest_change_read_lands_and_a_failed_one_is_said(tmp_path):
    """Two reads in flight, the newer answering first: the older's answer is dropped. A failed read keeps the last results and names why."""
    import json
    import re
    import subprocess
    node, page = _node_and_view()
    block = re.search(r"^let change = null.*?^function loadChange\(\) \{.*?^\}$", page, re.S | re.M).group(0)
    script = tmp_path / "change.js"
    script.write_text(f"""const history = {{ state: null }}; const G = {{}}, location = {{ protocol: "http:" }}, localStorage = {{ getItem: () => null }};
const CHANGE = "change", OVERVIEW = "overview"; let selected = CHANGE;
const summary = () => {{}}, list = () => {{}}, graph = () => {{}}, detail = () => {{}}, select = () => {{}};
const answers = []; const fetch = () => new Promise(done => answers.push(done));
const reply = (i, j) => answers[i]({{ json: () => j }});
{block}
(async () => {{
  const tick = () => new Promise(r => setTimeout(r, 0));
  loadChange(); loadChange();   // "Read again", then the Staged switch, before the first answers
  reply(1, {{ scope: "staged", files: [] }}); await tick();
  reply(0, {{ scope: "all", files: [] }}); await tick();
  const landed = change.scope;
  loadChange(); reply(2, {{ error: "git: bad base" }}); await tick();
  console.log(JSON.stringify([landed, change.scope, changeError]));
}})();
""", encoding="utf-8")
    out = subprocess.run([node, str(script)], capture_output=True, text=True, check=True).stdout
    assert json.loads(out) == ["staged", "staged", "git: bad base"]


def test_a_blocked_browser_storage_leaves_the_change_on_its_default_scope(tmp_path):
    """A browser that refuses storage throws on every read: the page still starts, on All."""
    import re
    import subprocess
    node, page = _node_and_view()
    block = re.search(r"^let change = null.*?^function loadChange\(\) \{.*?^\}$", page, re.S | re.M).group(0)
    script = tmp_path / "scope.js"
    script.write_text(f"""const history = {{ state: null }}; const G = {{}}, location = {{ protocol: "http:" }};
const localStorage = {{ getItem: () => {{ throw new Error("SecurityError"); }}, setItem: () => {{ throw new Error("QuotaExceededError"); }} }};
{block}
console.log(changeScope);
""", encoding="utf-8")
    assert subprocess.run([node, str(script)], capture_output=True, text=True, check=True).stdout.strip() == "all"


def test_a_read_that_built_the_model_again_reloads_the_page_once_per_build(tmp_path):
    """A page that could not be written keeps answering with the old build: the view reloads once, then stays."""
    import json
    import re
    import subprocess
    node, page = _node_and_view()
    block = re.search(r"^let change = null.*?^function loadChange\(\) \{.*?^\}$", page, re.S | re.M).group(0)
    script = tmp_path / "reload.js"
    script.write_text(f"""const history = {{ state: null }}; const G = {{ built: "b1" }}, localStorage = {{ getItem: () => null }};
let reloads = 0; const location = {{ protocol: "http:", reload: () => reloads++ }};
const store = {{}}; const sessionStorage = {{ getItem: k => store[k] ?? null, setItem: (k, v) => store[k] = v }};
const CHANGE = "change", OVERVIEW = "overview"; let selected = CHANGE;
const summary = () => {{}}, list = () => {{}}, graph = () => {{}}, detail = () => {{}}, select = () => {{}};
const fetch = () => Promise.resolve({{ json: () => ({{ scope: "all", files: [], built: "b2" }}) }});
{block}
(async () => {{
  const tick = () => new Promise(r => setTimeout(r, 0));
  loadChange(); await tick(); loadChange(); await tick();
  console.log(JSON.stringify([reloads, change && change.built]));
}})();
""", encoding="utf-8")
    out = subprocess.run([node, str(script)], capture_output=True, text=True, check=True).stdout
    assert json.loads(out) == [1, "b2"]   # the second read lands in place instead of reloading again


def _opens_on_change(tmp_path, state: str) -> list:
    """The selections a loaded change makes on an Overview the reader reached with `state` as the history entry's state."""
    import json
    import re
    import subprocess
    node, page = _node_and_view()
    block = re.search(r"^let change = null.*?^function loadChange\(\) \{.*?^\}$", page, re.S | re.M).group(0)
    script = tmp_path / "opened.js"
    script.write_text(f"""const history = {{ state: {state} }}, G = {{}}, location = {{ protocol: "http:" }}, localStorage = {{ getItem: () => null }};
const CHANGE = "change", OVERVIEW = "overview"; let selected = OVERVIEW; const picks = [];
const summary = () => {{}}, list = () => {{}}, graph = () => {{}}, detail = () => {{}}, select = (...a) => picks.push(a);
const fetch = () => Promise.resolve({{ json: () => ({{ scope: "all", files: ["src/a.h"] }}) }});
{block}
loadChange(); setTimeout(() => console.log(JSON.stringify(picks)), 0);
""", encoding="utf-8")
    return json.loads(subprocess.run([node, str(script)], capture_output=True, text=True, check=True).stdout)


def test_a_reload_on_an_overview_the_reader_picked_stays_on_it(tmp_path):
    assert _opens_on_change(tmp_path, "{ changeOpened: true }") == []
    assert _opens_on_change(tmp_path, "null") == [["change", "replace"]]   # a first visit opens on the change


def _history_block(tmp_path, body: str) -> str:
    """The view's history code (position, select, navButtons, fragment) run in node with `body` after it."""
    import re
    import subprocess
    node, page = _node_and_view()
    block = re.search(r"^let position = .*?^function navButtons\(\) \{.*?^\}$", page, re.S | re.M).group(0)
    frag = re.search(r"^const fragment = .*$", page, re.M).group(0)
    script = tmp_path / "history.js"
    script.write_text(f"""const history = {{ state: {{ id: "module:A", position: 1, newest: 2 }} }};
const buttons = {{ "nav-back": {{}}, "nav-forward": {{}} }}; const document = {{ getElementById: id => buttons[id] }};
{block}
{frag}
{body}
""", encoding="utf-8")
    return subprocess.run([node, str(script)], capture_output=True, text=True, check=True).stdout.strip()


def test_a_reload_on_an_earlier_entry_keeps_forward_enabled(tmp_path):
    assert _history_block(tmp_path, "navButtons(); console.log(buttons['nav-forward'].disabled);") == "false"


def test_a_selection_after_going_back_starts_a_new_branch_so_forward_ends_at_it(tmp_path):
    """Overview, A, B, back twice, then C: the browser drops A and B, so Forward on C has nowhere to go."""
    import re
    import subprocess
    node, page = _node_and_view()
    block = re.search(r"^let position = .*?^window\.addEventListener\(\"popstate\".*?^\}\);$", page, re.S | re.M).group(0)
    script = tmp_path / "branch.js"
    script.write_text(f"""const entries = [{{ id: "overview", position: 0, newest: 0 }}]; let at = 0;
const history = {{ get state() {{ return entries[at]; }}, pushState(s) {{ entries.length = at + 1; entries.push(s); at++; }}, replaceState(s) {{ entries[at] = {{ ...entries[at], ...s }}; }} }};
const listeners = {{}}; const window = {{ addEventListener: (n, f) => listeners[n] = f }}; const location = {{ hash: "" }};
const buttons = {{ "nav-back": {{}}, "nav-forward": {{}} }}; const document = {{ getElementById: id => buttons[id], querySelector: () => ({{}}) }};
let selected = "overview", reveal = false, changeOpened = false; const CHANGE = "change";
const list = () => {{}}, graph = () => {{}}, detail = () => {{}};
const OVERVIEW = "overview", SERVED = false, byId = {{ A: {{}}, B: {{}}, C: {{}} }}, G = {{ kinds: {{}} }};
{block}
const go = by => {{ at += by; listeners.popstate({{ state: entries[at] }}); }};
select("A"); select("B"); go(-1); go(-1); select("C");
go(-1); go(+1);
console.log(JSON.stringify([selected, buttons["nav-forward"].disabled]));
""", encoding="utf-8")
    out = subprocess.run([node, str(script)], capture_output=True, text=True, check=True).stdout.strip()
    assert out == '["C",true]'


def test_an_address_that_is_no_valid_escape_reads_as_it_is(tmp_path):
    out = _history_block(tmp_path, "console.log(JSON.stringify([fragment('%'), fragment('rule%3Aa%23b')]));")
    assert out == '["%","rule:a#b"]'


def test_the_address_is_decoded_in_one_place(tmp_path):
    _, page = _node_and_view()
    assert page.count("decodeURIComponent(") == 1


def test_the_history_buttons_carry_accessible_names(tmp_path):
    _, page = _node_and_view()
    assert 'id="nav-back" title="Back" aria-label="Back"' in page and 'id="nav-forward" title="Forward" aria-label="Forward"' in page


def _change_graph(tmp_path, tests: int, open_kinds: list[str]) -> str:
    """The change graph's SVG for two changed components, a module linking to the first and `tests` tests linking to the second."""
    import json
    import re
    import subprocess
    node, page = _node_and_view()
    fn = re.search(r"^function changeGraph\(svg, W, w\) \{.*?^\}$", page, re.S | re.M).group(0)
    items = [{"id": "c:a", "kind": "component", "title": "a"}, {"id": "c:b", "kind": "component", "title": "b"},
             {"id": "m:1", "kind": "module", "title": "zz module"}] + [{"id": f"t:{k}", "kind": "test", "title": f"test {k:02}"} for k in range(tests)]
    links = [{"from": "m:1", "to": "c:a"}] + [{"from": f"t:{k}", "to": "c:b"} for k in range(tests)]
    script = tmp_path / "graph.js"
    script.write_text(f"""const items = {json.dumps(items)}, links = {json.dumps(links)};
const byId = Object.fromEntries(items.map(i => [i.id, i])), linksOut = id => links.filter(l => l.from === id);
const change = {{ changed: ["c:a", "c:b"], affected: items.slice(2).map(i => i.id) }};
const byTitle = (a, b) => a.title.localeCompare(b.title), kindTitle = k => ({{ module: "Module", test: "Test" }})[k] || k;
const plural = t => t + "s", COLOR = {{}}, esc = s => String(s), select = () => {{}}, keyboard = () => {{}}, graph = () => {{}}, keep = () => {{}};
const openKinds = new Set({json.dumps(open_kinds)}), node = i => `<node ${{i.id}}>`;
const svg = {{ style: {{}}, innerHTML: "", querySelectorAll: () => [], querySelector: () => null }};
{fn}
changeGraph(svg, 900, 260);
console.log(svg.innerHTML);
""", encoding="utf-8")
    return subprocess.run([node, str(script)], capture_output=True, text=True, check=True).stdout


def test_the_change_graph_shows_each_kind_of_dependent_as_one_row_with_its_count_ordered_to_cross_less(tmp_path):
    import re
    svg = _change_graph(tmp_path, tests=3, open_kinds=[])
    assert "Tests (3)" in svg and "Modules (1)" in svg and "<node t:0>" not in svg   # a kind is one row until it is opened
    assert svg.index("Modules (1)") < svg.index("Tests (3)")   # the module links to the first changed item, so its row comes first (barycenter)
    widths = sorted(float(w) for w in re.findall(r'stroke-width="([\d.]+)"/>', svg))
    assert widths == [2.0, 3.0]   # one edge per kind and changed item, as wide as the links it stands for: 1 and 3


def test_an_opened_kind_lists_its_items_and_its_row_keeps_the_edges_of_the_items_past_the_shown_ones(tmp_path):
    import math
    svg = _change_graph(tmp_path, tests=26, open_kinds=["test"])
    assert "Tests (26, 24 shown)" in svg and "<node t:0>" in svg and "<node t:23>" in svg and "<node t:24>" not in svg
    assert f'stroke-width="{1 + math.log2(3)}"' in svg   # the two items past the 24 shown still link, through the kind's row
