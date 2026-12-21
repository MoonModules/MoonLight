#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["pyyaml>=6", "markdown>=3"]
# ///
"""MoonModel, MoonLight's metadata model, built by tracing: every item the metamodel names, every link between them, and what is left uncovered.

Requirements tracing as OpenFastTrace teaches it. An item is declared where it lives: a rule is an architecture section that closes
with a `Needs:` line. A link is declared at the item it leaves, as an `@covers <id>` comment, so it has one home. This script reads
both, builds the graph, and reports four things: a link to an item that does not exist, a link the metamodel's relations do not
declare, a rule a needed kind does not cover, and the old mechanisms the model replaces that are still present ([metamodel.yaml](metamodel.yaml)). It writes the graph and its view,
`build/moonmodel/graph.json` and `build/moonmodel/index.html`, which MoonDeck's Model tab shows, and with `--site` the view the docs build publishes. It fails on nothing; v9 plan step 36 decides which findings fail a commit.

Usage:
  uv run moonmodel/moonmodel.py                                          # the summary, the graph and its view
  uv run moonmodel/moonmodel.py --uses rule:moonmodule#hot-path-discipline   # every item linking to one item
  uv run moonmodel/moonmodel.py --json                                   # the graph as JSON
  uv run moonmodel/moonmodel.py --site site/moonmodel                    # the view for the docs site, source linked on GitHub
"""
import argparse
import ast
import fnmatch
import importlib
import json
import os
import posixpath
import re
import subprocess
import sys
from datetime import datetime
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "moondeck" / "docs"))   # _test_metadata, the one parser of the test files, and _anchor, a heading's id
from _anchor import heading_id  # noqa: E402
import walk_status  # noqa: E402  the working tree as one git tree id, the stamp a change read compares
sys.path.insert(0, str(ROOT / "moondeck" / "report"))   # module_map, the modules' functions and dependencies
METAMODEL = Path(__file__).with_name("metamodel.yaml")
VIEW = Path(__file__).with_name("view.html")
OUT = ROOT / "build" / "moonmodel"

TAG = re.compile(r"^\s*(?:#|//+)\s*@covers\s+(.+?)\s*$")   # a comment that is the tag alone, in any language here
HEADING = re.compile(r"^(#{2,6})\s+(.+?)\s*#*\s*$")
NEEDS = re.compile(r"^Needs:\s*(.+?)\.?\s*$")
QUOTED = re.compile(r'"((?:[^"\\]|\\.)+)"')
INCLUDE = re.compile(r'^\s*#\s*include\s+"([^"]+)"', re.M)
DOC_BLOCK = re.compile(r"(?:^[ \t]*///.*\n)+", re.M)   # a run of `///` lines, a header's description the first that is no tag
DECLARATION = re.compile(r"^\s*(?:class|struct|template|inline|enum|using|constexpr)\b", re.M)   # where a header's code starts, its namespace only the wrapper
DEFINES = re.compile(r"^\s*(?:class|struct)\s+(\w+)\b(?!\s*;)", re.M)   # a class or struct defined here, a forward declaration left out
XREF = re.compile(r"@xref\{([^|}]*)\|?([^}]*)\}")   # @xref{anchor|label}, read as its label
NOT_PROSE = re.compile(r"\s|(?:[-*+]|\d+[.)])\s|[|>]|```")   # a paragraph opening indented (a list item's continuation), as a list item (marker, then a space), a table, a quote or code
RULE_LINK = re.compile(r"([\w./-]+\.md)#([\w-]+)")   # a link to a page's section, a rule when that section states one
SCRIPT = re.compile(r"(?<![\w/])((?:moondeck|moonmodel)/[\w./-]+\.py)\b")   # a MoonDeck script, by its path from the repository root


