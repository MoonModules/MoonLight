#!/usr/bin/env python3
"""Measure the repo's current state into `docs/reference/metrics/`: the lean-o-meter.

The v4 goal is a system that stays small as it gains features, and the honest way to know
whether that is happening is to measure it every commit rather than to assert it. This
writes ONE small file holding only the CURRENT numbers: flash per firmware variant, tick
and FPS per target, lines of code by area, comment density, test counts, docs inventory.

**The file never grows, because the history is git's.** `git log -p docs/reference/metrics/repo-health.json`
is the trend; the file itself is a snapshot. That is the whole design: no accumulating
log, no rolling window, no second source of truth to prune later.

**Soft ratchet, by intent.** Nothing here fails a build or blocks a commit. The gate
prints the delta against the committed file before overwriting it, so growth is visible
while you work, and the file's diff shows it again in review. The judgment stays human:
these numbers count things, they cannot tell a valuable comment from a restating one, or
a load-bearing test from a trivial one.

Every measurement is deterministic and dependency-free (git ls-files, file reads, stat),
so two machines agree and a number never moves for a reason nobody can explain.

Usage:
  uv run moondeck/check/repo_health.py            # print the snapshot + delta, write nothing
  uv run moondeck/check/repo_health.py --write    # write docs/reference/metrics/repo-health.* (KPI gate does this)
"""

import argparse
import datetime as _dt
import time as _time
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent

# This host's metrics key, spelled in one place (moondeck/_host.py).
sys.path.insert(0, str(ROOT / "moondeck"))
from _host import host_target  # noqa: E402
# The firmware registry, so carry-forward can drop rows for variants that no longer exist
# (see merge_carry_forward). Same single source of truth check_firmwares.py reads.
sys.path.insert(0, str(ROOT / "moondeck" / "build"))
from build_esp32 import APP_BIN, FIRMWARES, table_from_fragments  # noqa: E402
from idf_env import find_idf, idf_env  # noqa: E402
import flash_split  # noqa: E402 (beside this file; the commit's flash change by kind)
from build_host import host_binary  # noqa: E402 (one definition of where it lands)
from build_teensy import FIRMWARES as TEENSY_FIRMWARES, UPDATE_IMAGE_BYTES as TEENSY_UPDATE_BYTES, hex_image_bytes, hex_path  # noqa: E402
HEALTH_FILE = ROOT / "docs" / "reference" / "metrics" / "repo-health.json"
# The same snapshot as a table a human reads: units applied, ratios as percentages, areas
# grouped. The JSON stays the source the delta is computed from; this is the view. Both
# are generated from one measurement, so they cannot disagree.
HEALTH_MD = ROOT / "docs" / "reference" / "metrics" / "repo-health.md"

# Source areas measured separately: the core/light split is the one the architecture cares
# about (core is meant to grow slower than the domain), and the rest are the other places
# code accumulates.
AREAS = {
    "core": "src/core",
    "light": "src/light",
    "platform": "src/platform",
    "ui": "src/ui",
    "test": "test",
    "moondeck": "moondeck",
}

CODE_SUFFIXES = {".h", ".cpp", ".c", ".js", ".py"}


def _git_files(prefix):
    """Tracked files under `prefix`. Tracked-only on purpose: a build artifact or a local
    scratch file is not repo state, and counting it would make the number depend on
    whatever happens to sit in the working tree."""
    out = subprocess.run(["git", "ls-files", prefix], cwd=ROOT,
                         capture_output=True, text=True).stdout
    return [ROOT / line for line in out.splitlines() if line.strip()]


def _read(path):
    return path.read_text(encoding="utf-8", errors="replace")


def measure_loc():
    """Lines of code per area, counting only source files."""
    loc = {}
    for area, prefix in AREAS.items():
        total = 0
        for f in _git_files(prefix):
            # vendor/ holds upstream single-header code (miniaudio); its ~96k lines are not
            # our repo's size and would drown every LOC trend they sit in.
            if "/vendor/" in f.as_posix():
                continue
            if f.suffix in CODE_SUFFIXES and f.is_file():
                total += _read(f).count("\n")
        loc[area] = total
    return loc


def measure_comments():
    """Comment lines and their share of each area's source.

    Crude by design: it counts `//`, `///` and `#` line comments, not block comments or
    trailing ones. The absolute number is not the point; the *direction* is, and this
    catches the drift the comment-diet rule exists to notice.
    """
    out = {}
    for area, prefix in AREAS.items():
        comment_lines = code_lines = 0
        for f in _git_files(prefix):
            if "/vendor/" in f.as_posix():
                continue   # upstream single-header code (miniaudio): not our comments
            if f.suffix not in CODE_SUFFIXES or not f.is_file():
                continue
            for line in _read(f).splitlines():
                s = line.strip()
                if not s:
                    continue
                code_lines += 1
                if s.startswith("//") or (f.suffix == ".py" and s.startswith("#")):
                    comment_lines += 1
        out[area] = {
            "lines": comment_lines,
            "ratio": round(comment_lines / code_lines, 3) if code_lines else 0.0,
        }
    return out


# Firmwares whose binary was actually measured this run, as opposed to carried forward from the
# previous one. Without this the report cannot tell "built, and unchanged" from "not built", and a
# carried-forward row reads as a result: exactly the false reassurance the freshness rule exists
# to prevent, moved one step later.
MEASURED_THIS_RUN = set()

