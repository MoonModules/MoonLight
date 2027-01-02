#!/usr/bin/env python3
# /// script
# requires-python = ">=3.10"
# dependencies = ["libclang>=18"]
# ///
"""Generate help.json, the help the app shows per module and per control.

The header is the source: clang's AST attaches each `///` comment to its declaration, so a module's help is its class comment and a control's help is the comment on the member its `add…` call publishes. libclang (the LLVM project's Python bindings) reads the registry's translation unit, `src/module_types.cpp`, which includes every registered module, in about a second, with no build: the registry needs only its include paths.

Usage:
    uv run moondeck/docs/gen_help.py                 # writes docs/help/help.json
    uv run moondeck/docs/gen_help.py --ref v6.1.0 --out <dir>/help.json   # links at that tag
"""

import argparse
import json
import os
import re
import subprocess
import sys
import unicodedata
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT / "moondeck" / "check"))
sys.path.insert(0, str(ROOT / "moondeck" / "docs"))


SITE = "https://moonmodules.org/MoonLight/"
REPO = "https://github.com/MoonModules/MoonLight/blob/"
REGISTRY = "src/module_types.cpp"
CATALOG = ROOT / "docs" / "moonmodules"
# In the docs tree, so every docs deploy publishes it at <site>/help/help.json, and committed, so the docs build reads it without LLVM and a header's change shows in the diff as its help line.
HELP = ROOT / "docs" / "help" / "help.json"
# A catalog page drawn whole from help.json, named once here with the base class whose comment introduces it: the page's title and its intro, what every module on it shares.
# A catalog with no shared class keeps its intro as the page's own markdown, and its base is None.
CATALOGS = {"light/modifiers.md": ("Modifiers", "ModifierBase"), "light/layouts.md": ("Layouts", "LayoutBase"),
            "light/effects.md": ("Effects", "EffectBase"), "light/drivers.md": ("Drivers", "DriverBase"),
            "light/supporting.md": ("Supporting", None), "core/system.md": ("System", None),
            "core/services.md": ("Services", "Services"), "core/devices.md": ("Devices", "Devices")}

_MARKER_RE = re.compile(r"^(@guide|@technical)\s*$", re.MULTILINE)
_XREF_RE = re.compile(r"@xref\{([a-z0-9-]+)(?:\|([^}]+))?\}")
_LINK_RE = re.compile(r"(\]\(|src=\")(?!https?://|#)([^)\"\s]+)")
_ANCHOR_LINK_RE = re.compile(r"(\]\()#([^)]+)\)")
# The lead's block tags, Javadoc's `@author` construct: a line opening `@<tag>` starts the field, and the field runs to the next blank line or tag. Each tag is the help field of the same name, so a header names what help.json carries; a new structured field is one entry here.
#   card         the picture, a file under docs/assets/, then optionally its alt text
#   attribution  what the module learned from or who wrote it first, shown apart from the summary, since writing our own rather than depending removes the automatic credit
#   video        a clip, a file under docs/assets/, then optionally its title; a catalog's intro shows each one, in order
BLOCK_TAGS = ("card", "attribution", "video")
# The block tags a lead may repeat, each occurrence one item of a list field.
REPEATED_TAGS = ("video",)
_TAG_RE = re.compile(r"^@(\w+)\s*(.*)$")
_SENTENCE_RE = re.compile(r"(?<=[.!?])\s+(?=[A-Z`*\[])")
# Doxygen's cross-reference, `@ref ClassName` or `@ref ClassName "text"`: the class name, which the compiler keeps unique and a display rename leaves standing, and optionally the words the link reads.
_REF_RE = re.compile(r'@ref\s+(\w+)(?:\s+"([^"]+)")?')
# The attribution catalog: a table whose rows name an entry, linked to its person, project or page when it has one, which a module's `@attribution` refers to by any of its names.
ATTRIBUTIONS = ROOT / "docs" / "reference" / "attributions.md"
ATTRIBUTIONS_PAGE = SITE + "reference/attributions.html"   # where each entry is a card, at its anchor
_LINKED_RE = re.compile(r"^\[([^\]]+)\]\((https?://[^)\s]+)\)$")
# The role nouns a type name ends in, which its display name drops.
_ROLE_NOUNS = ("Effect", "Modifier", "Layout", "Driver", "Module", "Service")


# ---- the header's comments ------------------------------------------------------------------