def rules_in(text: str, page: str) -> list[dict]:
    """The rules one architecture page declares: each section that closes with a `Needs:` line, with the page's title, the section's
    first prose paragraph as its description (a list, a table or code is no description) and, for a subsection, the section it stands in."""
    rules, heading, line_of, outer, level, para, ended = [], None, 0, None, 0, [], False
    title = next((line[2:].strip() for line in text.splitlines() if line.startswith("# ")), page)
    for n, line in enumerate(text.splitlines(), 1):
        if m := HEADING.match(line):
            level, heading, line_of, para, ended = len(m.group(1)), m.group(2), n, [], False
            outer = heading if level == 2 else outer
        elif (m := NEEDS.match(line)) and heading:
            rules.append({"id": f"rule:{page}#{heading_id(heading)}", "kind": "rule", "title": heading, "line": line_of,
                          "page": page, "page_title": title, "section": outer if level > 2 else None, "about": " ".join(p.strip() for p in para),
                          "needs": [k.strip() for k in m.group(1).split(",") if k.strip()]})
        elif line.strip() and not ended:
            para.append(line.rstrip() if not para else line.strip())   # the first line keeps its indent for NOT_PROSE
        else:
            ended = ended or bool(para)
            if para and NOT_PROSE.match(para[0]):
                para, ended = [], False   # the next paragraph may be prose
    return rules


def title_after(lines: list[str], i: int) -> str:
    """What a tag sits on: the first line below it that is code, its first quoted string when it has one, as a test's name or a rule's label is."""
    for line in lines[i + 1:]:
        s = line.strip()
        if s and not s.startswith(("#", "//")):
            m = re.match(r"(?:async\s+)?def\s+(\w+)", s) or QUOTED.search(s)   # a Python function's own name, else the first quoted one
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


def build(declared: list[dict], tagged: dict[str, str], kinds: dict, declared_links: list[dict] | None = None,
          relations: list[dict] | None = None) -> dict:
    """The graph from the declared items, their links and the tagged files' text: items, links, broken links and uncovered items.
    Given the metamodel's relations, each carries its count of links, and a link none of them declares is undeclared."""
    items = {d["id"]: d for d in declared}
    named = {(d["kind"], d["file"], d["title"]): d["id"] for d in declared if d.get("file")}   # a tag on a declared item leaves that item
    per_file = {}   # a file declared as one item of its kind, a test file, takes every tag written in it
    for d in declared:
        if d.get("file"):
            per_file.setdefault((d["kind"], d["file"]), []).append(d["id"])
    tags, outside = list(declared_links or []), []
    for path, text in sorted(tagged.items()):
        kind = kind_of(path, kinds)
        for line, target, title in tags_in(text):
            if kind is None:
                outside.append({"file": path, "line": line, "to": target})
                continue
            # the declared item the tag's next line names in its file, a check rule by its label; else an item named by its place
            only = per_file.get((kind, path), [])
            source = named.get((kind, path, title)) or (only[0] if len(only) == 1 else f"{kind}:{path}:{line}")
            items.setdefault(source, {"id": source, "kind": kind, "title": title or path, "file": path, "line": line})
            tags.append({"from": source, "to": target, "rel": "covers"})
    tags = list({(t["from"], t["rel"], t["to"]): t for t in tags}.values())   # a link two places declare counts once
    links = [t for t in tags if t["from"] in items and t["to"] in items]
    broken = [t for t in tags if t["from"] not in items or t["to"] not in items]
    uncovered = []
    for r in (d for d in declared if "needs" in d):
        have = {items[l["from"]]["kind"] for l in links if l["to"] == r["id"]}
        if missing := [k for k in r["needs"] if k not in have]:
            uncovered.append({"id": r["id"], "missing": missing, "unknown": [k for k in missing if k not in kinds]})
    graph = {"kinds": {k: {"title": v.get("title", k), "about": v.get("about", "")} for k, v in kinds.items()}, "items": list(items.values()), "links": links,
             "broken": broken, "outside": outside, "uncovered": uncovered}
    if relations is not None:
        def triple(link: dict) -> tuple:
            return items[link["from"]]["kind"], link["rel"], items[link["to"]]["kind"]
        count = {}
        for l in links:
            count[triple(l)] = count.get(triple(l), 0) + 1
        declared_rels = {(r["from"], r["rel"], r["to"]) for r in relations}
        graph["relations"] = [{**r, "links": count.get((r["from"], r["rel"], r["to"]), 0)} for r in relations]
        graph["undeclared"] = [l for l in links if triple(l) not in declared_rels]
    return graph