# How long a carried number may go unmeasured before the report calls it stale. A carry is correct
# (the alternative, dropping the row, loses the only number there is), but an UNBOUNDED carry is
# not: esp32p4rev1-eth and esp32s31 both held a byte-identical value across eight commits while the
# code moved under them, and when they were finally rebuilt the accumulated growth landed as a
# single +274 KB / +238 KB jump that read as though one commit had caused it. Seven days is long
# enough that an untouched target stays quiet, short enough that a drifting one is caught while the
# cause is still findable.
STALE_AFTER_DAYS = 7

# When each firmware's size was last actually measured, ISO dates keyed by firmware. Stored in its
# own section rather than inside `flash`, which is a plain name->bytes map the report renders row
# by row: a non-firmware key there becomes a phantom target in the table.
MEASURED_DATES = {}

# How recently a binary must have been built to count as measured rather than carried. A window
# rather than a source-timestamp comparison: what matters is that this target was built during the
# work being reported, not whether a file was touched afterwards.
MEASURED_WITHIN_HOURS = 12

# Each firmware measured this run, split into new, removed, grown and shrunk symbols against the last commit's
# measurement. Kept out of the JSON, which is a snapshot: a split is a change, and the next run would report its delta.
FLASH_SPLIT = {}


def app_partition_bytes(firmware):
    """The app slot's size for `firmware`, from the partition CSV its build actually used.

    The ceiling a firmware is measured against is not a constant: the variants use different
    tables (4 MB classic, 8 MB S3, 16 MB OTA), so a raw KB number says nothing about how close
    to full a target is. Returns 0 when it cannot be determined, and the caller then simply omits
    the capacity rather than guessing one.

    Resolved from the firmware REGISTRY, not from a generated sdkconfig in the local build dir.
    The build dir version answered "what did this machine last configure", which is a different
    question: a stale dir here named a pre-MoonBase table and reported `esp32` at 111% of a slot
    it sits comfortably inside, while four targets with no build dir on this host lost their
    capacity entirely. Two hosts now write this file, so a number that depends on which build
    dirs happen to exist locally cannot hold. `table_from_fragments` applies the same
    last-fragment-wins layering the build does, so the answer is the one the build would reach.
    """
    entry = FIRMWARES.get(firmware)
    if not entry:
        return 0
    csv = table_from_fragments(entry.get("fragments") or [])
    if not csv or not csv.exists():
        return 0
    # The OTA slot, not merely the first app row: the MoonBase tables put a small `factory`
    # recovery image first (896 KB), and measuring the firmware against THAT reports a target
    # as 196% full when it is comfortably inside its real 2496 KB slot. The ota_0 slot is where
    # the firmware actually lands, and ota_1 equals it by construction.
    factory = 0
    for line in csv.read_text(errors="ignore").splitlines():
        if line.lstrip().startswith("#"):
            continue
        parts = [c.strip() for c in line.split(",")]
        if len(parts) >= 5 and parts[1] == "app":
            try:
                size = int(parts[4], 0)
            except ValueError:
                continue
            if parts[2].startswith("ota_"):
                return size
            factory = factory or size
    return factory   # a single-app table has no ota_ slot; its factory slot IS the ceiling


def measure_flash():
    """Built firmware size per variant, in bytes: STALE BINARIES EXCLUDED.

    Only variants whose binary is newer than the sources are reported. A variant that was
    not built this run carries its previous number forward (see merge_carry_forward) rather
    than vanishing: a docs-only commit genuinely did not change any firmware size.

    The freshness rule is what makes the carry-forward honest. Reporting whatever `.bin`
    happens to sit in a build dir means a months-old artifact is re-measured as if it were
    this commit's, and the delta printed against the baseline is then pure noise. On a bench
    holding five old firmwares that produced "−230 KB ✓", "−193 KB ✓", "−279 KB ✓" in one run,
    for firmwares nobody had rebuilt, because the baseline had been recorded on a different
    machine. A metric that moves when nothing was built is worse than a missing one: it is
    read as a result. A binary built within MEASURED_WITHIN_HOURS counts; anything older is
    carried and aged, so a number nobody has refreshed says so rather than passing as current.
    """
    flash = {}
    env = None   # the toolchain's PATH, looked up once and only when a firmware was built
    build = ROOT / "build"
    if not build.exists():
        return flash
    for d in sorted(build.glob("esp32-*")):
        binary = d / APP_BIN
        if not binary.exists():
            continue                       # never built here: carry the previous number forward
        firmware = d.name.replace("esp32-", "", 1)
        # Measured means BUILT DURING THIS WORK, not "newer than every source". The stricter rule
        # (binary newer than its newest source) rejected a binary whose source was merely touched
        # afterwards, which is a real measurement of essentially this code, and it cost a full
        # rebuild of every target to say a number the build had already produced. What the report
        # needs to know is whether somebody built this target while working, and the next commit
        # measures again regardless. One stat, so the size recorded and the age judged describe the
        # same file even if a build lands mid-loop.
        st = binary.stat()
        if (_time.time() - st.st_mtime) > MEASURED_WITHIN_HOURS * 3600:
            continue                       # from an older session: carry it, and let it age
        flash[firmware] = st.st_size
        MEASURED_THIS_RUN.add(firmware)
        MEASURED_DATES[firmware] = _dt.date.today().isoformat()
        elf = binary.with_suffix(".elf")
        if elf.exists():
            env = env if env is not None else _toolchain_env()
            parts = flash_split.measure(d, elf, st.st_size, _head(), env)
            if parts:
                FLASH_SPLIT[firmware] = parts
    # The Teensy images, under the same freshness rule: the bytes each HEX file writes to flash.
    for firmware in TEENSY_FIRMWARES:
        image = hex_path(firmware)
        if image.exists() and (_time.time() - image.stat().st_mtime) <= MEASURED_WITHIN_HOURS * 3600:
            flash[firmware] = hex_image_bytes(image)
            MEASURED_THIS_RUN.add(firmware)
            MEASURED_DATES[firmware] = _dt.date.today().isoformat()
    # The host binary, located by build_host.host_binary() so this and collect_kpi.py
    # cannot name different files in the same run. A bare build/MoonLight matched nothing off
    # macOS, so this metric silently carried a foreign machine's number forward while reading as
    # a measurement: the same defect the firmware freshness rule above exists to prevent.
    #
    # Held to the SAME rule as the firmwares rather than trusting the build gate to have just
    # built it. That gate does, but `collect_kpi.py --commit` is also run standalone, where nothing
    # builds first, and a rule that holds only inside one caller is not a rule.
    binary = host_binary()
    if binary:
        st = binary.stat()
        if (_time.time() - st.st_mtime) <= MEASURED_WITHIN_HOURS * 3600:
            host = host_target()  # keyed per host (moondeck/_host.py)
            flash[host] = st.st_size
            MEASURED_THIS_RUN.add(host)
            MEASURED_DATES[host] = _dt.date.today().isoformat()
    return flash