def comment_text(raw: str | None) -> str:
    """A `///` or `///<` comment as plain text: the markers gone, the lines kept."""
    if not raw:
        return ""
    lines = [re.sub(r"^\s*///<?\s?", "", ln) for ln in raw.splitlines()]
    return _XREF_RE.sub(lambda m: m.group(2) or m.group(1), "\n".join(lines)).strip()


def paragraphs(text: str) -> list[str]:
    return [p.strip() for p in re.split(r"\n\s*\n", text) if p.strip()]


def block_tags(lead: str) -> tuple[str, dict]:
    """The lead's prose, and its block tags as fields: `{"card": "X.gif", "attribution": "..."}`."""
    prose, fields, tag = [], {}, None
    for ln in lead.split("\n"):
        m = _TAG_RE.match(ln.strip())
        if m and m.group(1) in BLOCK_TAGS:
            tag = m.group(1)
            if tag in REPEATED_TAGS:
                fields.setdefault(tag, []).append(m.group(2).strip())
            else:
                fields[tag] = m.group(2).strip()
        elif tag and ln.strip():
            if tag in REPEATED_TAGS:
                fields[tag][-1] += " " + ln.strip()
            else:
                fields[tag] += " " + ln.strip()
        else:
            tag = None
            prose.append(ln)
    return "\n".join(prose), fields


def class_help(raw: str | None) -> dict:
    """A class comment as help levels: the first paragraph is the line, the rest of the lead the summary, each block tag its field, and each `## ` section after `@guide` a guide section. The `@technical` sections are written for developers and stay in the header, which the help links as its source."""
    parts = _MARKER_RE.split(comment_text(raw))
    lead, appendices = parts[0], dict(zip(parts[1::2], parts[2::2]))
    prose, fields = block_tags(lead)
    paras = paragraphs(prose)
    guide = []
    for sec in re.split(r"^## ", appendices.get("@guide", ""), flags=re.MULTILINE)[1:]:
        title, _, body = sec.partition("\n")
        guide.append({"title": title.strip(), "text": "\n\n".join(paragraphs(body))})
    return {"line": paras[0] if paras else "", "summary": "\n\n".join(paras[1:]),
            "guide": guide, **fields}


# ---- links ----------------------------------------------------------------------------------

def site_url(target: str, page: Path) -> str:
    """A link written on a catalog page, made absolute: a page becomes its URL on the site, an asset its file there, and a path outside docs/ its file on GitHub."""
    if re.match(r"https?://", target):
        return target
    path, _, anchor = target.partition("#")
    resolved = Path(os.path.normpath(page.parent / path)) if path else page
    try:
        rel = resolved.relative_to(ROOT / "docs").as_posix()
    except ValueError:
        return REPO + "main/" + resolved.relative_to(ROOT).as_posix() + (f"#{anchor}" if anchor else "")
    if rel.endswith(".md"):
        rel = rel[:-3] + ".html"   # mkdocs.yml sets use_directory_urls: false
    return SITE + rel + (f"#{anchor}" if anchor else "")


# ---- clang ----------------------------------------------------------------------------------

# The registry's compile flags. Its host entry in compile_commands.json holds these and only these, so the generator needs no build: the docs job parses the tree as it is checked out.
CLANG_ARGS = ["-x", "c++", "-std=c++20", "-DNDEBUG", f"-I{ROOT / 'src'}",
              f"-I{ROOT / 'src' / 'platform' / 'host'}", "-Wno-unknown-warning-option"]


class ToolchainMissing(Exception):
    """libclang or the LLVM that carries it is not on this host: the help cannot be generated here, which is no fault of the help."""


def know_every_cursor_kind(ci):
    """Register each cursor kind the bindings lack under a placeholder name: the `libclang` wheel's bindings stop at an older list than the library they load, and a kind missing from it, such as a system header's `flag_enum` attribute, raises on `.kind`. No rule here matches a placeholder."""
    kinds = getattr(ci.CursorKind, "_kinds", None)
    if kinds is None:   # newer bindings are an Enum that knows its library's kinds
        return
    for value in range(1, 1024):
        if value >= len(kinds) or kinds[value] is None:
            setattr(ci.CursorKind, f"UNKNOWN_{value}", ci.CursorKind(value))
            kinds = ci.CursorKind._kinds


