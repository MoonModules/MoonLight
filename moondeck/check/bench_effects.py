#!/usr/bin/env python3
"""Effect sweep: every effect and every shipped script through six sizes, against the hard checks of a reference effect.

Builds and runs the ``mm_effects`` target (``test/bench/bench_effects.cpp``), one process per effect, several at once, and writes the
measurements to ``build/effects/run.tsv`` and the table to ``build/effects/view.md``; a run of a few with ``--only`` prints its table
and leaves the files of the last full run. A report, read per effect:
a flag is a look to judge, since a still Solid and a Twinkle whose lights are unrelated to their neighbors are both as designed.

The sizes are a strip along each axis, a 16 x 16 and a 64 x 64 panel, a 7 x 7 x 7 cube and a 128 x 128 wall. What is measured, and how,
is in the binary's header.

Usage:
    uv run moondeck/check/bench_effects.py                   # build (Release) and sweep everything
    uv run moondeck/check/bench_effects.py --no-build        # sweep with the binary already built
    uv run moondeck/check/bench_effects.py --only Twinkle    # the effects and scripts whose name holds the text
    uv run moondeck/check/bench_effects.py --host 192.168.1.156   # the cost per light of each effect and script, on a board

With ``--host`` it measures on a device what the host cannot: each compiled effect the device has, and each shipped script, runs alone
on its lights for a few seconds, its tick time read from ``/api/system``, and the table of µs per 1,000 lights goes to
``build/effects/cost-<device>.md``. A script the device holds no copy of is lent to it and removed at the end. The device shows each effect
in turn meanwhile and gets its own effects back at the end, also when the run is interrupted.
"""

import argparse
import json
import os
import shutil
import subprocess
import sys
import time
import urllib.error
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "moondeck" / "build"))
from build_host import build_jobs, build_target, test_binary  # noqa: E402  the one home of the build tree and its binaries

sys.path.insert(0, str(ROOT / "moondeck" / "scenario"))
from run_live_scenario import Client  # noqa: E402  the one client a script drives a device with

OUT_DIR = ROOT / "build" / "effects"
SETTLE_S = 2.5           # an effect's start and the first whole second of its timing
READS = 3                # tick times read a second apart, the median kept
RETURN_S = 60            # how long a device that stopped answering gets to come back
SCRIPTS = ROOT / "moonlive" / "effects"
SCRIPT_DIR = "/.moonlive"   # where a device keeps the shipped scripts (kFactoryScriptDir)
SIZES = ["1x60x1", "60x1x1", "16x16x1", "64x64x1", "7x7x7", "128x128x1"]
CUBE = "7x7x7"
TIMEOUT_S = 300          # one effect through every size; the slowest, Raymarch, takes about 10 s alone
JUMP_FROM = 0.10         # the share of light appearing beyond a light's reach that reads as a jump
FINE_FROM = 0.30         # the second difference's share of the energy that reads as detail under 2 lights
CUBE_BAND = (0.05, 0.20)  # the share of a cube's lights a see-through look lights
LEGEND = """Each size shows the share of lights lit, then its flags:

- **D** dark: no light lit, the alive check; an effect waiting for a file, a stream or a fixture reads dark here.
- **S** still: no frame differs from the one before, the alive check.
- **1** one color in every frame, the alive check.
- **J** jumps: over a tenth of the light appears more than one light from where light was, the smooth check.
- **F** fine: detail under 2 lights, the aliasing check; a look that belongs to each light, as a twinkle, reads fine by design.
- **B** out of band, on the cube: under 5% or over 20% of its lights lit.

**Split** and **hollow** give the sizes where two halves placed as a wall, or the same box with only its outer lights, differ from the
whole picture. The readable check, glyphs at least 5 lights tall, is read from the effect's code.
"""


def sweep_one(exe: Path, name: str, env: dict) -> tuple[str, list[dict], str]:
    """One effect through every size: its rows, and what went wrong, if anything."""
    try:
        done = subprocess.run([str(exe), name], capture_output=True, text=True, timeout=TIMEOUT_S, env=env, cwd=ROOT)
    except subprocess.TimeoutExpired:
        return name, [], f"no answer within {TIMEOUT_S} s"
    head, *lines = done.stdout.splitlines() or [""]   # the program names its columns in its first line
    columns = head.split("\t")
    rows = [dict(zip(columns, line.split("\t"))) for line in lines if line.count("\t") == len(columns) - 1]
    if done.returncode != 0:
        return name, rows, f"stopped with code {done.returncode}: {done.stderr.strip()[-200:]}"
    return name, rows, ""