def _toolchain_env():
    """The environment that puts the ESP32 toolchains' nm on PATH, or this one when ESP-IDF is absent."""
    idf = find_idf()
    return idf_env(idf) if idf else None


def measure_docs():
    """Documentation inventory: the counts the docs-bloat conversation actually turns on."""
    md = [f for f in _git_files("docs") if f.suffix == ".md"]
    plans = [f for f in md if f.parent.as_posix().endswith("docs/work") and f.name.startswith("Plan-")]
    lessons = ROOT / "docs" / "contributing" / "lessons.md"
    claude = ROOT / "CLAUDE.md"
    backlog = [f for f in md if "backlog" in f.as_posix()]
    return {
        "md_files": len(md),
        "md_lines": sum(_read(f).count("\n") for f in md if f.is_file()),
        "plans_files": len(plans),
        "backlog_lines": sum(_read(f).count("\n") for f in backlog if f.is_file()),
        "lessons_lines": _read(lessons).count("\n") if lessons.exists() else 0,
        "claude_md_lines": _read(claude).count("\n") if claude.exists() else 0,
        "moonwalk_kb": _moonwalk_kb(),
    }


def _moonwalk_kb():
    """What a reader downloads to see MoonWalk, the map and its renderer gzipped, from the generator's own summary line; 0 where it cannot run."""
    try:
        line = subprocess.run(["uv", "run", str(ROOT / "moondeck" / "docs" / "gen_moonwalk.py")], cwd=ROOT, capture_output=True, text=True, timeout=120).stdout
        return int(line.rsplit(", ", 1)[-1].split(" KB")[0])
    except (OSError, ValueError, subprocess.SubprocessError):
        return 0


def measure_tests():
    """Test counts. `cases` comes from the test sources rather than a run, so this needs
    no build and cannot report a stale binary's numbers."""
    cases = 0
    for f in _git_files("test"):
        if f.suffix == ".cpp" and f.is_file():
            cases += _read(f).count("TEST_CASE(")
    scenarios = [f for f in _git_files("test/scenarios") if f.suffix == ".json"]
    return {"cases": cases, "scenarios": len(scenarios)}


def measure_complexity():
    """Complexity, the number lizard owns (docs/reference/testing.md § Static analysis).

    The same measurement check_code.py reports per file, so the gate and the trend can never disagree on the count.

    Imported lazily and tolerantly: repo_health must stay runnable when lizard is not
    installed, and a missing tool should carry the previous value forward rather than write a
    misleading 0. (Returning {} lets merge_carry_forward do exactly that.)
    """
    try:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        import check_code
        funcs = check_code.measure()
        if not funcs:
            return {}
        # Identified by where it starts, so two overloads sharing a name stay two functions.
        over = check_code.functions_over(funcs)
        return {
            "functions": len(funcs),
            "over_threshold": over,
            "worst_ccn": max((f["ccn"] for f in funcs), default=0),
        }
    except Exception:
        return {}


def _head():
    """The short SHA the measurement describes."""
    return subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=ROOT,
                          capture_output=True, text=True).stdout.strip()


def _built_label(firmware, measured_on):
    """The Built cell: measured now, carried recently, or carried too long to trust.

    A carry is correct and must stay (dropping the row loses the only number there is), but an
    unbounded one is how a metric goes quietly wrong: the report keeps printing a value nobody has
    checked, and the growth surfaces later as one large jump attributed to whatever commit happened
    to rebuild that target. Aging the carry is what turns that silence into a visible number.
    """
    if firmware in MEASURED_THIS_RUN:
        return "yes"
    if not measured_on:
        return "carried (age?)"       # pre-dates this record: unknown, and honest about it
    try:
        age = (_dt.date.today() - _dt.date.fromisoformat(measured_on)).days
    except ValueError:
        return "carried (age?)"
    if age >= STALE_AFTER_DAYS:
        return f"**STALE {age}d**"
    return f"carried {age}d"


