#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# ///
"""Map every registered module type: what it adds beyond `MoonModule`, how large and complex it is, and which other module types it names and is named by.

The architecture asks two things of a module: its additions are textbook, and it stands as alone as it can, so adding or removing one is one registration line. This report reads both from the code, top down: the factory's registrations in `src/module_types.cpp`, each class's own files, then what is in them.

- **A module's files** are the header that defines its class, and every `.cpp` that defines one of its members.
- **Size** is its code lines, comments and blank lines left out; **most complex** is its function with the highest cyclomatic complexity, from the lizard run check_code owns.
- **Adds** counts the public member functions its class declares beyond its overrides: a token read of the class body, so a macro-built declaration can escape it.
- **Names** lists the other module types its code mentions, comments and strings left out; **named by** is the reverse. A base class is no module type, so a module's base never counts.
- **Where it stands** in the device's tree, the Composite pattern: a top-level module is one `main.cpp` creates (its place in that order kept), a wired child is one the boot table in `src/module_types.cpp` puts in its parent, and every other module goes in the container whose `acceptsChildRoles()` takes its `role()`, read from its class or the nearest base declaring one.
- **Chain** is the line of base classes a module derives from, nearest first, up to `MoonModule`: each step the base that leads there, a mixin such as `ListSource` left aside. Every base class in a chain gets an entry of its own, its type empty, with its files and functions.

Usage:
  uv run moondeck/report/module_map.py             # the map as a table, largest first
  uv run moondeck/report/module_map.py --json      # the map as JSON
  uv run moondeck/report/module_map.py --sort names   # or size, complexity, adds, named-by
"""
import argparse
import json
import re
import sys
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "moondeck" / "check"))
import check_code  # noqa: E402  lizard's run and the comment stripper, one home each

MODULE_TYPES_CPP = ROOT / "src" / "module_types.cpp"
_REGISTER_RE = re.compile(r'registerType<mm::(\w+)>\("([^"]+)"')
_ACCESS_RE = re.compile(r"^\s*(public|protected|private)\s*:")
# A member function declaration: a return type, a name and its opening parenthesis, then no `override` before its end.
_FUNCTION_RE = re.compile(r"^\s*(?:(?:static|virtual|inline|constexpr|explicit|\[\[nodiscard\]\])\s+)*[\w:<>,*& ]+?[\s*&]\b(\w+)\s*\(")
_DESTRUCTOR_RE = re.compile(r"^\s*(?:virtual\s+)?(~\w+)\s*\(")   # a destructor has no return type for _FUNCTION_RE to read
_DEFINES_RE = re.compile(r"(?<!<)(?<!<\s)(?<!,)(?<!,\s)\b(?:class|struct)\s+(\w+)\b[^;{]*\{")   # a class a header defines with a body, its template parameters left out
_MEMBER_DEF_RE = re.compile(r"^(?:[\w:<>,*&]+[ \t]+)*(\w+)::~?\w+\s*\(", re.M)   # a member defined at the start of its line, not a call inside a body
_DERIVES_RE = re.compile(r"\b(?:class|struct)\s+(\w+)\s*(?:final\s*)?:\s*([^{;]*)\{")   # a class and its base list
_TOP_RE = re.compile(r'\btop\("(\w+)"\)')   # main.cpp's top-level modules, in creation order
_BOOT_RE = re.compile(r'\{"(\w+)",\s*"(\w+)"')   # a boot table row with a parent type and a child type
_ACCEPTS_RE = re.compile(r'acceptsChildRoles\(\)[^{]*\{\s*return\s*"([^"]*)"')
_ROLE_RE = re.compile(r"ModuleRole\s+role\(\)[^{]*\{\s*return\s+ModuleRole::(\w+)")
_NOT_A_FUNCTION = {"if", "for", "while", "switch", "return", "sizeof", "static_assert", "decltype"}

SORTS = {
    "size": lambda m: m["size"],
    "complexity": lambda m: m["complexity"],
    "adds": lambda m: m["adds"],
    "names": lambda m: len(m["names"]),
    "named-by": lambda m: len(m["named_by"]),
}


def registrations(text: str) -> list:
    """Every (class, type name) the factory registers, in registration order."""
    return _REGISTER_RE.findall(text)