def class_id(cls: str, m: dict) -> str:
    """A class's item id: a registered type is a module, any other class in the tree a base."""
    return f"module:{cls}" if m["type"] else f"base:{cls}"


def modules(help_modules: dict, mapped: dict, sources: dict[str, str] | None = None) -> tuple[list, list]:
    """The module and base class items: a module's help from help.json, each one's description from its class's doc comment in `sources`,
    its functions and size from the module map, the modules it names, and the base it extends, so the items form the class tree from
    MoonModule down."""
    items, links = [], []
    for cls, m in mapped.items():
        h = help_modules.get(cls, {})
        me = class_id(cls, m)
        header = next((f for f in m["files"] if f.endswith(".h")), "")
        items.append({"id": me, "kind": me.split(":")[0], "title": cls, "role": m.get("role", ""), "line": 1, "chain": m["chain"], "top": m.get("top"),
                      "file": header, "about": described((sources or {}).get(header, ""), cls),
                      "help": {k: h[k] for k in ("line", "summary", "guide", "controls", "image", "doc", "source") if k in h},
                      **{k: m[k] for k in ("size", "complexity", "most_complex", "overrides", "additions", "files")}})
        links += [{"from": me, "to": f"module:{o}", "rel": "names"} for o in m["names"]]
        if m.get("contained_by"):   # the device's tree, a link from the container to what stands in it
            links.append({"from": f"module:{m['contained_by']}", "to": me, "rel": "contains"})
        if m["chain"] and m["chain"][0] in mapped:
            links.append({"from": me, "to": class_id(m["chain"][0], mapped[m["chain"][0]]), "rel": "extends"})
    return items, links


def tests(units: list[dict], scenarios: list[dict], known: dict, root: Path = ROOT) -> tuple[list, list]:
    """The test items, one per unit test file and scenario, and their links to the modules and base classes they exercise, the first their
    primary; `known` gives each class's item id. Read through the test parser's `@module` and `@also` until v9 moves them onto `@covers`
    (v9 plan step 36). A subject `known` holds by its name, or else by its squashed name, links; one it does not hold, a test's own helper,
    stays on the test as a subject."""
    items, links = [], []
    find = lambda s: known.get(s) or known.get(squash(s))
    for t in units + scenarios:
        rel = t["path"].relative_to(root).as_posix()
        unit = "cases" in t
        subjects = ([t["module"]] if t["module"] else []) + t["also"]
        items.append({"id": f"test:{rel}", "kind": "test", "file": rel, "line": 1,
                      "title": t["path"].stem.removeprefix("unit_" if unit else "scenario_").replace("_", " "),
                      "about": (t.get("file_description") if unit else t.get("description")) or "",
                      "cases": [{"name": n, "line": ln, "desc": d} for (n, d), ln in zip(t["cases"], t["case_lines"])] if unit
                      else [{"name": s["name"], "line": 0, "desc": s.get("description") or ""} for s in t["steps"]],
                      "subjects": [s for s in subjects if not find(s)]})
        links += [{"from": f"test:{rel}", "to": find(m), "rel": "covers", "primary": i == 0}
                  for i, m in enumerate(subjects) if find(m)]
    return items, links