def load_clang():
    """libclang and the flags that find the standard headers. The library comes from the LLVM `check_clang_query` uses when one is installed, else from the `libclang` wheel; the resource dir comes from that LLVM's clang, as the wheel ships no headers."""
    try:
        import clang.cindex as ci
    except ImportError as e:
        raise ToolchainMissing(f"libclang for Python is not installed: {e}") from e
    know_every_cursor_kind(ci)
    from check_clang_tidy import _find_tool, _toolchain_args
    anchor = _find_tool("clang-query") or _find_tool("clang")
    if not anchor:
        raise ToolchainMissing("clang not found: install LLVM (brew install llvm, apt install clang).")
    llvm = Path(anchor).resolve().parent.parent
    lib = next(iter(sorted((llvm / "lib").glob("libclang.*"))), None)
    if lib:
        ci.Config.set_library_file(str(lib))
    clang = llvm / "bin" / "clang"
    resource = subprocess.run([str(clang if clang.exists() else anchor), "-print-resource-dir"],
                              capture_output=True, text=True).stdout.strip()
    return ci, (["-resource-dir", resource] if resource else []) + _toolchain_args()


def _referenced_field(expr, through_accessor=False):
    """The member an argument names, through casts and array decay, or with `through_accessor` the one an accessor it calls returns; None for a temporary."""
    for node in expr.walk_preorder():
        ref = node.referenced
        if ref is not None and ref.kind.name in ("FIELD_DECL", "VAR_DECL"):
            return ref
        if through_accessor and node.kind.name == "CALL_EXPR" and ref is not None and ref.kind.name == "CXX_METHOD":
            # An accessor such as `char* lastSavedStr() { return lastSaveStr_; }` publishes the member it returns.
            body = ref.get_definition()
            ret = next((n for n in body.walk_preorder() if n.kind.name == "RETURN_STMT"), None) if body is not None else None
            if ret is not None:
                return _referenced_field(ret, through_accessor)
    return None


def _literal(expr) -> str | None:
    for tok in expr.get_tokens():
        if tok.kind.name == "LITERAL" and tok.spelling.startswith('"'):
            return tok.spelling[1:-1]
        return None
    return None


def _line_comment(call) -> str:
    """The `///` run above an `add…` line, or a `///<` behind it: the help of a control with no member."""
    src = Path(call.location.file.name).read_text(encoding="utf-8").splitlines()
    line = call.location.line
    after = src[line - 1].partition("///<")
    if after[1]:
        return after[2].strip()
    run, k = [], line - 2
    while k >= 0 and src[k].strip().startswith("///") and not src[k].strip().startswith("///<"):
        run.insert(0, src[k].strip()[3:].strip())
        k -= 1
    return "\n".join(run)


# A list's row field, `@field <name> <help>` on one line as Doxygen's `@param` documents a parameter, and `@fields <Type>`, the `@field` lines on that type's own comment, for fields several lists share.
_FIELD_RE = re.compile(r"(?m)^@field\s+(\w+)\s+(.+)$")
_FIELDS_RE = re.compile(r"(?m)^@fields\s+(\w+)\s*$")


def control_help(text: str) -> dict:
    """A control's comment as its help: the first line is its line, a `@guide` line below it its longer help, Doxygen's brief and detailed description, and each `@field` line a list row field's own line."""
    fields = {name: {"line": line.strip()} for name, line in _FIELD_RE.findall(text)}
    text = _FIELD_RE.sub("", text)
    # Only a line opening `@guide`, so the word inside a sentence stays text.
    m = re.search(r"(?m)^@guide\b", text)
    line, more = (text[:m.start()], text[m.end():]) if m else (text, "")
    return {"line": line.strip(), **({"more": more.strip()} if more.strip() else {}), **({"fields": fields} if fields else {})}


def expand_fields(text: str, unit) -> str:
    """Each `@fields <Type>` in a control's comment replaced by the `@field` lines on that type's comment in the unit, so a field several lists share is written once."""
    def type_fields(m):
        decl = next((c for c in unit.walk_preorder() if c.kind.name in ("STRUCT_DECL", "CLASS_DECL")
                     and c.spelling == m.group(1) and c.is_definition()), None)
        lines = _FIELD_RE.findall(comment_text(decl.raw_comment)) if decl is not None else []
        if not lines:   # a typo would otherwise leave the fields without help and say nothing, as an unknown @ref would
            raise LookupError(f"@fields {m.group(1)}: no type of that name with @field lines in the registry's translation unit")
        return "\n".join(f"@field {name} {line}" for name, line in lines)
    return _FIELDS_RE.sub(type_fields, text)


