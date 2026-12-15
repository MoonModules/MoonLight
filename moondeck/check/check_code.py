#!/usr/bin/env python3
"""The code check: counts that only fall, per rule and in total, as check_docgen and check_prose keep theirs.

Each rule is a textbook measure with a known tool: cyclomatic complexity, function length, nesting depth and parameter count from lizard, duplicated blocks from jscpd, file length, the two architecture boundaries, module types named in the UI, name spread and buffers taken by hand in the light domain counted here, and the blocking calls the render path reaches and the stack frames over 512 bytes from the compiler's `-Wfunction-effects` and `-Wframe-larger-than` through check_nonblocking's build, a clean rebuild of the host that costs minutes. A finding is listed per file, so a touched file clears its own rows and leaves the list. The counts committed in docs/reference/metrics/code.json are the number to beat, per rule and in total; the test page shows every finding.

Lizard tokenizes rather than parses, which is what lets it run in a second with no build; the cost is a mangled name on some template-dense bodies. Counting per FILE rather than whitelisting per function name is what makes that harmless: a file's count is right whatever lizard calls the function.

Usage:
  uv run moondeck/check/check_code.py                   # record the counts and findings, exit 1 if any count rose
  uv run moondeck/check/check_code.py --module Control  # the findings in one module's files, nothing recorded
  uv run moondeck/check/check_code.py --account         # this change's own account against the last commit, for its message
"""

import argparse
import csv
import hashlib
import io
import os
import re
import json
import shutil
import subprocess
import sys
import tempfile
from collections import Counter, defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import _ratchet  # noqa: E402
from _ratchet import rise_line, risen  # noqa: E402
import _findings  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent.parent
COUNTS = ROOT / "docs" / "reference" / "metrics" / "code.json"   # the counts the ratchet compares; the test page shows the findings

# McCabe's cyclomatic complexity and the body's non-comment lines, as lizard counts them; nesting and file length at SonarQube's defaults. clang-tidy's readability-function-* checks stay off, so each has one owner.
MAX_CCN = 10
MAX_NLOC = 60
MAX_NESTING = 3
MAX_PARAMS = 7
MAX_FILE_LINES = 1000
# jscpd's defaults: a clone is this many lines sharing this many tokens, so renamed variables still match and a changed structure does not.
MIN_CLONE_LINES = 5
MIN_CLONE_TOKENS = 50
# Change amplification: a type more files name than this, beyond its own, costs that many edits when it changes. No tool sets a default, so the limit sits where the pipeline's spine (Layer, the containers, a fixture layout) stands out.
MAX_SPREAD = 10
# The compiler's -Wframe-larger-than, set in CMakeLists.txt to this number: a task's stack is sized for its deepest call, so one large frame costs every task that reaches it.
MAX_FRAME = 512
# The four containers main.cpp pins as the tree's roots, which the UI's tabs are built from: naming them is the UI's contract rather than knowledge of a module.
UI_CONTRACT = {"Layouts", "Effects", "Drivers", "Services"}

# Firmware C++ only: src/ui is JavaScript served to the browser, and the vendor header is upstream's. -ENS adds the nesting depth column.
LIZARD_ROOT = ["src/"]   # what lizard walks, unless `--files` names the few to read
LIZARD = "lizard==1.26.1"   # pinned, so a measurement is reproducible and the cache keys on the tool that made it
LIZARD_ARGS = ["-l", "cpp", "-x", "src/ui/*", "-x", "src/platform/host/vendor/*", "-ENS"]
# Every code file we own, which the file-length and duplication rules both read; vendored and generated files are not ours to shrink.
FILE_GLOBS = ("src/**/*.h", "src/**/*.cpp", "src/**/*.js", "moondeck/**/*.py", "moonmodel/*.py", "mooninstaller/*.js", "test/**/*.cpp", "test/**/*.py", "test/**/*.mjs")
FILE_EXCLUDE = ("src/platform/host/vendor/", "src/ui/vendor/", "test/doctest.h", "src/platform/rpi/hub75.pio.h")   # the last is pioasm output

HOT_PATH = "blocking call on the render path"
PLATFORM = "platform code outside src/platform"
UI_TYPE = "module type in the UI"
SPREAD = "name spread"
STACK = "large stack frame"
RAW_ALLOC = "raw allocation in light"
MUTABLE_STATIC = "mutable static state"
NO_PRAGMA = "header without #pragma once"
HEADER_USING = "using namespace in a header"
FIRMWARE_DOUBLE = "double in firmware code"
DEFINE_CONSTANT = "#define used as a constant"
RTTI = "dynamic_cast or typeid in firmware"
# @covers rule:mooncore#the-platform-boundary
RELATIVE_INCLUDE = "relative include path"
# The rules a file alone cannot show: a type's spread and a clone span files, and the hot path and the stack read the whole build.
WHOLE_TREE = {SPREAD, "duplicated block", HOT_PATH, STACK}
# The rules swept to zero, where one finding fails the check outright rather than waiting for the ratchet to notice a rise.
ERROR_RULES = {PLATFORM, NO_PRAGMA, HEADER_USING, FIRMWARE_DOUBLE, RTTI, RELATIVE_INCLUDE}