def components(sources: dict[str, str], owner: dict[str, str]) -> tuple[list, list, dict]:
    """The components, Lakos' physical unit of C++: a header under src/ with the .cpp of the same name beside it, each one a module's files
    do not hold. `sources` maps each source file to its text, `owner` a module's or base class's file to its item. Returns the items, the
    `includes` links from a module, base class or component to each component it includes, and each name a test may give to its subject,
    the header's name and every class it defines, mapped to the item holding it (a name two headers define is left out)."""
    headers = [f for f in sources if f.endswith((".h", ".hpp"))]
    unit = dict(owner)
    items = []
    for h in sorted(headers):
        if h in owner:
            continue
        me, pair = f"component:{h}", h.rsplit(".", 1)[0] + ".cpp"
        items.append({"id": me, "kind": "component", "title": Path(h).stem, "file": h, "line": 1, "about": described(sources[h], Path(h).stem),
                      "files": [h] + ([pair] if pair in sources else [])})
        unit[h] = me
        if pair in sources:
            unit[pair] = me
    links = set()
    for f, text in sources.items():
        if f not in unit:
            continue   # a .cpp with no header of its name: a platform's implementation or the entry point
        for inc in INCLUDE.findall(text):
            target = next((t for t in (f"src/{inc}", (Path(f).parent / inc).as_posix()) if t in unit), None)
            if target and unit[target].startswith("component:") and unit[target] != unit[f]:
                links.add((unit[f], unit[target]))
    names, seen = {}, {}
    for h in headers:
        names[Path(h).stem] = unit[h]
        for cls in DEFINES.findall(sources[h]):
            seen.setdefault(cls, set()).add(unit[h])
    for cls, where in seen.items():
        if cls not in names and len(where) == 1:
            names[cls] = next(iter(where))
    return items, [{"from": a, "to": b, "rel": "includes"} for a, b in sorted(links)], {squash(n): u for n, u in names.items()}


def described(text: str, stem: str) -> str:
    """A header's description, the first paragraph of its doc comment: the comment on the class the header is named for, else the one
    that opens the file, before its first declaration; with both missing, the description is empty."""
    first = DECLARATION.search(text)
    blocks = [b for b in DOC_BLOCK.finditer(text) if not b.group().lstrip("/ ").startswith("@")]
    named = next((b for b in blocks if re.match(rf"\s*(?:template\s*<[^>]*>\s*)?(?:class|struct)\s+{re.escape(stem)}\b", text[b.end():], re.I)), None)
    opening = next((b for b in blocks if not first or b.start() < first.start()), None)
    block = (named or opening).group() if named or opening else ""
    lines = [l.strip()[3:].strip() for l in block.split("\n///\n")[0].splitlines()]
    lines = lines[:next((i for i, l in enumerate(lines) if l.startswith("@")), len(lines))]   # the paragraph ends at its first tag
    return XREF.sub(lambda m: m.group(2) or m.group(1), " ".join(lines)).strip()


def squash(name: str) -> str:
    """A name as a test's subject may spell it: case and underscores aside, so `PsramRule` finds psram_rule.h and `sha1` Sha1.h."""
    return name.replace("_", "").lower()