def controls_of(cls) -> dict:
    """Each control the `defineControls` the class runs publishes, in order, with its comment: the `///` on the member the `add…` call names, else the run above the call or a `///<` behind it, else the member an accessor in the call returns, else empty. A call to one of its own methods is followed as the virtual call resolves it, own to the class whose method is being read, so a base's template method and its helpers count, a strategy's too, and a branch on a method returning a literal `true` or `false` follows that value."""
    controls, entered = {}, set()

    def own(node, owner):
        """The method `owner` runs for a call to one of its own or its bases' methods, else None."""
        ref = node.referenced
        if node.kind.name != "CALL_EXPR" or ref is None or ref.kind.name != "CXX_METHOD":
            return None
        return _runs(owner, node.spelling) if _is_base_or_self(owner, ref.semantic_parent) else None

    def visit(node, owner=cls):
        if node.kind.name == "IF_STMT":
            kids = list(node.get_children())
            cond = next((n for n in kids[0].walk_preorder() if own(n, owner) is not None), None) if kids else None
            value = _returns(owner, cond.spelling) if cond is not None else []
            if value in (["true"], ["false"]):
                # The branch a literal return takes, flipped by a leading `!`; the else is kids[2] when there is one.
                negated = next((t.spelling for t in kids[0].get_tokens()), "") == "!"
                for k in (kids[1:2] if (value == ["true"]) != negated else kids[2:]):
                    visit(k, owner)
                return
        if node.kind.name == "CALL_EXPR":
            args = list(node.get_arguments())
            # A local lambda named `add…` publishes the same way, its call being `operator()` on the variable.
            callee = node.spelling if node.spelling != "operator()" else \
                next((n.spelling for n in node.get_children() if n.kind.name in ("DECL_REF_EXPR", "UNEXPOSED_EXPR")), "")
            if node.spelling == "operator()" and args and _literal(args[0]) is None:
                args = args[1:]   # the lambda object itself leads the arguments
            name = _literal(args[0]) if args and callee.startswith("add") else None
            if name:
                field = _referenced_field(args[1]) if len(args) > 1 else None
                # A member the call names says it; else the call's own comment, then the member an accessor returns.
                named = comment_text(field.raw_comment) if field is not None else ""
                behind = _referenced_field(args[1], through_accessor=True) if len(args) > 1 and not named else None
                text = named or _line_comment(node) or (comment_text(behind.raw_comment) if behind is not None else "")
                controls[name] = expand_fields(text, node.translation_unit.cursor) if "@fields" in text else text
                return
            # A bank declared in a loop, `addControl(kNames[i], values_[i])`, is documented once, by the member array it publishes, under that member's name.
            bank = _referenced_field(args[1]) if callee.startswith("add") and len(args) > 1 else None
            if bank is not None and bank.type.kind.name == "CONSTANTARRAY" and bank.raw_comment:
                text = comment_text(bank.raw_comment)
                controls.setdefault(bank.spelling.rstrip("_"), expand_fields(text, node.translation_unit.cursor) if "@fields" in text else text)
                return
            method = own(node, owner)
            if method is not None and method.hash not in entered:
                entered.add(method.hash)
                visit(method, owner)
                return
            # A strategy handed the control list, such as a driver's peripheral, declares controls the module shows: each override can run, so each one's count.
            for impl in _overrides_given_controls(node):
                if impl.hash not in entered:
                    entered.add(impl.hash)
                    strategy = impl.semantic_parent
                    visit(impl, strategy.get_definition() or strategy)
        for child in node.get_children():
            visit(child, owner)

    root = _runs(cls, "defineControls")
    if root is not None:
        visit(root)
    return controls


def _overrides_given_controls(call) -> list:
    """Every definition of the virtual method `call` reaches on another object when it is handed a `ControlList`, one per class in the unit that derives from the method's class: which one runs is decided at run time, so each declares controls the module can show."""
    ref = call.referenced
    if ref is None or ref.kind.name != "CXX_METHOD" or not ref.is_virtual_method():
        return []
    if not any("ControlList" in a.type.spelling for a in ref.get_arguments()):
        return []
    base = ref.semantic_parent
    unit = call.translation_unit.cursor
    impls = []
    for c in unit.walk_preorder():
        if c.kind.name not in ("CLASS_DECL", "STRUCT_DECL") or not c.is_definition() or c.spelling == base.spelling:
            continue
        if not _is_base_or_self(c, base):
            continue
        method = _runs(c, ref.spelling)
        if method is not None and method.semantic_parent is not None and method.semantic_parent.spelling != base.spelling \
                and all(m.hash != method.hash for m in impls):
            impls.append(method)
    return impls