def class_body(code: str, cls: str) -> str | None:
    """The body of `cls`'s definition in comment-free code, braces matched; None when the code only declares it."""
    m = re.search(rf"\b(class|struct)\s+{cls}\b[^;{{]*\{{", code)
    if not m:
        return None
    depth, i = 1, m.end()
    while i < len(code) and depth:
        depth += {"{": 1, "}": -1}.get(code[i], 0)
        i += 1
    return ("private:\n" if m.group(1) == "class" else "public:\n") + code[m.end():i - 1]


def members(body: str) -> dict:
    """A class body's member functions at its own brace level: the base functions it overrides, at any access, and the public ones it adds."""
    out, access, depth = {"overrides": [], "additions": []}, "public", 0
    for line in body.split("\n"):
        if depth == 0:
            if a := _ACCESS_RE.match(line):
                access = a.group(1)
            elif d := _DESTRUCTOR_RE.match(line):
                if "override" in line:   # a destructor counts as an override alone
                    out["overrides"].append(d.group(1))
            elif (f := _FUNCTION_RE.match(line)) and f.group(1) not in _NOT_A_FUNCTION:
                if "override" in line:
                    out["overrides"].append(f.group(1))
                elif access == "public":
                    out["additions"].append(f.group(1))
        depth += line.count("{") - line.count("}")
    return out


def public_additions(body: str) -> int:
    """How many public member functions a class body declares beyond its overrides, at its own brace level."""
    return len(members(body)["additions"])


def code_of(path: Path) -> str:
    """A file's code, comments cut and literals emptied, as check_code reads it."""
    return "\n".join(check_code._code_lines(path.read_text(encoding="utf-8", errors="replace").splitlines()))


def module_files(classes: list, sources: dict) -> dict:
    """Each class's files: the header defining it, and every .cpp defining one of its members, a definition starting its line where a call sits indented in a body."""
    files, wanted = defaultdict(list), set(classes)
    for rel, code in sources.items():   # each file read once for the classes it defines, not once per class
        found = set(_DEFINES_RE.findall(code)) if rel.endswith(".h") else set(_MEMBER_DEF_RE.findall(code)) if rel.endswith(".cpp") else set()
        for cls in sorted(found & wanted):
            files[cls].append(rel)
    return files


def class_bases(sources: dict) -> dict:
    """Each class the headers define with the base classes it names, in order, namespaces and template arguments dropped."""
    out = {}
    for rel, code in sources.items():
        if rel.endswith(".h"):
            for cls, bases in _DERIVES_RE.findall(code):
                names, depth, part = [], 0, ""
                for c in bases + ",":   # split at the commas outside a template's angle brackets
                    depth += {"<": 1, ">": -1}.get(c, 0)
                    if c == "," and depth == 0:
                        if m := re.search(r"(?:\w+::)*(\w+)\s*(?:<|$)", part.strip()):
                            names.append(m.group(1))
                        part = ""
                    else:
                        part += c
                out.setdefault(cls, names)
    return out


def chain(cls: str, bases: dict, root: str = "MoonModule") -> list:
    """The bases `cls` derives from, nearest first, up to `root`: each step the first base that leads there, else the first base."""
    def reaches(c, seen=()):
        return c == root or any(reaches(b, seen + (c,)) for b in bases.get(c, []) if b not in seen)
    out, c = [], cls
    while (options := [b for b in bases.get(c, []) if b not in out and b != cls]):
        c = next((b for b in options if reaches(b)), options[0])
        out.append(c)
        if c == root:
            break
    return out


def build_map(regs: list, sources: dict, funcs: list) -> dict:
    """The map, one entry per registered class and per base class in their chains, from the registrations, every source file's code and lizard's functions."""
    classes = [cls for cls, _ in regs]
    bases = class_bases(sources)
    chains = {cls: chain(cls, bases) for cls in classes}
    base_classes = sorted({b for c in chains.values() for b in c} - set(classes))
    files = module_files(classes + base_classes, sources)
    by_file = defaultdict(list)
    for f in funcs:
        by_file[f["file"]].append(f)
    out = {}
    for cls, type_name in regs + [(b, "") for b in base_classes]:
        own = files.get(cls, [])
        code = "\n".join(sources[rel] for rel in own)
        header = next((sources[rel] for rel in own if rel.endswith(".h")), "")
        body = class_body(header, cls) or ""
        top = max((f for rel in own for f in by_file[rel]), key=lambda f: f["ccn"], default=None)
        measured = defaultdict(list)   # each name's measurements in source order, so the k-th overload declared takes the k-th measured
        for f in sorted((f for rel in own for f in by_file[rel]), key=lambda f: (f["file"], f.get("start", 0))):
            measured[f["name"].split("::")[-1]].append(f["ccn"])
        found = members(body)
        additions = [n for n in found["additions"] if n != cls]   # a constructor is no addition
        nth, ccns = Counter(), []
        for n in additions:
            ccns.append(measured[n][min(nth[n], len(measured[n]) - 1)] if measured[n] else 0)
            nth[n] += 1
        out[cls] = {
            "type": type_name,
            "files": own,
            "size": sum(1 for line in code.split("\n") if line.strip()),
            "complexity": top["ccn"] if top else 0,
            "most_complex": top["name"].split("::")[-1] if top else "",
            "adds": len(additions),
            "overrides": found["overrides"],
            "additions": [{"name": n, "complexity": c} for n, c in zip(additions, ccns)],
            "names": sorted(o for o in classes if o != cls and re.search(rf"\b{o}\b", code)) if type_name else [],
            "chain": chains.get(cls) or chain(cls, bases),
        }
    for cls, m in out.items():
        m["named_by"] = sorted(o for o, n in out.items() if cls in n["names"])
    return out


