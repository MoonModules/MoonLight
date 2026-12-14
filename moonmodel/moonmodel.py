#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["pyyaml>=6", "markdown>=3"]
# ///
"""MoonModel, MoonLight's metadata model, built by tracing: every item the metamodel names, every link between them, and what is left uncovered.

Requirements tracing as OpenFastTrace teaches it. An item is declared where it lives: a rule is an architecture section that closes
with a `Needs:` line. A link is declared at the item it leaves, as an `@covers <id>` comment, so it has one home. This script reads
both, builds the graph, and reports three things: a link to an item that does not exist, a rule a needed kind does not cover, and
the old mechanisms the model replaces that are still present ([metamodel.yaml](metamodel.yaml)). It writes the graph and its view,
`build/moonmodel/graph.json` and `build/moonmodel/index.html`, which MoonDeck's MoonModel card opens. It fails on nothing; v9 plan step 36 decides which findings fail a commit.

Usage:
  uv run moonmodel/moonmodel.py                                          # the summary, the graph and its view
  uv run moonmodel/moonmodel.py --uses rule:moonmodule#hot-path-discipline   # every item linking to one item
  uv run moonmodel/moonmodel.py --json                                   # the graph as JSON
"""
import argparse
import ast
import fnmatch
import json
import re
import subprocess
import sys
from pathlib import Path

import yaml
from markdown.extensions.toc import slugify

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "moondeck" / "docs"))   # _test_metadata, the one parser of the test files
sys.path.insert(0, str(ROOT / "moondeck" / "report"))   # module_map, the modules' functions and dependencies
METAMODEL = Path(__file__).with_name("metamodel.yaml")
VIEW = Path(__file__).with_name("view.html")
OUT = ROOT / "build" / "moonmodel"

TAG = re.compile(r"^\s*(?:#|//+)\s*@covers\s+(.+?)\s*$")   # a comment that is the tag alone, in any language here
HEADING = re.compile(r"^(#{2,6})\s+(.+?)\s*#*\s*$")
NEEDS = re.compile(r"^Needs:\s*(.+?)\.?\s*$")
QUOTED = re.compile(r'"((?:[^"\\]|\\.)+)"')


def anchor(heading: str) -> str:
    """The anchor the docs build gives a heading: Python-Markdown's toc slugify over its text, inline markup removed."""
    return slugify(re.sub(r"[`*_]|\[([^\]]*)\]\([^)]*\)", r"\1", heading), "-")


def rules_in(text: str, page: str) -> list[dict]:
    """The rules one architecture page declares: each section that closes with a `Needs:` line."""
    rules, heading, line_of = [], None, 0
    for n, line in enumerate(text.splitlines(), 1):
        if m := HEADING.match(line):
            heading, line_of = m.group(2), n
        elif (m := NEEDS.match(line)) and heading:
            rules.append({"id": f"rule:{page}#{anchor(heading)}", "kind": "rule", "title": heading, "line": line_of,
                          "needs": [k.strip() for k in m.group(1).split(",") if k.strip()]})
    return rules


def title_after(lines: list[str], i: int) -> str:
    """What a tag sits on: the first line below it that is code, its first quoted string when it has one, as a test's name or a rule's label is."""
    for line in lines[i + 1:]:
        s = line.strip()
        if s and not s.startswith(("#", "//")):
            m = QUOTED.search(s)
            return m.group(1) if m else s.rstrip("{:").strip()
    return ""


def tags_in(text: str) -> list[tuple[int, str, str]]:
    """Each `@covers` tag of one file: its line, the id it names, and the title of what it sits on."""
    lines = text.splitlines()
    return [(i + 1, target, title_after(lines, i))
            for i, line in enumerate(lines) if (m := TAG.match(line)) for target in m.group(1).replace(",", " ").split()]


def kind_of(path: str, kinds: dict) -> str | None:
    """The kind the metamodel gives a file, by the folder it lives in."""
    return next((k for k, spec in kinds.items() if any(path.startswith(p) for p in spec.get("paths", []))), None)