def _is_base_or_self(cls, other) -> bool:
    """Whether `other` is the class or one of its bases, the classes whose methods a call on `this` reaches."""
    queue, seen = [cls], set()
    while queue:
        c = queue.pop(0)
        if c is None or c.hash in seen:
            continue
        if c.spelling == other.spelling:
            return True
        seen.add(c.hash)
        queue += _bases(c)
    return False


def _runs(cls, name):
    """The definition of method `name` the class runs: its own, else the nearest base's, as the virtual call resolves it. A method the class only declares is defined in its header's `.cpp`, which is read for it."""
    queue, seen = [cls], set()
    while queue:
        c = queue.pop(0)
        if c.hash in seen:
            continue
        seen.add(c.hash)
        for m in c.get_children():
            if m.kind.name == "CXX_METHOD" and m.spelling == name:
                return m if m.is_definition() else (m.get_definition() or _out_of_line(m))
        queue += _bases(c)
    return None


def _bases(cls) -> list:
    """The class's direct bases, a template base `LightEffectBase<Derived>` read from its template: clang hands over the implicit specialization empty."""
    out = []
    for b in cls.get_children():
        if b.kind.name != "CXX_BASE_SPECIFIER" or b.referenced is None:
            continue
        base = b.referenced.get_definition() or b.referenced
        if not any(True for _ in base.get_children()):
            from clang import cindex   # loaded already: a cursor exists only once clang has parsed
            template = cindex.conf.lib.clang_getSpecializedCursorTemplate(b.referenced)
            if template is not None and not template.kind.is_invalid():
                base = template
        out.append(base)
    return out


# The clang bindings and flags `generate` loaded, and each `.cpp` read so far, since the registry's unit holds headers only.
_CLANG: list = []
_CPP_UNITS: dict = {}


def _out_of_line(decl):
    """The definition of a method its class only declares, from the `.cpp` beside the header; None when there is none."""
    if not _CLANG or decl.location.file is None:
        return None
    cpp = Path(decl.location.file.name).with_suffix(".cpp")
    if not cpp.exists():
        return None
    ci, extra = _CLANG
    if cpp not in _CPP_UNITS:
        _CPP_UNITS[cpp] = ci.Index.create().parse(str(cpp), args=CLANG_ARGS + extra)
    owner = decl.semantic_parent.spelling
    return next((c for c in _CPP_UNITS[cpp].cursor.walk_preorder()
                 if c.kind.name == "CXX_METHOD" and c.spelling == decl.spelling and c.is_definition()
                 and c.semantic_parent is not None and c.semantic_parent.spelling == owner), None)


def _returns(cls, name) -> list[str]:
    """The tokens of what method `name` returns, `ModuleRole :: Effect` or a string literal."""
    m = _runs(cls, name)
    toks = [t.spelling for t in m.get_tokens()] if m is not None else []
    if "return" not in toks:
        return []
    rest = toks[toks.index("return") + 1:]
    rest = rest[:rest.index(";")] if ";" in rest else rest
    if len(rest) == 1 and re.fullmatch(r"\w+", rest[0]) and m is not None:
        # A named constant or a member, `return kTags;` or `return dim_;`: its initializer is the value.
        decl = next((n.referenced for n in m.walk_preorder()
                     if n.kind.name in ("DECL_REF_EXPR", "MEMBER_REF_EXPR") and n.spelling == rest[0]
                     and n.referenced is not None), None)
        dt = [t.spelling for t in decl.get_tokens()] if decl is not None else []
        for opener in ("=", "{"):
            if opener in dt:
                init = dt[dt.index(opener) + 1:]
                return [t for t in init if t not in (";", "}")]
    return rest


def identity(cls) -> dict:
    """What /api/types says of a type, read from the code: its role (ModuleRole lowercased, as roleName gives it), its tags() and its dimensions(), so the docs site's chips match the app's."""
    role = _returns(cls, "role")
    tags = "".join(t[1:-1] for t in _returns(cls, "tags") if t.startswith('"'))
    dim = _returns(cls, "dimensions")
    name = role[-1].lower() if role else "generic"
    out = {"role": name if name in ("effect", "modifier", "driver", "layout", "layer", "service") else "generic",
           "tags": tags,
           "dim": int(dim[-1][1:]) if dim and re.fullmatch(r"D\d", dim[-1]) else 0}
    if out["role"] == "modifier":
        # Dynamic re-applies per frame, which is what hasModifyLive says; animated keeps a static fold and rebuilds it on its own clock, a tick of its own asking through consumeNeedsRebuild; static is baked into the mapping.
        own = lambda name: (m := _runs(cls, name)) is not None and m.semantic_parent.spelling == cls.spelling
        out["kind"] = ("dynamic" if _returns(cls, "hasModifyLive") == ["true"]
                       else "animated" if own("tick") and own("consumeNeedsRebuild") else "static")
    return out