RULES = {"complex function": f"cyclomatic complexity > {MAX_CCN}",
         "long function": f"> {MAX_NLOC} lines of code",
         "deeply nested": f"control flow nested deeper than {MAX_NESTING}",
         "long parameter list": f"> {MAX_PARAMS} parameters",
         "duplicated block": f">= {MIN_CLONE_LINES} lines also found elsewhere",
         "large file": f"> {MAX_FILE_LINES} lines",
         HOT_PATH: "a call from tick, tick20ms or tick1s that can block or allocate",
         PLATFORM: "a vendor header or a platform #ifdef outside src/platform",
         UI_TYPE: "a registered type's name as a string literal in src/ui",
         SPREAD: f"a type named in more than {MAX_SPREAD} files beyond its own",
         STACK: f"a function whose stack frame is over {MAX_FRAME} bytes",
         RAW_ALLOC: "an array new, malloc or platform::alloc in src/light outside ScratchBuffer",
         MUTABLE_STATIC: "a static variable in src/core or src/light that is not const or constexpr",
         NO_PRAGMA: "a header under src/ with no #pragma once, or one that guards with #ifndef",
         HEADER_USING: "a using namespace directive in a header under src/",
         FIRMWARE_DOUBLE: "the type double in a firmware file, where only float is native",
         DEFINE_CONSTANT: "a #define of a number or a string that no #if tests, outside src/platform: a constant, not a build flag",
         RTTI: "dynamic_cast or typeid in firmware, which builds with -fno-rtti",
         RELATIVE_INCLUDE: "an #include under src/ whose path holds . or .., where a path from src/ is the rule"}
LIMITS = {"complex function": MAX_CCN, "long function": MAX_NLOC, "deeply nested": MAX_NESTING,
          "long parameter list": MAX_PARAMS, "duplicated block": MIN_CLONE_LINES, "large file": MAX_FILE_LINES, HOT_PATH: 1,
          PLATFORM: 1, UI_TYPE: 1, SPREAD: MAX_SPREAD, STACK: MAX_FRAME, RAW_ALLOC: 1, MUTABLE_STATIC: 1,
          NO_PRAGMA: 1, HEADER_USING: 1, FIRMWARE_DOUBLE: 1, DEFINE_CONSTANT: 1, RTTI: 1, RELATIVE_INCLUDE: 1}

STANDARDS = "docs/contributing/coding-standards.md"
ARCHITECTURE = "docs/explanation/architecture/"
# Each rule's home: a coding standard, or the architecture rule it guards. The size and shape limits are the smells "From a finding to a fix" names.
STANDARD = {NO_PRAGMA: STANDARDS + "#language-mechanics", HEADER_USING: STANDARDS + "#language-mechanics", DEFINE_CONSTANT: STANDARDS + "#language-mechanics",
            RELATIVE_INCLUDE: STANDARDS + "#language-mechanics",
            RTTI: STANDARDS + "#casts", FIRMWARE_DOUBLE: STANDARDS + "#values-and-types",
            "complex function": STANDARDS + "#from-a-finding-to-a-fix", "long function": STANDARDS + "#from-a-finding-to-a-fix",
            "deeply nested": STANDARDS + "#from-a-finding-to-a-fix", "long parameter list": STANDARDS + "#from-a-finding-to-a-fix",
            "duplicated block": STANDARDS + "#from-a-finding-to-a-fix", SPREAD: STANDARDS + "#from-a-finding-to-a-fix",
            "large file": STANDARDS + "#growing-the-codebase", MUTABLE_STATIC: STANDARDS + "#growing-the-codebase", STACK: STANDARDS + "#storage",
            HOT_PATH: ARCHITECTURE + "moonmodule.md#hot-path-discipline", PLATFORM: ARCHITECTURE + "mooncore.md#the-platform-boundary",
            UI_TYPE: ARCHITECTURE + "mooncore.md#web-ui", RAW_ALLOC: ARCHITECTURE + "moonlight.md#invariants"}

# The catalog move for each smell (Fowler, Refactoring), so a finding says how it is solved; the test page shows it beside the rule.
FIXES = {"complex function": "a chain on one value becomes a table; a switch on a state becomes one method per state",
         "long function": "Extract Function: a named step a reader can skip",
         "deeply nested": "a guard becomes an early return; an inner loop becomes a function",
         "long parameter list": "Introduce Parameter Object: the parameters that travel together become one struct",
         "duplicated block": "Extract Function, or Pull Up Method into the shared base: one home for the block",
         "large file": "Extract Class, Move Function: a module per concern",
         HOT_PATH: "Move the work off the render thread (a worker, a cached value, a deferred apply), or annotate a callee that cannot block",
         PLATFORM: "Move it behind a function in src/platform, and branch on platform_config.h with if constexpr",
         UI_TYPE: "Replace Conditional with Polymorphism: the module declares what the UI needs (a control, a role, a flag) and the UI reads it",
         SPREAD: "Move Function, self-registration: a concept in one place, which callers reach through its role or an interface",
         STACK: "Move the large local into a member or a ScratchBuffer, sized once, so no task's stack pays for it",
         RAW_ALLOC: "Replace the allocation with a ScratchBuffer member, which owns, sizes and frees it",
         MUTABLE_STATIC: "the state becomes the module's own: a member, a ScratchBuffer taken in prepare(), or a caller-owned workspace",
         NO_PRAGMA: "start the header with #pragma once, the project's one guard",
         HEADER_USING: "name what is used, or put the using in the .cpp, where it pollutes no other translation unit",
         FIRMWARE_DOUBLE: "use float, or an integer type for a count or a percentage; Xtensa runs a double in software, about 30 times slower",
         DEFINE_CONSTANT: "constexpr: it has a type and a scope, and the preprocessor keeps #define for the flags it tests",
         RTTI: "a virtual method or a role check answers a base-to-derived question; the build has no runtime type information",
         RELATIVE_INCLUDE: "name the header from src/, as core/... or light/..., so each target's include root holds the boundaries"}


def rules() -> dict:
    """The rules this check holds, each a SARIF reportingDescriptor (its reason, fix and standard), listed at import: what its run
    records and MoonModel reads."""
    return {r: {"reason": RULES[r], "fix": FIXES[r], "standard": STANDARD[r]} for r in RULES}