def snapshot(perf=None):
    """The full current-state measurement. `perf` is the tick/FPS block the KPI collector
    already gathered: passed in rather than re-measured, since it needs a running device."""
    head = _head()
    # Both are module-level and describe THIS run, so a second snapshot() in one process must not
    # inherit the first's claims: a target that could not be measured the second time would
    # otherwise still report "yes" and carry a stale date.
    MEASURED_THIS_RUN.clear()
    MEASURED_DATES.clear()
    FLASH_SPLIT.clear()
    flash = measure_flash()          # populates MEASURED_DATES as a side effect, so call it first
    return {
        "commit": head,
        "flash": flash,
        "measured": dict(MEASURED_DATES),
        "perf": perf or {},
        "loc": measure_loc(),
        "comments": measure_comments(),
        "tests": measure_tests(),
        "docs": measure_docs(),
        "complexity": measure_complexity(),
    }


def _valid_snapshot(data, source):
    """A snapshot mapping, or {}, saying so out loud when it is neither.

    merge_carry_forward does `old.get(section, {})`, so a JSON list or scalar would raise, and a
    section holding a list would corrupt the merge. A malformed baseline must not read as "no
    previous numbers" either: that silently reports every metric as new, which looks like a clean
    slate rather than a broken file.
    """
    if not isinstance(data, dict):
        print(f"repo-health: ignoring {source}: expected an object, got {type(data).__name__}",
              file=sys.stderr)
        return {}
    for key in ("flash", "perf", "complexity", "measured"):
        if key in data and not isinstance(data[key], dict):
            print(f"repo-health: ignoring {source}: section '{key}' is "
                  f"{type(data[key]).__name__}, expected an object", file=sys.stderr)
            return {}
    return data


def load_previous():
    """The COMMITTED snapshot, read from git rather than from the working tree.

    The delta is meant to answer "what did this commit change", so the baseline has to be the last
    commit, not whatever a previous run left on disk. Reading the working-tree file made every run
    after the first compare against the run before it, so a second run inside one commit showed a
    delta of ~0 and the real change vanished. Running the check twice must give the same answer.

    Falls back to the working-tree file when git cannot answer (a fresh clone with no commit yet, or
    the file untracked), which keeps a first-ever run working.
    """
    try:
        out = subprocess.run(["git", "show", f"HEAD:{HEALTH_FILE.relative_to(ROOT).as_posix()}"],
                             cwd=ROOT, capture_output=True, text=True, timeout=10)
        if out.returncode == 0:
            return _valid_snapshot(json.loads(out.stdout), "the committed snapshot")
    except json.JSONDecodeError:
        print("repo-health: the committed snapshot is not valid JSON, "
              "falling back to the working tree", file=sys.stderr)
    except (subprocess.SubprocessError, OSError):
        pass
    if not HEALTH_FILE.exists():
        return {}
    try:
        return _valid_snapshot(json.loads(_read(HEALTH_FILE)), str(HEALTH_FILE.name))
    except json.JSONDecodeError:
        print(f"repo-health: {HEALTH_FILE.name} is not valid JSON, treating as empty",
              file=sys.stderr)
        return {}


def load_working_tree():
    """The snapshot on disk, whatever produced it.

    Carry-forward needs the NEWEST numbers, not the committed ones: a board-attached run writes fresh
    perf figures here, and a later boardless run must preserve them rather than reverting to what the
    last commit happened to hold. That is the opposite of what the delta baseline wants, which is why
    the two read from different places.
    """
    if not HEALTH_FILE.exists():
        return {}
    try:
        return _valid_snapshot(json.loads(_read(HEALTH_FILE)), str(HEALTH_FILE.name))
    except json.JSONDecodeError:
        return {}


def merge_carry_forward(new, old):
    """Keep the previous value for anything this run could not measure.

    A commit that did not build the P4 firmware, or ran without a bench board, should not
    silently drop those numbers: the alternative is a file whose contents depend on which
    targets happened to be built, which makes every diff unreadable.

    Carrying forward is bounded by the firmware REGISTRY, not by history: a renamed or
    deleted variant would otherwise linger forever, since nothing ever measures it again to
    overwrite the stale row. `esp32p4-eth` and `esp32p4-eth-wifi` outlived their rename to
    `esp32p4rev1-*` exactly this way. Only `flash` is keyed by firmware; `perf` and
    `complexity` are keyed by platform/metric and are carried forward as they were.
    """
    # Drop rows for ESP32 variants that no longer exist, but keep everything else: `flash`
    # also holds non-firmware targets (`host-*`), which are not in FIRMWARES and must not be
    # filtered out. So the rule is "an esp32* key that is not a known firmware is a ghost",
    # which is exactly what a rename leaves behind and nothing else.
    known = set(FIRMWARES)
    # The measurement dates carry exactly like the values they describe: a target not built this
    # run keeps both its number and the date that number was taken, which is what lets the report
    # age a carry instead of presenting it as current.
    for key in ("flash", "perf", "complexity", "measured"):
        merged = dict(old.get(key, {}))
        if key == "flash":
            merged = {k: v for k, v in merged.items()
                      if not k.startswith("esp32") or k in known}
        merged.update(new.get(key, {}))
        new[key] = merged
    return new