def check_rules(checks: dict[str, str], rule_pages: list[str], anchors: dict[str, bool] | None = None) -> tuple[list, list]:
    """The rules the checks hold, each check's `rules()` (SARIF's reportingDescriptor), an item check:<check>/<rule> with its reason, fix
    and standard, at the line its label first stands on. `checks` maps a check's path to its text, `anchors` each heading of a rule page
    (<page>#<anchor>) to whether it states a rule. A standard naming a rule links the check rule to it, and one naming no heading is a
    broken link; a standard naming a section that states no rule, or a page alone, stays on the item as its text."""
    sys.path.insert(0, str(ROOT / "moondeck" / "check"))
    items, links = [], []
    for path, text in sorted(checks.items()):
        check = Path(path).stem
        try:
            held = getattr(importlib.import_module(check), "rules", None)
            found = held() if held else {}
        except Exception as e:   # a check that fails to load shows on its own item rather than stopping the model
            items.append({"id": f"check:{check}", "kind": "check", "title": check, "check": check, "file": path, "line": 1,
                          "about": f"Its rules() fails: {type(e).__name__}: {e}", "fix": "", "standard": ""})
            continue
        for rule, d in found.items():
            me = f"check:{check}/{rule}"
            line = next((n for n, s in enumerate(text.splitlines(), 1) if f'"{rule}"' in s), 1)
            items.append({"id": me, "kind": "check", "title": rule, "check": check, "file": path, "line": line,
                          "about": d.get("reason", ""), "fix": d.get("fix", ""), "standard": d.get("standard", "")})
            page, _, slug = d.get("standard", "").partition("#")
            if slug and any(fnmatch.fnmatch(page, g) for g in rule_pages) and (anchors or {}).get(f"{Path(page).stem}#{slug}", True):
                links.append({"from": me, "to": f"rule:{Path(page).stem}#{slug}", "rel": "covers"})
    return items, links


def processes(stages: dict[str, str], scripts: dict[str, str], rules: dict[str, str] | None = None) -> tuple[list, list]:
    """The MoonWalk processes and their steps, and the scripts: a process contains its steps, a step runs the script its action runs and
    names the ones its text mentions, so a script that is gone shows as a broken link. A step covers each rule its text links, the review
    a standard's rule needs (`rules` maps a rule's <file>#<anchor> to its id, a link read from docs/ as the site resolves it). `stages`
    maps a stage file to its text, `scripts` a script to its text, whose docstring's first paragraph describes it."""
    items = [{"id": f"script:{s}", "kind": "script", "title": Path(s).name, "file": s, "line": 1, "about": docstring(text)} for s, text in scripts.items()]
    links = []
    for order, (path, text) in enumerate(sorted(stages.items())):
        stage, lines = yaml.safe_load(text) or {}, text.splitlines()
        at = lambda key, start=0: next((n + 1 for n in range(start, len(lines)) if re.match(rf"\s*-\s*id:\s*{re.escape(key)}\s*$", lines[n])), 1)
        for p in stage.get("processes") or []:
            me, line = f"process:{p['id']}", at(p["id"])
            items.append({"id": me, "kind": "process", "title": p.get("title", p["id"]), "file": path, "line": line,
                          "stage": stage.get("stage", ""), "stage_order": order, "about": p.get("goal", "")})
            for st in (s for s in p.get("steps") or [] if "id" in s):
                step = f"step:{p['id']}/{st['id']}"
                items.append({"id": step, "kind": "step", "title": st.get("say", st["id"]), "file": path, "line": at(st["id"], line),
                              "about": st.get("detail", "")})
                links.append({"from": me, "to": step, "rel": "contains"})
                run = (st.get("when") or {}).get("run")
                ran = SCRIPT.findall(" ".join(filter(None, (run.get("script"), run.get("command"))))) if isinstance(run, dict) else []
                text = yaml.safe_dump(st)
                named = SCRIPT.findall(text)
                links += [{"from": step, "to": f"script:{s}", "rel": "runs"} for s in dict.fromkeys(ran)]
                links += [{"from": step, "to": f"script:{s}", "rel": "names"} for s in dict.fromkeys(named) if s not in ran]
                cited = [(rules or {}).get(f"{posixpath.normpath('docs/' + page)}#{slug}") for page, slug in RULE_LINK.findall(text)]
                links += [{"from": step, "to": r, "rel": "covers"} for r in dict.fromkeys(cited) if r]
    return items, links


def docstring(text: str) -> str:
    """A Python file's description: its docstring's first paragraph, empty for a file that has none or does not parse."""
    try:
        doc = ast.get_docstring(ast.parse(text)) or ""
    except (SyntaxError, ValueError):
        return ""
    return " ".join(doc.split("\n\n")[0].split())