def errors_in(rows) -> list:
    """The rows of a rule in ERROR_RULES, each of which fails the check whatever the committed counts say."""
    return [row for row in rows if row[1] in ERROR_RULES]


# Lizard's measurement of a file, kept by the file's content: a file is measured once per content (ccache's rule).
LIZARD_CACHE = ROOT / "build" / "cache" / "lizard.json"


def measure(extra=None, targets=None):
    """Every function lizard measured, as dicts; None when lizard produced nothing, which is a broken run, never a clean one.
    `targets` are the files to read instead of the whole of src/; file names come back with forward slashes, as every rule keys them.
    Named files inside the repository come from the cache by their content, so lizard reads only the ones that changed.
    """
    if targets and not extra:
        return measure_cached(targets)
    return _lizard(targets, extra)


def measure_cached(targets, run=None, cache_file=None) -> list | None:
    """`measure` over named files, each file's functions kept in the cache under its content's hash; a file outside the repository
    is measured every time, its path being a temporary copy."""
    run, cache_file = run or _lizard, cache_file or LIZARD_CACHE
    key = " ".join([LIZARD, *LIZARD_ARGS])   # ccache's rule: the tool and its arguments in the key
    try:
        cache = json.loads(cache_file.read_text(encoding="utf-8"))
        cache = cache if cache.get("args") == key else {}
    except (OSError, ValueError):
        cache = {}
    files = cache.get("files", {})
    digest = {t: hashlib.sha1((ROOT / t).read_bytes()).hexdigest() for t in targets if not Path(t).is_absolute() and (ROOT / t).is_file()}
    stale = [t for t in targets if t not in digest or files.get(t, {}).get("hash") != digest[t]]
    fresh = run(stale, None) if stale else []
    if fresh is None:
        return None
    by_file = defaultdict(list)
    for f in fresh:
        by_file[f["file"]].append(f)
    by_target = lambda t: by_file.get(Path(t).as_posix(), [])   # lizard's names come back with forward slashes
    for t in stale:   # a file edited while lizard read it is measured again next run, so the cache holds what its hash names
        if t in digest and (ROOT / t).is_file() and hashlib.sha1((ROOT / t).read_bytes()).hexdigest() == digest[t]:
            files[t] = {"hash": digest[t], "funcs": by_target(t)}
    cache_file.parent.mkdir(parents=True, exist_ok=True)
    tmp = cache_file.with_suffix(f".{os.getpid()}.tmp")   # a write another run cannot read half of
    tmp.write_text(json.dumps({"args": key, "files": {k: v for k, v in files.items() if (ROOT / k).is_file()}}), encoding="utf-8")
    os.replace(tmp, cache_file)
    stale = set(stale)
    return [f for t in targets for f in (by_target(t) if t in stale else files[t]["funcs"])]


def _lizard(targets=None, extra=None):
    """One lizard run over the named files, or all of src/.

    `--csv` for a real format rather than a column-aligned table, and `-W /dev/null` so no whitelist lizard finds on its own filters the measurement.
    """
    cmd = ["uv", "run", "--with", LIZARD, "python3", "-m", "lizard",
           *(targets or LIZARD_ROOT), *LIZARD_ARGS, "--csv", "-W", os.devnull, *(extra or [])]
    proc = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, timeout=300)
    out = []
    for r in csv.reader(io.StringIO(proc.stdout)):
        # nloc,ccn,token,param,length,location,file,name,long_name,start,end,nesting
        if len(r) < 12:
            continue
        try:
            out.append({"nloc": int(r[0]), "ccn": int(r[1]), "params": int(r[3]), "file": r[6].replace("\\", "/"), "name": r[7], "start": int(r[9]), "nesting": int(r[11])})
        except ValueError:
            continue
    if not out and (not targets or proc.returncode != 0):   # named files may hold no function; a whole-tree walk finding none, or lizard failing, is a broken run
        print(f"lizard produced no parseable output (uv run --with {LIZARD})", file=sys.stderr)
        print(proc.stderr.strip()[:500], file=sys.stderr)
        return None
    return out


def findings(funcs) -> list:
    """Every (file, rule, function, value) a function earns, one row per rule it breaks."""
    rows = []
    for f in funcs:
        if f["ccn"] > MAX_CCN:
            rows.append((f["file"], "complex function", f["name"], f["ccn"]))
        if f["nloc"] > MAX_NLOC:
            rows.append((f["file"], "long function", f["name"], f["nloc"]))
        if f["nesting"] > MAX_NESTING:
            rows.append((f["file"], "deeply nested", f["name"], f["nesting"]))
        if f["params"] > MAX_PARAMS:
            rows.append((f["file"], "long parameter list", f["name"], f["params"]))
    return rows


def functions_over(funcs) -> int:
    """How many functions break at least one limit, each counted once however many it breaks: the KPI and repo health read this one number."""
    return len({(f["file"], f["start"]) for f in funcs if findings([f])})


# The files `--files` names, measured even before git tracks them: the write-time hook checks a new file the moment it is written.
NAMED: list = []


def scoped_files() -> list:
    """The owned files a per-file rule reads: the ones `--files` names, else every owned file."""
    return [rel for rel in owned_files() if not NAMED or rel in NAMED]