def _flatten(d, prefix=""):
    """Nested dict → {dotted.key: number}, so the delta is one flat comparison."""
    flat = {}
    for k, v in d.items():
        key = f"{prefix}{k}"
        if isinstance(v, dict):
            flat.update(_flatten(v, f"{key}."))
        elif isinstance(v, (int, float)):
            flat[key] = v
    return flat


def format_delta(new, old):
    """The lines that make growth visible at commit time. Only what moved is printed."""
    if not old:
        return ["repo-health: first snapshot, no previous numbers to compare"]
    new_flat, old_flat = _flatten(new), _flatten(old)
    changes = []
    for key, value in sorted(new_flat.items()):
        before = old_flat.get(key)
        if before is None or before == value:
            continue
        diff = value - before
        sign = "+" if diff > 0 else ""
        if isinstance(value, float):
            changes.append(f"  {key}: {before} → {value} ({sign}{round(diff, 3)})")
        else:
            changes.append(f"  {key}: {before} → {value} ({sign}{diff})")
    if not changes:
        return ["repo-health: unchanged"]
    return [f"repo-health: {len(changes)} metric(s) moved"] + changes


def _kb(n):
    return f"{round(n / 1024):,} KB" if n else "-"


def _pct(r):
    return f"{round(r * 100, 1)} %"


def _arrow(new, old, key, fmt=str, lower_is_better=True):
    """`value (±delta)` when the number moved, plain value when it didn't.

    The delta is the point of the table: an absolute number answers "how big", but only
    the change answers "which way is this going", which is the question the ratchet asks.
    """
    if old is None or key not in old or old[key] == new:
        return fmt(new)
    diff = new - old[key]
    sign = "+" if diff > 0 else "−"
    mark = "" if lower_is_better is None else (" ⚠" if (diff > 0) == lower_is_better else " ✓")
    # The VALUE's unit is not always the DELTA's: a 224-byte move formatted in KB reads "+0 KB",
    # a change the mark flags and the number then denies. So a delta too small for the value's
    # unit falls back to the raw one, and the reader sees what actually moved.
    shown = fmt(abs(diff))
    if fmt is _kb and abs(diff) < 1024:
        shown = f"{abs(diff):,} B"
    return f"{fmt(new)} ({sign}{shown}){mark}"


# Columns of the scenario matrix, in fleet order. A fixed list rather than whatever the data
# happens to carry: a new target should be a deliberate addition, and "unknown" (a scenario run
# before targets were named) is a data defect, not a device.
MATRIX_TARGETS = ("host-macos", "host-windows", "esp32-lite", "esp32s3-opi",
                  "esp32p4rev1", "esp32s31", "esp32-ethonly", *TEENSY_FIRMWARES)


def reference_tag():
    """The last release tag, the fixed point the gains compare against, so the table says what the next release gives over it."""
    try:
        out = subprocess.run(["git", "describe", "--tags", "--abbrev=0", "--match", "v[0-9]*"],
                             cwd=ROOT, capture_output=True, text=True, timeout=10)
    except (subprocess.SubprocessError, OSError):
        return None
    return out.stdout.strip() or None


def shipped_flash(tag, assets=None):
    """The ESP32 app images `tag` shipped, {firmware: bytes}, from the release's `moonlight-<firmware>-<tag>.bin`; {} offline.

    The snapshot at the tag is written before CI builds the release, so it holds the last local build; the shipped image is what a user runs.
    """
    if assets is None:
        try:
            out = subprocess.run(["gh", "release", "view", tag, "--json", "assets", "--jq", ".assets[] | \"\\(.name) \\(.size)\""],
                                 cwd=ROOT, capture_output=True, text=True, timeout=20)
        except (subprocess.SubprocessError, OSError):
            return {}
        assets = dict(line.rsplit(" ", 1) for line in out.stdout.splitlines() if " " in line) if out.returncode == 0 else {}
    return {fw: int(assets[f"moonlight-{fw}-{tag}.bin"]) for fw in FIRMWARES if f"moonlight-{fw}-{tag}.bin" in assets}


def load_reference(tag):
    """The snapshot committed at `tag` with the flash `tag` shipped over it, or {} when that release predates repo health."""
    if not tag:
        return {}
    try:
        out = subprocess.run(["git", "show", f"{tag}:{HEALTH_FILE.relative_to(ROOT).as_posix()}"],
                             cwd=ROOT, capture_output=True, text=True, timeout=10)
        ref = _valid_snapshot(json.loads(out.stdout), f"the {tag} snapshot") if out.returncode == 0 else {}
    except (subprocess.SubprocessError, OSError, json.JSONDecodeError):
        return {}
    if ref:
        ref["flash"] = {**ref.get("flash", {}), **shipped_flash(tag)}
    return ref