def tracked(patterns: list[str]) -> list[str]:
    """The repository's files under the given folders or globs, tracked or new and not ignored, so an item is seen before its commit."""
    cmd = ["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard", "--", *patterns]
    out = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, check=True).stdout
    return sorted({p for p in out.split("\0") if p and (ROOT / p).is_file()})


def collect(model: dict) -> dict:
    """Read the repository: the rules from their pages, the tags from every file a kind lives in, the old mechanisms' state."""
    kinds = model["kinds"]
    rules, anchors = [], {}
    nav = (ROOT / "mkdocs.yml").read_text(encoding="utf-8")   # the pages in the order the site's navigation gives them
    rule_pages = kinds["rule"]["pages"]
    for path in tracked(rule_pages):
        if any(fnmatch.fnmatch(path, g) for g in rule_pages):
            text, order = (ROOT / path).read_text(encoding="utf-8"), nav.find(path.removeprefix("docs/"))
            anchors.update({f"{Path(path).stem}#{heading_id(m.group(2))}": False for line in text.splitlines() if (m := HEADING.match(line))})
            for r in rules_in(text, Path(path).stem):
                rules.append({**r, "file": path, "page_order": order if order >= 0 else len(nav)})
                anchors[r["id"].removeprefix("rule:")] = True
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
        mapped = module_map.repo_map()
        if mapped is None:   # lizard failed: no module data, which is a broken run rather than a repository with no modules
            raise RuntimeError("the module map is unavailable: lizard produced no measurement")
        help_modules = json.loads((ROOT / "docs" / "help" / "help.json").read_text(encoding="utf-8"))["modules"]
        known = {cls: class_id(cls, m) for cls, m in mapped.items()}
        owner = {f: known[cls] for cls, m in mapped.items() for f in m["files"]}
        sources = {f: (ROOT / f).read_text(encoding="utf-8") for f in tracked(["src/"]) if f.endswith((".h", ".hpp", ".cpp"))}
        found_components = components(sources, owner)
        known = {**found_components[2], **known}   # a test's subject: a module or base class by its class, else a component by a name it holds
        found_tests = tests(_test_metadata.collect_unit_files(), _test_metadata.collect_scenario_files(), known)
        stages = {path: (ROOT / path).read_text(encoding="utf-8") for path in tracked(["moonwalk/*.yaml"])}
        scripts = {path: (ROOT / path).read_text(encoding="utf-8") for path in tracked(["moondeck/*.py", "moondeck/**/*.py", "moonmodel/*.py"])}
        walked = processes(stages, scripts, {f"{r['file']}#{r['id'].partition('#')[2]}": r["id"] for r in rules})
        checks = {path: (ROOT / path).read_text(encoding="utf-8") for path in tracked(["moondeck/check/check_*.py"])}
        found_checks = check_rules(checks, rule_pages, anchors)
        for found in (modules(help_modules, mapped, sources), found_components[:2], found_tests, walked, found_checks):
            declared += found[0]
            declared_links += found[1]
    graph = build(declared, tagged, kinds, declared_links, model.get("relations", []))
    graph["legacy"] = legacy_status(model.get("legacy", []))
    graph["root"] = str(ROOT)   # the view links a file to the editor by its absolute path
    return graph


def uses(graph: dict, target: str) -> list[dict]:
    """Every item that links to one item: the impact of changing it."""
    by_id = {i["id"]: i for i in graph["items"]}
    return [by_id[l["from"]] for l in graph["links"] if l["to"] == target]