def registrations(tu, ci):
    """Each `registerType<Class>("Type", "page.md#anchor")` in the registry, in order."""
    for call in tu.cursor.walk_preorder():
        if (call.kind != ci.CursorKind.CALL_EXPR or call.spelling != "registerType"
                or not call.location.file or not call.location.file.name.endswith(REGISTRY)):
            continue
        callee = next(call.get_children())
        cls = next((n.referenced for n in callee.walk_preorder()
                    if n.kind == ci.CursorKind.TYPE_REF and n.referenced.spelling != "ModuleFactory"),
                   None)
        args = [_literal(a) for a in call.get_arguments()]
        if cls is not None and args and args[0]:
            yield args[0], cls.get_definition() or cls, (args[1] if len(args) > 1 else "") or ""


# ---- the file -------------------------------------------------------------------------------

def asset_url(fname: str) -> str | None:
    """A picture or clip `@card` and `@video` name, a file under docs/assets/, as its URL on the site."""
    hits = sorted((ROOT / "docs" / "assets").rglob(fname))
    return SITE + hits[0].relative_to(ROOT / "docs").as_posix() if hits else None


def display_name(type_name: str) -> str:
    """A type without its role noun, as the app's typeDisplayName and ModuleFactory::displayNameFor name it."""
    noun = next((n for n in _ROLE_NOUNS if len(type_name) > len(n) and type_name.endswith(n)), "")
    return type_name[:-len(noun)] if noun else type_name


def header_url(cls, ref: str = "main") -> str:
    """A class's header on GitHub at `ref`, its technical reference: the `///` comments read in place."""
    return REPO + ref + "/" + Path(cls.location.file.name).resolve().relative_to(ROOT).as_posix()


def catalog_rows(text: str):
    """Each row of the catalog's table: its line number, its names, its link and its picture, None for an entry with no page or none. The names are the first cell's text split on ` / `, a person and their company or handle being one entry, and a trailing `File:<name>` is its picture on Wikimedia Commons."""
    body = False
    for i, ln in enumerate(text.split("\n")):
        if not ln.startswith("|"):
            body = False
        elif ln.startswith("|-"):
            body = True
        elif body:
            cell, _, picture = ln.split("|")[1].strip().partition(" File:")
            m = _LINKED_RE.match(cell.strip())
            names, url = (m.group(1), m.group(2)) if m else (cell.strip(), None)
            yield i, [n.strip() for n in names.split(" / ")], url, picture.strip() or None


def attribution_anchor(names: list[str]) -> str:
    """An entry's card anchor on the attributions page: its first name in ASCII, lowercase, each run of other characters a hyphen, so `Jos Stam` is `#jos-stam`."""
    return device_slug("".join(c for c in unicodedata.normalize("NFD", names[0]) if not unicodedata.combining(c)))


DEVICE_MODELS = ROOT / "mooninstaller" / "deviceModels.json"
# The chip families in the order the device models page lists them.
sys.path.insert(0, str(ROOT / "moondeck" / "build"))
from firmwares import HOST_FAMILIES  # noqa: E402  the computers, named once in the firmware registry
DEVICE_CHIPS = ["ESP32", "ESP32-S3", "ESP32-P4", "ESP32-C3", "ESP32-S2", "ESP32-S31", "Teensy 4.1", *HOST_FAMILIES]


def device_slug(name: str) -> str:
    """A device model's anchor on the device models page, and the one rule the device UI builds its links with: the name lowercased, each run of characters outside a-z and 0-9 one hyphen, no hyphen at either end, so `Teensy 4.1-NE + W5500` is `#teensy-4-1-ne-w5500`."""
    return re.sub(r"[^a-z0-9]+", "-", name.lower()).strip("-")


def device_models(path: Path = DEVICE_MODELS) -> dict[str, list[dict]]:
    """The installer's catalog by chip family, in DEVICE_CHIPS order, each family's entries in file order; a chip the list does not name follows."""
    entries = json.loads(path.read_text(encoding="utf-8"))
    chips = DEVICE_CHIPS + sorted({e["chip"] for e in entries} - set(DEVICE_CHIPS))
    return {c: [e for e in entries if e["chip"] == c] for c in chips if any(e["chip"] == c for e in entries)}