def gains(new, ref, since="", code=(None, None)):
    """The numbers a user feels, as (metric, unit, reference, now), for each one both snapshots hold; a firmware the release lacks comes with reference None.

    A target's flash counts only when it was rebuilt after `since`, the release date: a number carried forward unchanged would read as no growth. `code` is the code check's total at the release and now.
    """
    rows = []
    measured = new.get("measured", {})
    # Without a release flash table every target would read as new, so then only the shared ones count.
    released = ref.get("flash", {})
    for k in sorted(new.get("flash", {})):
        if (since and str(measured.get(k, "")) <= since) or (not released and k not in released):
            continue
        rows.append((f"flash {k}", "KB", released.get(k), new["flash"][k]))
    heap_ref = (ref.get("perf", {}).get("esp32") or {}).get("heap_free")
    heap_now = (new.get("perf", {}).get("esp32") or {}).get("heap_free")
    if heap_ref and heap_now:
        rows.append(("free heap esp32", "KB", heap_ref, heap_now))
    host = host_target()
    p_ref = (ref.get("perf", {}).get(host) or {}).get("scenario_p50") or {}
    p_now = (new.get("perf", {}).get(host) or {}).get("scenario_p50") or {}
    for name in sorted(set(p_ref) & set(p_now)):
        rows.append((f"tick {name} ({host})", "µs", p_ref[name].get("p50", 0), p_now[name].get("p50", 0)))
    for area in new.get("loc", {}):
        if area in ref.get("loc", {}):
            rows.append((f"lines {area}", "", ref["loc"][area], new["loc"][area]))
    if code[0] is not None and code[1] is not None:
        rows.append(("code findings", "", code[0], code[1]))
    for key, label in (("cases", "unit tests"), ("scenarios", "scenarios")):
        if key in ref.get("tests", {}) and key in new.get("tests", {}):
            rows.append((label, "", ref["tests"][key], new["tests"][key]))
    return rows


def _gain_cell(unit, v):
    return _kb(v) if unit == "KB" else f"{v:,} {unit}".strip()


def _tag_date(tag):
    out = subprocess.run(["git", "log", "-1", "--format=%cs", tag], cwd=ROOT, capture_output=True, text=True, timeout=10)
    return out.stdout.strip() if out.returncode == 0 else ""


def _code_findings(tag):
    """The code findings' total at `tag` and in the working tree, from the counts beside the report, None where there are none."""
    import _ratchet
    import check_code
    rel = check_code.COUNTS.relative_to(ROOT).as_posix()
    out = subprocess.run(["git", "show", f"{tag}:{rel}"], cwd=ROOT, capture_output=True, text=True, timeout=10)
    was = json.loads(out.stdout).get("(total)") if out.returncode == 0 else None
    now = (_ratchet.current_counts(check_code.COUNTS) or {}).get("(total)")
    return was, now


def render_gains(new, ref, tag):
    """The gains section: each number at the last release beside now, so a saving shows as a gain over weeks rather than per-commit noise."""
    rows = gains(new, ref, _tag_date(tag), _code_findings(tag)) if tag else []
    if not rows:
        return []
    L = [f"## Since {tag}", "", f"| Metric | {tag} | Now | Change |", "|---|---:|---:|---:|"]
    for metric, unit, was, now in rows:
        if was is None:   # a target the release did not ship
            L.append(f"| {metric} | - | {_gain_cell(unit, now)} | new |")
            continue
        diff = now - was
        pct = f" ({100.0 * diff / was:+.1f}%)" if was else ""
        change = (f"{diff / 1024:+.1f} KB" if unit == "KB" else f"{diff:+,}") + pct
        L.append(f"| {metric} | {_gain_cell(unit, was)} | {_gain_cell(unit, now)} | {change} |")
    L += ["", (f"Against the release `{tag}`, the fixed point a user compares with, its ESP32 flash the image it shipped where the release can be read and the snapshot's otherwise; the tables below compare against the last commit. "
               f"A firmware not rebuilt since `{tag}` is left out, and a measure the release did not record yet, such as the code check, joins from the next one."), ""]
    return L