def owned_files() -> list:
    """The code files we own, tracked by git and matched by FILE_GLOBS, less the vendored ones, with the untracked files `--files` names."""
    # A git that does not answer raises: an empty list would read as a tree with nothing to measure.
    # `:(glob)` makes `**` match zero directories too, so src/main.cpp counts as src/**/*.cpp does in a shell.
    globs = [":(glob)" + g for g in FILE_GLOBS]
    proc = subprocess.run(["git", "ls-files", "-z", *globs], cwd=ROOT, capture_output=True, text=True, timeout=60, check=True)
    files = [f for f in proc.stdout.split("\0") if f]   # NUL-separated, so a name with a space stays whole
    if NAMED:   # an untracked file is owned once named, when FILE_GLOBS match it, as git's own pathspecs decide
        new = subprocess.run(["git", "ls-files", "-z", "--others", "--exclude-standard", "--", *globs], cwd=ROOT, capture_output=True, text=True, timeout=60, check=True)
        files += [rel for rel in new.stdout.split("\0") if rel in NAMED]
    # The working tree is what is measured, so a tracked file deleted on disk counts for nothing.
    return [rel for rel in files if not rel.startswith(FILE_EXCLUDE) and (ROOT / rel).exists()]


def clones(root=ROOT, files=None):
    """Every clone jscpd finds among the files we own, as the parsed report, or None when the run produced nothing, which is a broken run rather than a clean tree.

    jscpd comes through npx, which a developer machine with Node has. `root` and `files` name another copy of the tree, as `clones_at_head` does.
    """
    npx = shutil.which("npx")
    if not npx:
        print("jscpd needs npx (node), which the docs build needs as well", file=sys.stderr)
        return None
    with tempfile.TemporaryDirectory() as td:
        # jscpd skips a file over 1,000 lines by default, which would leave the largest files uncompared; the caps lift so every owned file is read.
        proc = subprocess.run([npx, "--yes", "jscpd@4", *(owned_files() if files is None else files),
                               "--min-lines", str(MIN_CLONE_LINES), "--min-tokens", str(MIN_CLONE_TOKENS),
                               "--max-lines", "1000000", "--max-size", "100mb",
                               "--reporters", "json", "--output", td, "--silent"],
                              cwd=root, capture_output=True, text=True, timeout=600)
        report = Path(td) / "jscpd-report.json"
        if not report.exists():
            print("jscpd wrote no report", file=sys.stderr)
            print(proc.stderr.strip()[:500], file=sys.stderr)
            return None
        return json.loads(report.read_text(encoding="utf-8"))


def clones_at_head():
    """The committed tree's clones, as `clones` reports the working tree's: HEAD's copy of the directories we own files in, unpacked on its own and scanned the same way. None when it cannot be read."""
    owned = owned_files()
    at_head = set(subprocess.run(["git", "ls-tree", "--name-only", "HEAD"], cwd=ROOT, capture_output=True, text=True).stdout.split())
    tops = sorted({rel.split("/", 1)[0] for rel in owned if "/" in rel} & at_head)   # a folder new since HEAD has no copy there to read
    with tempfile.TemporaryDirectory() as td:
        archive = subprocess.run(["git", "archive", "HEAD", "--", *tops], cwd=ROOT, capture_output=True, timeout=120)
        if archive.returncode != 0:
            return None
        subprocess.run(["tar", "-x", "-C", td], input=archive.stdout, check=True, timeout=120)
        return clones(Path(td), [rel for rel in owned if (Path(td) / rel).exists()])


def clone_pair(clone) -> tuple:
    """The two files a clone lies in, in one order, relative to the tree it was found in."""
    return tuple(sorted((clone["firstFile"]["name"], clone["secondFile"]["name"])))


def clone_rows(report) -> tuple:
    """A clone counts under both files it is in, so either file's edit clears its row; plus the share and the count of duplicated lines, for the headline."""
    rows = []
    for d in report.get("duplicates", []):
        a, b = d["firstFile"], d["secondFile"]
        rel = lambda f: os.path.relpath(f["name"], ROOT) if os.path.isabs(f["name"]) else f["name"]
        lines = int(d.get("lines", 0))
        # From the start and the length: jscpd's end field is wrong on some second files, while its line count holds.
        start = lambda f: int(f.get("startLoc", {}).get("line", f.get("start", 0)))
        for here, there in ((a, b), (b, a)):
            rows.append((rel(here), "duplicated block",
                         f"lines {start(here)}-{start(here) + lines - 1}, also in {rel(there)}:{start(there)}", lines))
    total = report.get("statistics", {}).get("total", {})
    return rows, (float(total.get("percentage", 0.0)), int(total.get("duplicatedLines", 0)))


def large_files() -> list:
    """Every owned code file over the line limit, as (file, rule, name, lines) rows like a function's."""
    rows = []
    for rel in scoped_files():
        lines = sum(1 for _ in open(ROOT / rel, encoding="utf-8", errors="replace"))
        if lines > MAX_FILE_LINES:
            rows.append((rel, "large file", rel.rsplit("/", 1)[-1], lines))
    return rows


# A vendor SDK header, or a preprocessor branch on the target, which only src/platform may hold.
_PLATFORM_RE = re.compile(r'#include\s*[<"](?:esp_|freertos/|driver/|hal/|soc/|SDL|wiringPi|pigpio|Arduino\.h|QNEthernet|LittleFS|SdFat|SD\.h|DMAChannel|CrashReport|imxrt)'
                          r'|#(?:if|elif)(?:n?def\s+|\s+defined\s*\(\s*)(?:ESP_PLATFORM|CONFIG_IDF|__APPLE__|__linux__|_WIN32|__IMXRT1062__|TEENSYDUINO|ARDUINO_TEENSY41)')


def boundary_findings(rel: str, lines) -> list:
    """The platform boundary in one firmware file: platform code stays in src/platform. The domain boundary, core without light, is the build's (CMakeLists.txt, mm_core)."""
    if not rel.startswith("src/") or rel.startswith(("src/platform/", "src/ui/")) or not rel.endswith((".h", ".cpp")):
        return []
    rows = []
    for n, line in enumerate(lines, 1):
        code = line.split("//")[0].strip()
        if _PLATFORM_RE.search(code):
            rows.append((rel, PLATFORM, f"line {n}: {code}", 1))
    return rows