def attribution_catalog(path: Path = ATTRIBUTIONS) -> dict:
    """The catalog's names, each lowercased to its entry's card anchor."""
    text = path.read_text(encoding="utf-8") if path.exists() else ""
    return {n.lower(): attribution_anchor(names) for _, names, _, _ in catalog_rows(text) for n in names}


def resolve_attribution(text: str, catalog: dict) -> tuple[str, list[str]]:
    """An attribution's comma-separated names, each in the catalog linked to its card, where its own link waits, and any other kept as written, with the ones the catalog does not list yet."""
    items = [s.strip() for s in text.split(",")]
    return (", ".join(f"[{s}]({ATTRIBUTIONS_PAGE}#{catalog[s.lower()]})" if s.lower() in catalog else s for s in items),
            [s for s in items if s.lower() not in catalog])


def ref_link(name: str, registered: dict, definition, ref: str = "main", text: str | None = None) -> str:
    """`@ref name` as a markdown link: a module to its catalog card, named as the app names it, and any other class to its header on GitHub, under its own name, or under `text` when given; LookupError when no class has that name."""
    type_name, doc = registered.get(name, (None, ""))
    if doc:
        return f"[{text or display_name(type_name)}]({site_url(doc, CATALOG / 'index.md')})"
    cls = definition(name)
    if cls is None:
        raise LookupError(f"@ref {name}: no class of that name in the registry's translation unit")
    return f"[{text or name}]({header_url(cls, ref)})"


def resolve_refs(node, link):
    """Every `@ref Name` in the help's text replaced by `link(Name, text)`, its markdown link."""
    if isinstance(node, str):
        return _REF_RE.sub(lambda m: link(m.group(1), m.group(2)), node)
    if isinstance(node, dict):
        return {k: resolve_refs(v, link) for k, v in node.items()}
    if isinstance(node, list):
        return [resolve_refs(v, link) for v in node]
    return node


def heading_id(text: str) -> str:
    """The id MkDocs gives a heading of plain words: lowercased, spaces as hyphens, punctuation dropped (pinned against Python-Markdown's own slugify in test_mkdocs_slug.py)."""
    return re.sub(r"[\s-]+", "-", re.sub(r"[^\w\s-]", "", text.lower())).strip("-")


def tests_url(cls_name: str, subjects: set[str]) -> str | None:
    """The module's entry in the test registry, whose test names read as its behavior: the subject a test names it by, through `@module`,
    `@also` or a scenario's module, by its class name or its stem, the class name less its role's suffix. `subjects` are the registry's."""
    stem = re.sub(r"(Effect|Modifier|Layout|Driver|Service)$", "", cls_name)
    by_name = {s.lower(): s for s in subjects}   # the test page compares a subject case-insensitively too
    found = next((by_name[n.lower()] for n in (cls_name, stem) if n.lower() in by_name), None)
    return SITE + "reference/tests.html#" + heading_id(found) if found else None


def header_help(cls) -> dict:
    """A module's help from its header: the class comment's levels, and per control its line and, from the `@guide` line on its member, its more."""
    h = class_help(cls.raw_comment)
    controls = {name: control_help(text) for name, text in controls_of(cls).items()}
    image, _, alt = (h.get("card") or "").partition(" ")
    return {"line": h["line"], "summary": h["summary"], "attribution": h.get("attribution"),
            "guide": h["guide"],
            "image": asset_url(image) if image else None, "alt": alt.strip(), "controls": controls}


def module_help(cls, doc: str, ref: str, subjects: set[str] = frozenset()) -> dict:
    """One module's entry, read from its header, with its identity and its links; `subjects` are the test registry's, for its Tests link."""
    entry = header_help(cls)
    entry.update(identity(cls))
    entry["doc"] = doc
    entry["source"] = header_url(cls, ref)
    entry["tests"] = tests_url(cls.spelling, subjects)
    return {k: v for k, v in entry.items() if v not in (None, "", [], {})}