def flags(row: dict) -> str:
    """The flags of one size's row."""
    lit, out = float(row["lit"]), ""
    if lit == 0:
        return "D"
    if float(row["moves"]) == 0:
        out += "S"
    if row["colors"] == "1":
        out += "1"
    if float(row["jump"]) > JUMP_FROM:
        out += "J"
    if float(row["fine"]) > FINE_FROM:
        out += "F"
    if row["size"] == CUBE and not CUBE_BAND[0] <= lit <= CUBE_BAND[1]:
        out += "B"
    return out


def differing(rows: dict, key: str) -> str:
    """The sizes whose `key` share is above zero, or 'equal'."""
    sizes = [s.removesuffix("x1") for s in SIZES if s in rows and float(rows[s][key]) > 0]
    return ", ".join(sizes) if sizes else "equal"


def report(results: list) -> str:
    """The table, a row per effect."""
    lines = ["# Effect sweep", "", LEGEND, "| Effect | " + " | ".join(s.removesuffix("x1") for s in SIZES) + " | Split | Hollow |",
             "|---|" + "---:|" * len(SIZES) + "---|---|"]
    clean = 0
    for name, rows, error in sorted(results, key=lambda r: r[0].lower()):
        by_size = {r["size"]: r for r in rows}
        cells = []
        for size in SIZES:
            row = by_size.get(size)
            cells.append("" if row is None else f"{float(row['lit']) * 100:.0f}% {flags(row)}".strip())
        clean += not error and len(rows) == len(SIZES) and not any(flags(r) for r in rows) and all(
            differing(by_size, key) == "equal" for key in ("split", "hollow"))
        tail = f"**{error}**" if error else differing(by_size, "split") + " | " + differing(by_size, "hollow")
        lines.append(f"| {name.removesuffix('Effect')} | " + " | ".join(cells) + f" | {tail} |")
    lines += ["", f"{len(results)} swept, {clean} with no flag on any size."]
    return "\n".join(lines) + "\n"