def place(mapped: dict, main_cpp: str, types_cpp: str, raw: dict) -> None:
    """Give each entry its role, its place among the top-level modules (None below the top) and the container it stands in, from the
    raw text of main.cpp, module_types.cpp and the headers, whose string literals name the types and roles."""
    cls_of = {m["type"]: c for c, m in mapped.items() if m["type"]}
    header = lambda c: next((raw[f] for f in mapped[c]["files"] if f.endswith(".h") and f in raw), "")

    def role(c):
        for k in (c, *mapped[c]["chain"]):
            if k in mapped and (r := _ROLE_RE.search(header(k))):
                return r.group(1).lower()
        return "generic"

    top = [cls_of[t] for t in _TOP_RE.findall(main_cpp) if t in cls_of]
    table_text = types_cpp.split("kBootModules[]", 1)[-1].split("};", 1)[0]
    parent = {cls_of[c]: cls_of[p] for p, c in _BOOT_RE.findall(table_text) if p in cls_of and c in cls_of}
    takes = {r.strip(): c for c in mapped if (a := _ACCEPTS_RE.search(header(c))) for r in a.group(1).split(",") if r.strip()}
    for c, m in mapped.items():
        m["role"] = role(c)
        m["top"] = top.index(c) if c in top else None
        m["contained_by"] = None if not m["type"] or c in top else parent.get(c) or takes.get(m["role"])


def table(mapped: dict, sort: str) -> str:
    """The map as a markdown table, sorted by one column, largest first."""
    rows = ["| Module | Size | Most complex | Adds | Names | Named by | Files |", "|--|--:|--|--:|--|--:|--|"]
    for cls, m in sorted(((c, m) for c, m in mapped.items() if m["type"]), key=lambda kv: -SORTS[sort](kv[1])):
        rows.append(f"| {cls} | {m['size']} | {m['most_complex']} {m['complexity']} | {m['adds']} | "
                    f"{', '.join(m['names']) or '-'} | {len(m['named_by'])} | {', '.join(f.removeprefix('src/') for f in m['files'])} |")
    return "\n".join(rows)


def repo_map() -> dict | None:
    """The map of this repository's modules, or None when lizard cannot run."""
    regs = registrations(MODULE_TYPES_CPP.read_text(encoding="utf-8"))
    sources = {p.relative_to(ROOT).as_posix(): code_of(p) for p in sorted((ROOT / "src").rglob("*"))
               if p.suffix in (".h", ".cpp") and "ui" not in p.relative_to(ROOT).parts}
    funcs = check_code.measure(targets=sorted(sources))
    if funcs is None:
        return None
    mapped = build_map(regs, sources, funcs)
    raw = {f: (ROOT / f).read_text(encoding="utf-8") for m in mapped.values() for f in m["files"] if f.endswith(".h")}
    place(mapped, (ROOT / "src" / "main.cpp").read_text(encoding="utf-8"), MODULE_TYPES_CPP.read_text(encoding="utf-8"), raw)
    return mapped


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--json", action="store_true", help="print the map as JSON")
    ap.add_argument("--sort", choices=sorted(SORTS), default="size", help="the column the table sorts by")
    args = ap.parse_args()
    mapped = repo_map()
    if mapped is None:
        return 1
    print(json.dumps(mapped, indent=1) if args.json else table(mapped, args.sort))
    return 0


if __name__ == "__main__":
    sys.exit(main())