def render_markdown(new, old):
    """The snapshot as a table, with units and per-metric deltas against the last commit."""
    o = old or {}
    # The page lives in docs/, so the link to its generator climbs one level. Same `../`
    # count GitHub's raw view uses, so the link resolves in both places.
    L = ["# Repo health", "",
         f"Measured at `{new.get('commit', '?')}`. Generated by "
         f"[`moondeck/check/repo_health.py`](../../../moondeck/check/repo_health.py) on every "
         f"KPI-gate run. **Do not edit by hand.**", "",
         "Current state only; the trend is this file's git history "
         "(`git log -p docs/reference/metrics/repo-health.md`). Nothing here fails a build: the numbers make "
         "growth visible, the judgment stays human.", ""]
    tag = reference_tag()
    L += render_gains(new, load_reference(tag), tag)

    if new.get("flash"):
        # "Built" is its own column because a carried-forward number is indistinguishable from a
        # genuinely unchanged one, and reads as "no growth" when it may mean "not measured".
        # "Capacity" is the app slot from that firmware's partition table: KB alone does not say
        # whether a target is comfortable or nearly full, and the variants differ (4/8/16 MB).
        L += ["## Firmware size", "",
              "| Target | Flash | Capacity | Used | Built |", "|---|---:|---:|---:|:--:|"]
        for k, v in sorted(new["flash"].items()):
            cap = app_partition_bytes(k) if k.startswith("esp32") else TEENSY_UPDATE_BYTES if k in TEENSY_FIRMWARES else 0
            cap_s = _kb(cap) if cap else "-"
            used = f"{(100.0 * v / cap):.0f}%" if cap else "-"
            built = _built_label(k, new.get("measured", {}).get(k))
            L.append(f"| {k} | {_arrow(v, o.get('flash'), k, _kb)} | {cap_s} | {used} | {built} |")
        L += ["",
              ("`Built: yes` was measured this run. `carried (age?)` was not rebuilt either and "
               "predates this record, so its age is unknown: it dates itself on the next build. "
               "`carried Nd` was NOT rebuilt and its number is "
               f"N days old, so an absent delta says nothing about the change. **STALE** marks a "
               f"carry older than {STALE_AFTER_DAYS} days: the number has gone unchecked long "
               "enough that growth will surface later as one jump, blamed on whichever commit "
               "happens to rebuild that target. `Used` is against the app slot in the firmware's "
               "own partition table."), ""]

    if FLASH_SPLIT:
        kb = lambda n: f"{n / 1024:+.1f} KB"
        L += ["## Flash change by kind", "",
              "| Target | Net | New | Removed | Grown | Shrunk | Other | Since |", "|---|---:|---:|---:|---:|---:|---:|---|"]
        for k, s in sorted(FLASH_SPLIT.items()):
            L.append(f"| {k} | {kb(s['net'])} | {kb(s['new'])} | {kb(s['removed'])} | {kb(s['grown'])} | "
                     f"{kb(s['shrunk'])} | {kb(s['other'])} | `{s['since']}` |")
        L += ["", "Largest moves:", ""]
        for k, s in sorted(FLASH_SPLIT.items()):
            moves = ", ".join(f"`{name[:60]}` {d:+,} B" for name, d in s["top"]) or "none"
            L.append(f"- **{k}**: {moves}")
        L += ["", ("What this commit's flash went to, symbol by symbol against the measurement at `Since`. "
                   "New is new functionality, removed and shrunk are what a cleanup saved, and other is what no symbol owns, "
                   "such as merged strings and alignment. A rename reads as removed plus new, which the largest moves expose."), ""]

    if new.get("perf"):
        L += ["## Render performance", "", "| Target | Tick | FPS |", "|---|---:|---:|"]
        for k, v in sorted(new["perf"].items()):
            # `scenario_matrix` rides in the perf block but is the matrix's own data, not a target:
            # rendering it as a row printed a "0 µs" device that does not exist.
            if k == "scenario_matrix" or not isinstance(v, dict) or "tick_us" not in v:
                continue
            prev = (o.get("perf") or {}).get(k, {})
            tick = _arrow(v.get("tick_us", 0), prev, "tick_us", lambda n: f"{n:,} µs")
            fps = _arrow(v.get("fps") or 0, prev, "fps", lambda n: f"{n:,}", lower_is_better=False)
            L.append(f"| {k} | {tick} | {fps} |")
        L.append("")

        # The full matrix: every scenario's worst step, per target, as p50. One row per scenario,
        # one column per device, so a board's cost for a given pipeline is readable across the
        # fleet and a regression on one target stands out from a change that moved all of them.
        matrix = (new.get("perf") or {}).get("scenario_matrix") or {}
        if matrix and any(matrix.values()):
            # MATRIX_TARGETS fixes the column ORDER (host first, then the boards); a target it
            # does not name still gets a column, appended, rather than being dropped without a
            # word -- a new board on the bench must show up here the day it first reports.
            seen = {c for per in matrix.values() for c in per}
            cols = ([c for c in MATRIX_TARGETS if c in seen]
                    + sorted(c for c in seen if c not in MATRIX_TARGETS))
            prevm = ((o.get("perf") or {}).get("scenario_matrix") or {})
            L += ["### Scenario tick by target (p50 of each sample window)", "",
                  "| Scenario | " + " | ".join(cols) + " |",
                  "|---" * (len(cols) + 1) + "|"]
            for name in sorted(matrix):
                cells = []
                for c in cols:
                    st = matrix[name].get(c)
                    if not st:
                        cells.append("-")
                        continue
                    # A single sample is not a percentile ("n=1 is a first impression, not a
                    # baseline" -- _observed.py), so mark it rather than print it as measured.
                    mark = "" if st.get("n", 0) >= 4 else " ?"
                    prev = (prevm.get(name) or {}).get(c) or {}
                    cells.append(_arrow(st.get("p50", 0), prev, "p50",
                                        lambda n: f"{n:,}") + mark)
                L.append(f"| {name} | " + " | ".join(cells) + " |")
            cells = max(1, len(matrix) * len(cols))  # max(): the percentages below divide by it
            have = sum(1 for per in matrix.values() for c in cols if c in per)
            solid = sum(1 for per in matrix.values() for c in cols
                        if (per.get(c) or {}).get("n", 0) >= 4)
            L += ["", ("Microseconds. `?` marks a cell backed by fewer than 4 samples, which is a "
                       "first impression rather than a percentile; several are months old and "
                       "were captured during a network reconfigure, so they read as whole "
                       "milliseconds. `-` means that target has never run that scenario."), "",
                  (f"**Coverage: {have}/{cells} cells measured ({100 * have // cells}%), "
                   f"{solid} of them with 4+ samples ({100 * solid // cells}%).** The blanks are "
                   "the point: a regression on a target that has never run a scenario cannot be "
                   "DETECTED in it, and the target cannot be compared against the others. "
                   "Filling the matrix means running the "
                   "scenario suite on each bench board, which is a standing task rather than a "
                   "one-off."), ""]

        # Named scenarios beside the summary figure. The Tick column above is the max over every
        # measure step of every scenario, so it moves when a scenario is added or a heavier one
        # joins the set: useful as a ceiling, useless for comparing one commit to the next. These
        # are a fixed pair that instantiate none of the optional modules, reported as the p50 of
        # each one's own 32-sample window, so the same pipeline is compared each time.
        for k, v in sorted(new["perf"].items()):
            if not isinstance(v, dict):
                continue
            per = v.get("scenario_p50") or {}
            if not per:
                continue
            prevper = ((o.get("perf") or {}).get(k, {}) or {}).get("scenario_p50") or {}
            L += [f"### {k}: isolated scenarios (p50 of the sample window)", "",
                  "| Scenario | p50 | p95 | n |", "|---|---:|---:|---:|"]
            for name, st in sorted(per.items()):
                p50 = _arrow(st.get("p50", 0), prevper.get(name, {}), "p50", lambda n: f"{n:,} µs")
                L.append(f"| {name} | {p50} | {st.get('p95', 0):,} µs | {st.get('n', 0)} |")
            L += ["", ("These build a bare pipeline with no optional modules, so a change here is "
                       "a change in the pipeline itself rather than in what was measured. A new "
                       "module belongs in an advanced scenario, which keeps its own numbers."), ""]

    L += ["## Code", "", "| Area | Lines | Comments | Comment share |", "|---|---:|---:|---:|"]
    for area in new.get("loc", {}):
        c = new.get("comments", {}).get(area, {})
        oc = (o.get("comments") or {}).get(area)
        L.append(
            f"| {area} "
            f"| {_arrow(new['loc'][area], o.get('loc'), area, lambda n: f'{n:,}')} "
            f"| {c.get('lines', 0):,} "
            f"| {_arrow(c.get('ratio', 0), oc, 'ratio', _pct)} |")
    L.append("")

    t, ot = new.get("tests", {}), o.get("tests")
    L += ["## Tests", "", "| Kind | Count |", "|---|---:|",
          f"| unit cases | {_arrow(t.get('cases', 0), ot, 'cases', lambda n: f'{n:,}', lower_is_better=False)} |",
          f"| scenarios | {_arrow(t.get('scenarios', 0), ot, 'scenarios', str, lower_is_better=False)} |",
          ""]

    cx, ocx = new.get("complexity", {}), o.get("complexity")
    if cx:
        # `functions` rising is neutral-to-good (the codebase grows); the two that matter are
        # how many are over threshold and how bad the worst one is.
        L += ["## Complexity", "", "| Metric | Value |", "|---|---:|",
              f"| functions | {_arrow(cx.get('functions', 0), ocx, 'functions', lambda n: f'{n:,}', lower_is_better=False)} |",
              f"| over threshold | {_arrow(cx.get('over_threshold', 0), ocx, 'over_threshold', str)} |",
              f"| worst CCN | {_arrow(cx.get('worst_ccn', 0), ocx, 'worst_ccn', str)} |",
              ""]

    d, od = new.get("docs", {}), o.get("docs")
    L += ["## Documentation", "", "| Metric | Value |", "|---|---:|",
          f"| markdown files | {_arrow(d.get('md_files', 0), od, 'md_files', str)} |",
          f"| markdown lines | {_arrow(d.get('md_lines', 0), od, 'md_lines', lambda n: f'{n:,}')} |",
          f"| plan files | {_arrow(d.get('plans_files', 0), od, 'plans_files', str)} |",
          f"| backlog lines | {_arrow(d.get('backlog_lines', 0), od, 'backlog_lines', lambda n: f'{n:,}')} |",
          f"| lessons lines | {_arrow(d.get('lessons_lines', 0), od, 'lessons_lines', str)} |",
          f"| CLAUDE.md lines | {_arrow(d.get('claude_md_lines', 0), od, 'claude_md_lines', str)} |",
          f"| MoonWalk download, KB gzipped | {_arrow(d.get('moonwalk_kb', 0), od, 'moonwalk_kb', str)} |",
          ""]
    return "\n".join(L)


def write(perf=None, quiet=False):
    """Measure, print the delta, and rewrite both views. Called by the KPI gate."""
    old = load_previous()                                  # committed → what the delta compares against
    new = merge_carry_forward(snapshot(perf), load_working_tree())   # newest → what unmeasured metrics keep
    if not quiet:
        for line in format_delta(new, old):
            print(line)
    HEALTH_FILE.write_text(json.dumps(new, indent=2) + "\n", encoding="utf-8")
    HEALTH_MD.write_text(render_markdown(new, old) + "\n", encoding="utf-8")
    return new


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--write", action="store_true",
                        help="Rewrite repo-health.json. Without it, measure and print only.")
    args = parser.parse_args()

    old = load_previous()
    new = merge_carry_forward(snapshot(), load_working_tree())
    for line in format_delta(new, old):
        print(line)
    if args.write:
        HEALTH_FILE.write_text(json.dumps(new, indent=2) + "\n", encoding="utf-8")
        HEALTH_MD.write_text(render_markdown(new, old) + "\n", encoding="utf-8")
        print(f"\nwrote {HEALTH_FILE.name} + {HEALTH_MD.name}")
    else:
        print("\n" + render_markdown(new, old))
    return 0


if __name__ == "__main__":
    sys.exit(main())