def boundary_rows() -> list:
    """Every platform boundary crossing among the files we own."""
    rows = []
    for rel in scoped_files():
        with open(ROOT / rel, encoding="utf-8", errors="replace") as f:
            rows += boundary_findings(rel, f)
    return rows


def registered_types() -> set:
    """The factory's type names, from the one reader check_devices owns."""
    from check_devices import registered_types as read
    return read()


_STRING_WORD_RE = re.compile(r"""(['"`])(\w+)\1""")


def ui_type_rows(types: set) -> list:
    """Every registered type the browser code names in a string, less the containers the UI is built from."""
    rows = []
    for rel in scoped_files():
        # The migration table names a type to scope each rename, which is its job, as it is no one's in spread_rows.
        if not (rel.startswith("src/ui/") and rel.endswith(".js")) or rel in _NO_ONES_FILES:
            continue
        with open(ROOT / rel, encoding="utf-8", errors="replace") as f:
            for n, line in enumerate(f, 1):
                for m in _STRING_WORD_RE.finditer(line.split("//")[0]):
                    if m.group(2) in types and m.group(2) not in UI_CONTRACT:
                        rows.append((rel, UI_TYPE, f"line {n}: '{m.group(2)}'", 1))
    return rows


_NO_ONES_FILES = {"src/module_types.cpp", "src/ui/migrate.js", "test/js/migrate.test.mjs"}


def spread_rows(types: set) -> list:
    """Each type named in more than MAX_SPREAD files beyond its own, as a row on the header that declares it.

    A type's own files are the ones named for it (its header, its implementation, its tests). The registry that lists every type, and the migration table that names a type to scope each rename, are no one's.
    """
    named = defaultdict(set)
    home = {}
    for rel in owned_files():
        text = (ROOT / rel).read_text(encoding="utf-8", errors="replace")
        for word in set(re.findall(r"\b[A-Z]\w+\b", text)) & types:
            named[word].add(rel)
            # The header named for the type, else one defining it: a forward declaration ends in `;`.
            if rel.startswith("src/") and rel.endswith(".h") and (
                    Path(rel).stem == word or re.search(rf"\b(?:class|struct)\s+{word}\b(?!\s*;)", text)):
                if Path(rel).stem == word or word not in home:
                    home[word] = rel
    rows = []
    for t in sorted(named):
        own = {f for f in named[t] if Path(f).stem == t or Path(f).stem.startswith(f"unit_{t}")}
        others = named[t] - own - _NO_ONES_FILES
        if len(others) > MAX_SPREAD:
            rows.append((home.get(t, "src/module_types.cpp"), SPREAD, f"{t} in {len(others)} files", len(others)))
    return rows


class BuildMissing(Exception):
    """The host build the hot path is read from is absent or does not compile."""


def build_warnings() -> str | None:
    """The host build's saved compiler warnings, which the hot path and the stack frames are read from.

    None when this host's compiler cannot measure them (no Clang 20 -Wfunction-effects), which skips both rules; BuildMissing when the build is absent or fails, which fails the run rather than reading as a clean tree.
    """
    import check_nonblocking as nb
    build_dir = nb.check_clang_tidy._host_build_dir()
    if not (build_dir / "CMakeCache.txt").exists():
        raise BuildMissing(f"No build in {build_dir.relative_to(ROOT)}: run `uv run moondeck/build/build_host.py` first.")
    if not nb.function_effects_enabled(build_dir):
        print("The host build carries no -Wfunction-effects (it needs Clang 20+), so the hot path cannot be measured here.", file=sys.stderr)
        return None
    out = nb.build_output(build_dir)
    if out is None:
        raise BuildMissing("The host build failed, so the hot path cannot be read.")
    return out


def hotpath_rows(out: str) -> list:
    """One row per render-path call site that can block or allocate, a float conversion at a formatTo site included."""
    import check_nonblocking as nb
    rows = [(r["file"], HOT_PATH, f"{r['callee']} in {r['fn'] or '?'}", 1) for r in nb.collect(out)]
    for site in nb.float_conversions_on_the_hot_path():
        file, line = site.rsplit(":", 1)
        rows.append((file, HOT_PATH, f"a float conversion at formatTo, line {line}", 1))
    return rows


def _repo_relative(path: str) -> str:
    """A path from the repository root with forward slashes, whatever the separators and the checkout's own location."""
    p = Path(path.replace("\\", "/"))
    return (p.relative_to(ROOT) if p.is_absolute() and p.is_relative_to(ROOT) else p).as_posix()


def _is_test_object(entry: dict) -> bool:
    """Whether a compilation database entry compiles a file under test/; `file` may be relative to `directory`, and normpath folds its `..` lexically, keeping a symlinked checkout's path."""
    return _repo_relative(os.path.normpath(os.path.join(entry.get("directory", ""), entry["file"]))).startswith("test/")


def release_warnings(out: str) -> str:
    """The saved warnings of the objects the release builds, leaving out the test objects: a test object compiles its own copy of an inline function, whose frame no device runs."""
    import check_nonblocking as nb
    build_dir = nb.check_clang_tidy._host_build_dir()
    release = nb.saved_findings(build_dir, keep=lambda e: not _is_test_object(e))
    return release if release is not None else out


_FRAME_RE = re.compile(r"^(?P<path>[^:\n]+):(?P<line>\d+):\d+: warning: stack frame size \((?P<size>\d+)\) "
                       r"exceeds limit \(\d+\) in '(?P<fn>[^']*)' \[-Wframe-larger-than\]", re.M)