def effect_tick(client: Client, module: dict) -> tuple[int, int, int, str]:
    """Run `module` alone on the device's lights: its median tick in µs, the lights it drew, the device's uptime in seconds and its error."""
    name = "Swept"   # a name of its own, since a type's display name can be a service's too, as Picture's is
    client.patch("/api/state", {"Effects": {"$patch": "replace", "enabled": True, "Layer": {
        "type": "Layer", "$patch": "replace", name: module}}})
    time.sleep(SETTLE_S)
    ticks, lights, uptime, error = [], 0, 0, ""
    for _ in range(READS):
        system = client.get("/api/system")
        for m in system["modules"]:
            if m["name"] == name:
                ticks.append(m["us"])
                error = m.get("status", "") if m.get("severity") == "error" else ""   # a script this firmware does not compile
        lights = sum(o["lights"] for o in system.get("outputs", []))
        uptime = system["uptime"]
        time.sleep(1.0)
    return (sorted(ticks)[len(ticks) // 2] if ticks else -1), lights, uptime, error


def script_tick(client: Client, script: Path, lent: list[str]) -> tuple[int, int, int, str]:
    """`effect_tick` for a shipped script, which the device is lent where it holds no copy of its own; `lent` gains its path."""
    path = f"{SCRIPT_DIR}/{script.name}"
    try:
        client.get_text(f"/api/file?path={path}")
    except urllib.error.HTTPError as e:
        if e.code != 404:   # any other answer leaves open whether the device holds its own copy, which stays as it is
            raise
        lent.append(path)   # before the upload, which the device can finish while its answer is lost
        client.post_text(f"/api/file?path={path}", script.read_text(encoding="utf-8"))
    return effect_tick(client, {"type": "MoonLiveEffect", "script": script.name})


def await_device(client: Client) -> bool:
    """Whether the device answers again within RETURN_S."""
    until = time.monotonic() + RETURN_S
    while time.monotonic() < until:
        try:
            client.get("/api/system")
            return True
        except Exception:
            time.sleep(2.0)
    return False


def cost_on_device(host: str, only: str) -> None:
    """Each compiled effect and each shipped script alone on the device, its cost per 1,000 lights written as a table."""
    client = Client(host)
    system = client.get("/api/system")
    types = [t for t in client.get("/api/types")["types"] if t["role"] == "effect"]
    lent: list[str] = []
    # A measurement per row: the name it reports under, and the call that runs it.
    effects = [(t["displayName"], lambda t=t: effect_tick(client, {"type": t["name"]})) for t in types if t["name"] != "MoonLiveEffect"]
    if any(t["name"] == "MoonLiveEffect" for t in types):
        effects += [(f.name, lambda f=f: script_tick(client, f, lent)) for f in sorted(SCRIPTS.rglob("*.mle"), key=lambda f: f.name)]
    effects = [e for e in effects if only.lower() in e[0].lower()]
    own = client.get("/api/modules/Effects/document")
    print(f"{system['name']} ({system['firmware']}, {system['version']}): {len(effects)} effects, about {len(effects) * 6 // 60 + 1} minutes", flush=True)
    rows, up = [], system["uptime"]
    try:
        for label, tick in effects:
            try:
                us, lights, uptime, error = tick()
                # A fallen uptime is a restart the retries bridged, so the row says which effect the device restarted under.
                rows.append((label, -1 if error else us, lights, error or ("the device restarted" if uptime < up else "")))
                up = uptime
            except urllib.error.HTTPError as e:   # the device's own refusal, such as an effect this board has no memory for
                rows.append((label, -1, 0, f"refused: {e.read().decode('utf-8', 'replace')[:120]}"))
            except Exception as e:   # the device stopped answering: say so and go on once it is back
                rows.append((label, -1, 0, f"no answer: {e}"))
                if not await_device(client):
                    print("the device did not come back; its effects are as the last step left them")
                    break
            print(f"  {rows[-1][0]}: {rows[-1][1]} µs {rows[-1][3]}", flush=True)
    finally:
        try:
            client.patch("/api/state", own)
            print("the device has its own effects back")
        except Exception as e:
            print(f"the device's own effects are not back: {e}\n  its document: {json.dumps(own)}")
            if lent:
                print(f"  the scripts it was lent stay, since an effect may still run one: {', '.join(lent)}")
            lent = []
        # After the effects are back: a script removed under an effect that runs it is one the device reports missing,
        # and an open page of the device downloads what it reports.
        for path in lent:
            try:
                client.delete(f"/api/dir?path={path}")
            except Exception as e:
                print(f"{path} is still on the device: {e}")
    lines = [f"# Effect cost on {system['name']}", "", f"{system['firmware']}, {system['version']}, each effect alone on the device's lights.",
             "", "| Effect | µs a frame | Lights | µs per 1,000 lights |", "|---|---:|---:|---:|"]
    for name, us, lights, note in sorted(rows, key=lambda r: -r[1]):
        cost = f"{us * 1000 // lights:,}" if us >= 0 and lights else ""
        lines.append(f"| {name} | {note if us < 0 or note else us} | {lights or ''} | {cost} |")
    page = "\n".join(lines) + "\n"
    if not only:   # a run of a few prints, so the table of all of them stays
        OUT_DIR.mkdir(parents=True, exist_ok=True)
        (OUT_DIR / f"cost-{system['name']}.md").write_text(page, encoding="utf-8")
    print(page)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--no-build", action="store_true", help="run the already-built binary")
    ap.add_argument("--only", default="", help="sweep the effects and scripts whose name holds this text")
    ap.add_argument("--jobs", type=int, default=build_jobs(), help="effects swept at once")
    ap.add_argument("--host", default="", help="measure each effect's and script's cost per light on this device instead")
    args = ap.parse_args()

    if args.host:
        cost_on_device(args.host, args.only)
        return

    if not args.no_build and build_target("mm_effects") != 0:
        sys.exit(1)
    exe = test_binary("mm_effects")
    if not exe.exists():
        print(f"mm_effects not built: {exe}\n  build: uv run moondeck/check/bench_effects.py")
        sys.exit(1)

    # The shipped scripts in a data folder of their own, where a scripted effect finds them by name.
    data = OUT_DIR / "fs"
    shutil.rmtree(data, ignore_errors=True)
    (data / "moonlive").mkdir(parents=True)
    scripts = sorted(SCRIPTS.rglob("*.mle"))
    for script in scripts:
        shutil.copy(script, data / "moonlive" / script.name)
    env = {**os.environ, "MM_DATA_DIR": str(data)}

    compiled = subprocess.run([str(exe)], capture_output=True, text=True, env=env, cwd=ROOT).stdout.split()
    names = [n for n in compiled if n != "MoonLiveEffect"] + [s.name for s in scripts]   # a scripted effect is swept per script
    names = [n for n in names if args.only.lower() in n.lower()]
    print(f"Sweeping {len(names)} effects through {len(SIZES)} sizes, {args.jobs} at once", flush=True)
    with ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        results = list(pool.map(lambda n: sweep_one(exe, n, env), names))

    page = report(results)
    if not args.only:   # a run of a few prints, so the table of all of them stays
        rows = [r for _, effect_rows, _ in results for r in effect_rows]
        table = [list(rows[0])] + [list(r.values()) for r in rows] if rows else []
        (OUT_DIR / "run.tsv").write_text("".join("\t".join(line) + "\n" for line in table), encoding="utf-8")
        (OUT_DIR / "view.md").write_text(page, encoding="utf-8")
    print(page)
    for name, _, error in results:
        if error:
            print(f"{name}: {error}")


if __name__ == "__main__":
    main()