def legacy_status(entries: list[dict], root: Path = ROOT) -> list[dict]:
    """Each old mechanism the metamodel lists, with whether it is still present and its lines: a whole file, or named functions."""
    out = []
    for e in entries:
        path = root / e["file"]
        present, lines = False, 0
        if path.exists():
            text = path.read_text(encoding="utf-8")
            if "functions" not in e:
                present, lines = True, len(text.splitlines())
            else:
                spans = [n.end_lineno - n.lineno + 1 for n in ast.walk(ast.parse(text))
                         if isinstance(n, ast.FunctionDef) and n.name in e["functions"]]
                present, lines = bool(spans), sum(spans)
        out.append({"file": e["file"], "functions": e.get("functions"), "stage": e.get("stage"), "present": present, "lines": lines})
    return out


def build(declared: list[dict], tagged: dict[str, str], kinds: dict, declared_links: list[dict] | None = None) -> dict:
    """The graph from the declared items, their links and the tagged files' text: items, links, broken links and uncovered items."""
    items = {d["id"]: d for d in declared}
    tags, outside = list(declared_links or []), []
    for path, text in sorted(tagged.items()):
        kind = kind_of(path, kinds)
        for line, target, title in tags_in(text):
            if kind is None:
                outside.append({"file": path, "line": line, "to": target})
                continue
            source = f"{kind}:{path}:{line}"   # an item a tag leaves is named by its place: it has no id of its own to keep
            items.setdefault(source, {"id": source, "kind": kind, "title": title or path, "file": path, "line": line})
            tags.append({"from": source, "to": target, "rel": "covers"})
    links = [t for t in tags if t["to"] in items]
    broken = [t for t in tags if t["to"] not in items]
    uncovered = []
    for r in (d for d in declared if "needs" in d):
        have = {items[l["from"]]["kind"] for l in links if l["to"] == r["id"]}
        if missing := [k for k in r["needs"] if k not in have]:
            uncovered.append({"id": r["id"], "missing": missing, "unknown": [k for k in missing if k not in kinds]})
    return {"kinds": {k: v.get("title", k) for k, v in kinds.items()}, "items": list(items.values()), "links": links,
            "broken": broken, "outside": outside, "uncovered": uncovered}


def modules(help_modules: dict, mapped: dict) -> tuple[list, list]:
    """The module items, one per registered type: its help from help.json, its functions and size from the module map, and the modules it names."""
    items, links = [], []
    for cls, m in mapped.items():
        h = help_modules.get(cls, {})
        items.append({"id": f"module:{cls}", "kind": "module", "title": cls, "role": h.get("role", ""), "line": 1,
                      "file": next((f for f in m["files"] if f.endswith(".h")), ""),
                      "help": {k: h[k] for k in ("line", "summary", "guide", "controls", "image", "doc", "source") if k in h},
                      **{k: m[k] for k in ("size", "complexity", "most_complex", "overrides", "additions", "files")}})
        links += [{"from": f"module:{cls}", "to": f"module:{o}", "rel": "names"} for o in m["names"]]
    return items, links


def tests(units: list[dict], scenarios: list[dict], known: set, root: Path = ROOT) -> tuple[list, list]:
    """The test items, one per unit test file and scenario, and their links to the modules they exercise, the first their primary.
    Read through the test parser's `@module` and `@also` until v9 moves them onto `@covers` (v9 plan step 36). A subject that is no
    registered type, a base class, a core utility or the platform, stays on the test as a subject: the metamodel has no kind for it."""
    items, links = [], []
    for t in units + scenarios:
        rel = t["path"].relative_to(root).as_posix()
        unit = "cases" in t
        subjects = ([t["module"]] if t["module"] else []) + t["also"]
        items.append({"id": f"test:{rel}", "kind": "test", "file": rel, "line": 1,
                      "title": t["path"].stem.removeprefix("unit_" if unit else "scenario_").replace("_", " "),
                      "about": (t.get("file_description") if unit else t.get("description")) or "",
                      "cases": [{"name": n, "line": ln, "desc": d} for (n, d), ln in zip(t["cases"], t["case_lines"])] if unit
                      else [{"name": s["name"], "line": 0, "desc": s.get("description") or ""} for s in t["steps"]],
                      "subjects": [s for s in subjects if s not in known]})
        links += [{"from": f"test:{rel}", "to": f"module:{m}", "rel": "covers", "primary": i == 0}
                  for i, m in enumerate(subjects) if m in known]
    return items, links