def stack_rows(out: str) -> list:
    """One row per firmware function whose frame the compiler measured over MAX_FRAME, each template instance its own function."""
    owned = {r for r in owned_files() if r.startswith("src/")}
    seen = {}
    for m in _FRAME_RE.finditer(out):
        path = m.group("path")
        rel = os.path.relpath(path, ROOT) if os.path.isabs(path) else path
        if rel not in owned:
            continue   # the SDK's headers and the vendored ones are not ours to shrink
        fn = m.group("fn")
        # Keyed on the whole signature, so two overloads of one name stay two functions.
        name = fn.split("(")[0].split(" ")[-1].removeprefix("mm::") or fn or "?"
        seen[(rel, fn)] = (rel, STACK, f"{name}, line {m.group('line')}", int(m.group("size")))
    return list(seen.values())


# Buffer memory the light domain takes by hand: an array `new T[n]`, or a malloc-family or platform::alloc call.
# A factory's `new Peripheral()` is not one: it creates an object its owner holds, which is no buffer a ScratchBuffer could size.
# `new (std::nothrow) T[n]` is the same buffer; a placement `new (slot) T` constructs into memory someone else took.
_ALLOC_RE = re.compile(r"\bnew\s*(?:\(\s*std::nothrow\s*\)\s*)?[A-Za-z_][\w:<>]*\s*\["
                       r"|\b(?:malloc|calloc|realloc|heap_caps_malloc|platform::alloc)\s*\(")


def _line_rows(prefixes: tuple, rule: str, hit) -> list:
    """Every code line under the prefixes that `hit` accepts once its comment is cut, one row per line."""
    rows = []
    for rel in scoped_files():
        if not rel.startswith(prefixes) or rel.endswith(".js"):
            continue
        with open(ROOT / rel, encoding="utf-8", errors="replace") as f:
            for n, line in enumerate(f, 1):
                code = line.split("//")[0]
                if hit(code):
                    rows.append((rel, rule, f"line {n}: {code.strip()[:60]}", 1))
    return rows


def raw_alloc_rows() -> list:
    """Every hand allocation in src/light, which the architecture homes in a ScratchBuffer member; comments do not count."""
    return _line_rows(("src/light/",), RAW_ALLOC, _ALLOC_RE.search)


# A static variable declaration: its type and name come before any `(`, so a static function never matches, and a line naming const or constexpr is flash.
_CONST_RE = re.compile(r"\b(?:const|constexpr)\b")   # the whole word, so a name such as `constraint` or `constructor` is no flash
_STATIC_VAR_RE = re.compile(r"^\s*(?:inline\s+)?static\s+(?:inline\s+)?[\w:<>,\s*&]+?[\s*&]\w+\s*(?:\[[^\]]*\]\s*)*(?:=|;|\{)")


def mutable_static_rows() -> list:
    """Every non-const static variable in src/core and src/light, namespace-scope, function-local or class member, each a RAM cost a module that never runs would still pay."""
    return _line_rows(("src/core/", "src/light/"), MUTABLE_STATIC, lambda code: not _CONST_RE.search(code) and _STATIC_VAR_RE.match(code))


_GUARD_RE = re.compile(r"^\s*#\s*ifndef\s+\w+_(?:H|HPP|H_)\b", re.MULTILINE)
_USING_RE = re.compile(r"^\s*using\s+namespace\b")
_DOUBLE_RE = re.compile(r"\bdouble\b")


def _firmware(rel: str) -> bool:
    """A C++ file of the firmware's sources; the vendored ones are already out of owned_files()."""
    return rel.startswith("src/") and rel.endswith((".h", ".cpp"))


_CHAR_LITERAL_RE = re.compile(r"'(?:\\.|[^\\'])'")


def _code_lines(lines) -> list:
    """Each line's code, read in one lexical pass as a compiler does: a string or a character literal emptied, a comment cut, a block comment across every line it spans, so a quote inside a comment stays comment and a `/*` inside a string stays string."""
    out, in_block = [], False
    for line in lines:
        code, i, n = [], 0, len(line)
        while i < n:
            if in_block:
                end = line.find("*/", i)
                in_block, i = end < 0, n if end < 0 else end + 2
                continue
            if line.startswith("//", i):
                break
            if line.startswith("/*", i):
                in_block, i = True, i + 2
                continue
            literal = _CHAR_LITERAL_RE.match(line, i) if line[i] == "'" else None
            if literal:
                code.append("''")
                i = literal.end()
                continue
            if line[i] == '"':
                j = i + 1
                while j < n and line[j] != '"':
                    j += 2 if line[j] == "\\" else 1
                code.append('""')
                i = j + 1
                continue
            code.append(line[i])
            i += 1
        out.append("".join(code))
    return out


def header_findings(rel: str, text: str) -> list:
    """The two header rules of one file under src/: it guards with `#pragma once`, and it never says `using namespace`."""
    if not (_firmware(rel) and rel.endswith(".h")):
        return []
    rows = []
    if "#pragma once" not in text or _GUARD_RE.search(text):
        rows.append((rel, NO_PRAGMA, "guards with #ifndef or not at all", 1))
    for n, (line, code) in enumerate(zip(text.splitlines(), _code_lines(text.splitlines())), 1):
        if _USING_RE.match(code):
            rows.append((rel, HEADER_USING, f"line {n}: {line.strip()[:60]}", 1))
    return rows


def double_findings(rel: str, lines) -> list:
    """Every line naming the type `double` in one firmware file; the host's own platform code and vendored files are not firmware."""
    if not _firmware(rel) or rel.startswith("src/platform/host/"):
        return []
    rows = []
    for n, code in enumerate(_code_lines(lines), 1):   # a word in a string or a comment is no type
        if _DOUBLE_RE.search(code):
            rows.append((rel, FIRMWARE_DOUBLE, f"line {n}: {code.strip()[:60]}", 1))
    return rows