def generate(ref: str = "main") -> tuple[dict, dict]:
    """The help file, and a report: the controls with no line, the attributions the catalog lacks and the clips with no file."""
    import gen_tests
    registry = gen_tests.registry()
    scenario_controls = gen_tests.by_control(registry)
    subjects = {s for e in registry.values() for s in e["subjects"]}
    ci, extra = load_clang()
    _CLANG[:] = [ci, extra]
    tu = ci.Index.create().parse(str(ROOT / REGISTRY), args=CLANG_ARGS + extra)
    errors = [d for d in tu.diagnostics if d.severity >= ci.Diagnostic.Error]
    if errors:
        # A translation unit with errors loses declarations silently; a short file is not a clean one.
        sys.exit("clang could not parse the registry:\n  " + "\n  ".join(map(str, errors[:5])))
    modules, report = {}, {"missing": {}, "unlisted": {}, "missing_assets": []}
    attributions = attribution_catalog()
    regs = list(registrations(tu, ci))
    registered = {cls.spelling: (type_name, doc) for type_name, cls, doc in regs}

    def definition(name):
        return next((c for c in tu.cursor.walk_preorder() if c.kind in (ci.CursorKind.CLASS_DECL, ci.CursorKind.STRUCT_DECL)
                     and c.spelling == name and c.is_definition()), None)

    def link(name, text=None):
        return ref_link(name, registered, definition, ref, text)

    for type_name, cls, doc in regs:
        entry = module_help(cls, doc, ref, subjects)
        try:
            entry = resolve_refs(entry, link)
        except LookupError as e:
            sys.exit(f"{type_name}: {e}")
        if entry.get("attribution"):
            entry["attribution"], unlisted = resolve_attribution(entry["attribution"], attributions)
            if unlisted:
                report["unlisted"][type_name] = unlisted
        for control, h in entry.get("controls", {}).items():
            # The scenarios that set or expect the control, so its help says what proves it: a few, each linking its entry on the test page.
            if found := scenario_controls.get(f"{type_name}.{control}"):
                h["tests"] = [{"title": s["title"], "url": f"{SITE}reference/tests.html#{gen_tests.anchor(s['subject'], s['id'])}"} for s in found[:3]]
        modules[type_name] = entry
        missing = [c for c, h in entry.get("controls", {}).items() if not h.get("line")]
        if missing or not entry.get("line"):
            report["missing"][type_name] = missing if entry.get("line") else ["(module)"] + missing
    catalogs = {}
    for page, (title, base) in CATALOGS.items():
        cls = definition(base) if base else None
        if base is None:
            catalogs[page] = {"title": title}
        elif cls is not None:
            try:
                h = resolve_refs(class_help(cls.raw_comment), link)
            except LookupError as e:
                sys.exit(f"{base}: {e}")
            image, _, alt = (h.get("card") or "").partition(" ")
            videos = []
            for v, _, c in (tag.partition(" ") for tag in h.get("video", [])):
                # A clip whose file is missing is reported and left out, so the page never plays a broken source.
                if url := asset_url(v):
                    videos.append({"video": url, "caption": c.strip()})
                else:
                    report["missing_assets"].append(f"{base}: {v}")
            # The controls the base declares, which every module on the page inherits: the size check counts their longer help once, against the page.
            catalogs[page] = {k: v for k, v in {"title": title, "base": base, "source": header_url(cls, ref), "line": h["line"], "summary": h["summary"],
                                                 "image": asset_url(image) if image else None, "alt": alt.strip(),
                                                 "videos": videos,
                                                 "guide": h["guide"], "attribution": h.get("attribution"),
                                                 "shared": list(controls_of(cls))}.items() if v}
    return {"version": ref, "modules": modules, "catalogs": catalogs}, report


def render(data: dict) -> str:
    """The file's text: one line per field, so a header's edit diffs as the help line it changed."""
    return json.dumps(data, ensure_ascii=False, indent=1) + "\n"


def stale() -> list:
    """How the committed file differs from what the headers generate now, as the unified diff's hunk lines without its two header lines; empty when it is fresh."""
    import difflib
    now = render(generate()[0]).splitlines()
    was = HELP.read_text(encoding="utf-8").splitlines() if HELP.exists() else []
    return list(difflib.unified_diff(was, now, n=1, lineterm=""))[2:]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--ref", default="main", help="Git ref the source and test links point at.")
    ap.add_argument("--out", default=str(HELP))
    args = ap.parse_args()
    try:
        data, report = generate(args.ref)
    except ToolchainMissing as e:
        sys.exit(str(e))
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(render(data), encoding="utf-8")
    print(f"{out.relative_to(ROOT) if out.is_relative_to(ROOT) else out}: {len(data['modules'])} modules, "
          f"{out.stat().st_size // 1024} KB")
    for t, names in sorted(report["missing"].items()):
        print(f"  no help: {t}: {', '.join(names)}")
    for asset in report["missing_assets"]:
        print(f"  no such file under docs/assets/: {asset}")
    for t, names in sorted(report["unlisted"].items()):
        print(f"  not in {ATTRIBUTIONS.relative_to(ROOT)} yet: {t}: {', '.join(names)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