def impact(graph: dict, files: list[str]) -> dict:
    """What a change touches, change-impact analysis as requirements tracing teaches it: each changed file's items, and the items linking
    to them, the direct dependents (a core header's whole closure would light most of the model). An item owns its `file` and every file
    it lists in `files`, as a module split over several sources; a source file with no item of its own belongs to its header's, the pair
    Lakos counts as one physical unit."""
    by_file: dict[str, list[str]] = {}
    for i in graph["items"]:
        for f in dict.fromkeys([i.get("file"), *i.get("files", [])]):
            by_file.setdefault(f, []).append(i["id"])
    def items_of(f: str) -> list[str]:
        own = by_file.get(f, [])
        stem, ext = posixpath.splitext(f)
        return own or ([i for h in (".h", ".hpp") for i in by_file.get(stem + h, [])] if ext in (".cpp", ".c") else [])
    files_items = [{"file": f, "items": items_of(f)} for f in files]
    changed = {i for f in files_items for i in f["items"]}
    affected = sorted({l["from"] for l in graph["links"] if l["to"] in changed} - changed)
    return {"files": files_items, "changed": sorted(changed), "affected": affected}


def trace() -> dict:
    """The model as the tree holds it now: the metamodel read and the repository traced against it."""
    tree = walk_status.tree_now()   # taken before the trace reads, so a file saved while it reads makes the next change read build again
    graph = collect(yaml.safe_load(METAMODEL.read_text(encoding="utf-8")))
    graph["built"] = datetime.now().isoformat(timespec="seconds")   # the build a page and the change it reads must share
    graph["tree"] = tree   # the working tree this graph was traced from
    return graph


def write_view(graph: dict, out: Path = OUT, with_json: bool = True) -> Path:
    """The graph and its view: the view's page with the graph inlined, so it opens from MoonDeck or straight from disk; `graph.json` beside it for a script."""
    out.mkdir(parents=True, exist_ok=True)
    data = json.dumps(graph, ensure_ascii=False, indent=1)
    page = VIEW.read_text(encoding="utf-8").replace("/*GRAPH*/null", data.replace("<", "\\u003c"))
    _publish(out / "index.html", page)   # the page first: a change read sees the new graph only once its page is there to reload onto
    if with_json:
        _publish(out / "graph.json", data)
    return out / "index.html"


def _publish(path: Path, text: str) -> None:
    """Write `path` whole or not at all, through a file beside it and a rename, so a reader mid-build reads the last build."""
    tmp = path.with_name(f".{path.name}.{os.getpid()}.tmp")
    try:
        tmp.write_text(text, encoding="utf-8")
        os.replace(tmp, path)
    except BaseException:
        tmp.unlink(missing_ok=True)
        raise


def for_site(graph: dict, out: Path) -> Path:
    """The view as the docs site publishes it: source files linked on GitHub at the branch being documented, the docs build's own
    rule, and no path of the machine that built it."""
    import mkdocs_hooks   # moondeck/docs: the blob URL the site's other source links use
    return write_view({**graph, "root": "", "site": {"blob": mkdocs_hooks.BLOB_BASE}}, out, with_json=False)   # the page carries the graph


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--uses", metavar="ID", help="list every item that links to this one")
    ap.add_argument("--json", action="store_true", help="print the graph as JSON")
    ap.add_argument("--site", metavar="DIR", type=Path, help="write the view for the docs site into DIR, its files linked on GitHub")
    args = ap.parse_args()
    try:
        graph = trace()
    except RuntimeError as e:   # the last good view stays in place
        print(f"MoonModel: {e}", file=sys.stderr)
        return 1
    if args.json:
        print(json.dumps(graph, indent=1))
        return 0
    if args.site:
        print(f"View: {for_site(graph, args.site)}")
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
    for u in graph["undeclared"]:
        print(f"  undeclared {u['from']} -{u['rel']}-> {u['to']}: no relation in the metamodel allows it")
    for o in graph["outside"]:
        print(f"  outside   {o['file']}:{o['line']} -> {o['to']}: its folder is no kind in the metamodel")
    print(f"Old mechanisms still present: {len(old)} of {len(graph['legacy'])}, {sum(l['lines'] for l in old)} lines.")
    print(f"View: {write_view(graph).relative_to(ROOT)}")
    print("MOONDECK_VIEW: /api/moonmodel")
    return 0


if __name__ == "__main__":
    sys.exit(main())