_DEFINE_LITERAL_RE = re.compile(r'^\s*#\s*define\s+(\w+)\s+\(?-?(?:0x[0-9a-fA-F]+|\d[\d.]*[uUlLfF]*|"[^"]*")\)?\s*(?://.*)?$')
_FLAG_TEST_RE = re.compile(r"^\s*#\s*(?:if|ifdef|ifndef|elif)\b(.*)$")
_RTTI_RE = re.compile(r"\b(?:dynamic_cast|typeid)\b")
_RELATIVE_INCLUDE_RE = re.compile(r'^\s*#\s*include\s*[<"](?:[^">]*/)?\.\.?/')


def tested_names(texts) -> set:
    """The names any #if, #ifdef, #ifndef or #elif in the files mentions: a macro the preprocessor tests is a flag."""
    names = set()
    for text in texts:
        for line in text.splitlines():
            if m := _FLAG_TEST_RE.match(line):
                names |= set(re.findall(r"\w+", m.group(1)))
    return names


def define_findings(rel: str, lines, tested: set) -> list:
    """Every `#define NAME <number or string>` in one firmware file that no #if tests, outside the platform layer: a constant written as a macro."""
    if not _firmware(rel) or rel.startswith("src/platform/"):
        return []
    rows = []
    for n, line in enumerate(lines, 1):
        if (m := _DEFINE_LITERAL_RE.match(line)) and m.group(1) not in tested:
            rows.append((rel, DEFINE_CONSTANT, f"line {n}: {line.strip()[:60]}", 1))
    return rows


def rtti_findings(rel: str, lines) -> list:
    """Every `dynamic_cast` or `typeid` in one firmware file; the build has no runtime type information."""
    if not _firmware(rel) or rel.startswith("src/platform/host/"):
        return []
    return [(rel, RTTI, f"line {n}: {line.strip()[:60]}", 1) for n, (line, code) in enumerate(zip(lines, _code_lines(lines)), 1) if _RTTI_RE.search(code)]


def relative_include_findings(rel: str, lines) -> list:
    """Every `#include` in one firmware file whose path steps through `.` or `..`, which would reach past core's include root (CMakeLists.txt, mm_core)."""
    if not _firmware(rel):
        return []
    return [(rel, RELATIVE_INCLUDE, f"line {n}: {line.strip()[:60]}", 1) for n, line in enumerate(lines, 1) if _RELATIVE_INCLUDE_RE.match(line)]


def style_rows() -> list:
    """The header, `double`, constant-macro, RTTI and include-path rules over every firmware file we own."""
    texts = {rel: (ROOT / rel).read_text(encoding="utf-8", errors="replace") for rel in owned_files() if _firmware(rel)}
    tested = tested_names(texts.values())   # the flags any file tests, so every file is read even when `--files` names one
    rows = []
    for rel, text in texts.items():
        if NAMED and rel not in NAMED:
            continue
        lines = text.splitlines()
        rows += (header_findings(rel, text) + double_findings(rel, lines) + define_findings(rel, lines, tested) + rtti_findings(rel, lines)
                 + relative_include_findings(rel, lines))
    return rows


def counts(rows) -> dict:
    """The counts the ratchet compares: one per rule plus the total."""
    now = Counter(rule for _, rule, _, _ in rows)
    now["(total)"] = len(rows)
    return dict(now)


DUPLICATED = "(duplicated lines)"   # recorded for the commit's account, not ratcheted: the duplicated block rule is the count that only falls


def committed_counts() -> dict | None:
    """The committed counts, per rule and in total."""
    return _ratchet.committed_counts(COUNTS)


def changed_lines() -> dict:
    """Lines added and removed under src/ and test/ since the last commit, staged or not, new files included."""
    out = {"src": [0, 0], "test": [0, 0]}
    diff = subprocess.run(["git", "diff", "HEAD", "--numstat", "--", "src", "test"], cwd=ROOT,
                          capture_output=True, text=True, timeout=60, check=True).stdout
    for line in diff.splitlines():
        added, removed, path = line.split("\t", 2)
        if added != "-":   # a binary file has no lines
            out[path.split("/")[0]][0] += int(added)
            out[path.split("/")[0]][1] += int(removed)
    new = subprocess.run(["git", "ls-files", "--others", "--exclude-standard", "--", "src", "test"], cwd=ROOT,
                         capture_output=True, text=True, timeout=60, check=True).stdout
    for rel in new.split():
        out[rel.split("/")[0]][0] += sum(1 for _ in open(ROOT / rel, encoding="utf-8", errors="replace"))
    return out


def account_line(lines: dict, base: dict | None, now: dict | None, dup_base: int | None, dup_now: int | None) -> str:
    """One line for a commit message: what it added and removed, and what it did to the code findings and duplication."""
    parts = [f"{area} +{a}/-{r} lines" for area, (a, r) in lines.items()]
    if base and now and base != now:
        was, total = base.get("(total)", 0), now.get("(total)", 0)
        moved = [f"{rule} {now.get(rule, 0) - base.get(rule, 0):+d}" for rule in sorted(set(base) | set(now))
                 if rule != "(total)" and now.get(rule, 0) != base.get(rule, 0)]
        parts.append(f"code findings {was} -> {total}" + (f" ({', '.join(moved)})" if moved else ""))
    if dup_base is not None and dup_now is not None:
        parts.append(f"duplicated lines {dup_base} -> {dup_now} ({dup_now - dup_base:+d})")
    return "Commit: " + " | ".join(parts)