def tracked(patterns: list[str]) -> list[str]:
    """The repository's files under the given folders or globs, tracked or new and not ignored, so an item is seen before its commit."""
    cmd = ["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard", "--", *patterns]
    out = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, check=True).stdout
    return sorted({p for p in out.split("\0") if p and (ROOT / p).is_file()})


def collect(model: dict) -> dict:
    """Read the repository: the rules from their pages, the tags from every file a kind lives in, the old mechanisms' state."""
    kinds = model["kinds"]
    rules = []
    for spec in kinds.values():
        if pattern := spec.get("pages"):
            for path in tracked([pattern]):
                if fnmatch.fnmatch(path, pattern):
                    for r in rules_in((ROOT / path).read_text(encoding="utf-8"), Path(path).stem):
                        rules.append({**r, "file": path})
    tagged = {}
    for path in tracked([p for spec in kinds.values() for p in spec.get("paths", [])]):
        try:
            text = (ROOT / path).read_text(encoding="utf-8")
        except (UnicodeDecodeError, FileNotFoundError):
            continue   # a binary fixture, or a tracked file deleted from the working tree
        if "@covers" in text:
            tagged[path] = text
    declared, declared_links = list(rules), []
    if "module" in kinds:   # v8's read-only proof of concept: modules and tests read from their present declarations
        import module_map
        import _test_metadata
        mapped = module_map.repo_map() or {}
        help_modules = json.loads((ROOT / "docs" / "help" / "help.json").read_text(encoding="utf-8"))["modules"]
        found_tests = tests(_test_metadata.collect_unit_files(), _test_metadata.collect_scenario_files(), set(mapped))
        for found in (modules(help_modules, mapped), found_tests):
            declared += found[0]
            declared_links += found[1]
    graph = build(declared, tagged, kinds, declared_links)
    graph["legacy"] = legacy_status(model.get("legacy", []))
    graph["root"] = str(ROOT)   # the view links a file to the editor by its absolute path
    return graph


def uses(graph: dict, target: str) -> list[dict]:
    """Every item that links to one item: the impact of changing it."""
    by_id = {i["id"]: i for i in graph["items"]}
    return [by_id[l["from"]] for l in graph["links"] if l["to"] == target]


def write_view(graph: dict, out: Path = OUT) -> Path:
    """The graph and its view: the view's page with the graph inlined, so it opens from MoonDeck or straight from disk."""
    out.mkdir(parents=True, exist_ok=True)
    data = json.dumps(graph, ensure_ascii=False, indent=1)
    (out / "graph.json").write_text(data, encoding="utf-8")
    page = VIEW.read_text(encoding="utf-8").replace("/*GRAPH*/null", data.replace("<", "\\u003c"))
    (out / "index.html").write_text(page, encoding="utf-8")
    return out / "index.html"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--uses", metavar="ID", help="list every item that links to this one")
    ap.add_argument("--json", action="store_true", help="print the graph as JSON")
    args = ap.parse_args()
    graph = collect(yaml.safe_load(METAMODEL.read_text(encoding="utf-8")))
    if args.json:
        print(json.dumps(graph, indent=1))
        return 0
    if args.uses:
        for i in uses(graph, args.uses):
            print(f"{i['kind']:6} {i['file']}:{i['line']}  {i['title']}")
        return 0
    rules = [i for i in graph["items"] if i["kind"] == "rule"]
    old = [l for l in graph["legacy"] if l["present"]]
    print(f"MoonModel: {len(graph['items'])} items, {len(graph['links'])} links; "
          f"{len(rules) - len(graph['uncovered'])} of {len(rules)} rules covered.")
    for u in graph["uncovered"]:
        print(f"  uncovered {u['id']}: needs {', '.join(u['missing'])}")
    for b in graph["broken"]:
        print(f"  broken    {b['from']} -> {b['to']}")
    for o in graph["outside"]:
        print(f"  outside   {o['file']}:{o['line']} -> {o['to']}: its folder is no kind in the metamodel")
    print(f"Old mechanisms still present: {len(old)} of {len(graph['legacy'])}, {sum(l['lines'] for l in old)} lines.")
    print(f"View: {write_view(graph).relative_to(ROOT)}")
    print("MOONDECK_VIEW: /api/moonmodel")
    return 0


if __name__ == "__main__":
    sys.exit(main())