def account() -> str:
    """This change's account against the last commit, reading the counts as the last run of this check wrote them."""
    before, after = _ratchet.committed_counts(COUNTS), _ratchet.current_counts(COUNTS)
    def rules(c):
        return {k: v for k, v in c.items() if k != DUPLICATED} if c else None
    return account_line(changed_lines(), rules(before), rules(after),
                        before.get(DUPLICATED) if before else None, after.get(DUPLICATED) if after else None)


def record(rows, duplicated=None) -> None:
    """Keep this run's counts with the tree, so the commit that carries them makes them the number to beat and their git history is the trend."""
    _ratchet.record(COUNTS, counts(rows) | ({DUPLICATED: duplicated[1]} if duplicated is not None else {}))


def _table(rows) -> str:
    """Findings as text, worst first, for a module run or a rise."""
    def over(r):
        return r[3] / LIMITS[r[1]]
    lines = []
    for file, rule, name, value in sorted(rows, key=lambda r: -over(r)):
        lines.append(f"  {value:>4}  {rule:<17} {name.removeprefix('mm::'):<40} {file}")
    return "\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--module", help="Report only this module's source files, without recording anything.")
    ap.add_argument("--files", nargs="+", help="Report only these source files' findings, without recording anything: the write-time hook's view.")
    ap.add_argument("--account", action="store_true", help="Print this change's account against the last commit, without measuring.")
    args = ap.parse_args()
    if args.account:
        print(account())
        return 0

    if args.files:   # every spelling of a path, relative, ./-prefixed or absolute, as the rows name it
        NAMED[:] = [Path(f).resolve().relative_to(ROOT).as_posix() for f in args.files]
    named_src = [f for f in NAMED if f.startswith("src/") and not f.startswith(("src/ui/", "src/platform/host/vendor/")) and (ROOT / f).is_file()]
    funcs = (measure(targets=named_src) if named_src else []) if args.files else measure()   # the named files alone: lizard reads no more
    unmeasured = funcs is None
    if unmeasured and not args.files:
        return 2
    funcs = funcs or []   # `--files` still reports the rules that read no function, and says the measurement is missing below
    # Clones are found repo-wide, so the module view leaves them to the full run rather than pay for that pass per module.
    partial = args.module or args.files
    report = None if partial else clones()
    if report is None and not partial:
        return 2
    dup_rows, duplicated = clone_rows(report) if report else ([], None)
    types = registered_types()
    rows = (findings(funcs) + dup_rows + large_files() + boundary_rows() + ui_type_rows(types) + ([] if args.files else spread_rows(types))   # a type's spread is a whole-tree rule
            + raw_alloc_rows() + mutable_static_rows() + style_rows())
    # The hot path is a full rebuild, so the module view leaves it to the full run as it does clones; check_nonblocking --module is its detailed view.
    try:
        warnings = None if partial else build_warnings()
    except BuildMissing as e:
        print(e, file=sys.stderr)
        return 2
    hot = None
    if warnings is not None:
        hot = hotpath_rows(warnings)
        rows += hot + stack_rows(release_warnings(warnings))

    if partial:
        if args.files:
            only = NAMED
        else:
            import check_clang_query
            only = check_clang_query.module_files(args.module)
        if not only:
            print(f"No source files for module '{args.module}'.", file=sys.stderr)
            return 2
        rows = [r for r in rows if r[0] in only]
        if rows or args.module:
            print(f"{args.module or 'Code'}: {len(rows)} finding(s) in {', '.join(only)}")
            print(_table(rows))
        if unmeasured:
            return 2   # the findings above stand; the exit says the function rules were not measured
        return 1 if args.files and errors_in(rows) else 0

    # The findings in the one shape every check keeps, which the test page shows; a rule this host cannot measure is left out rather than recorded as zero.
    if _findings.is_real(COUNTS):
        measured = [r for r in RULES if hot is not None or r not in (HOT_PATH, STACK)]
        _findings.write("check_code", {r: d for r, d in rules().items() if r in measured},
                        [{"rule": rule, "message": name, "file": file, "value": value, "level": "error" if rule in ERROR_RULES else "warning"}
                         for file, rule, name, value in rows])
    base = {k: v for k, v in (committed_counts() or {}).items() if k != DUPLICATED} or None
    if hot is None:
        # A host without Clang 20's -Wfunction-effects cannot count the hot path: every other rule still ratchets, and the counts keep the last full run rather than losing that rule.
        print(f"SKIP {HOT_PATH}: not measurable on this host (it needs Clang 20+), so code.json is left as it is.")
        base = {k: v for k, v in (base or {}).items() if k not in (HOT_PATH, STACK, "(total)")} or None
        now = {k: v for k, v in counts(rows).items() if k != "(total)"}
    else:
        record(rows, duplicated)
        now = counts(rows)
    rose = risen(base, now)
    print(f"Code check: {len(rows)} finding(s), {', '.join(f'{RULES[r]}: {n}' for r, n in Counter(x[1] for x in rows).items())}.")
    if rose:
        print("\nROSE against the committed counts. These only shrink:")
        for rule, was, now in rose:
            print(rise_line(rule, was, now, WHOLE_TREE))
        print("  Simplify what this change touched, or say in the commit why the rule itself changed.")
    errors = errors_in(rows)
    if errors:
        print("\nERRORS. These fail the gate, since the rule stays at zero:")
        for file, rule, name, _ in errors:
            print(f"  {file}: {rule}: {name}  ({FIXES[rule]})")
    print("\nThe move per rule: " + "; ".join(f"{r}: {FIXES[r]}" for r in RULES) + ".\nRules: the check_code card on the test page, docs/reference/tests.md.")
    return 1 if rose or errors else 0


if __name__ == "__main__":
    sys.exit(main())
