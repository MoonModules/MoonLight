# Plan: faster commit and merge gates

Plan of 2026-11-17, a Refactor, for the product owner's pick. **Goal: the fastest development cycle possible**, at every stage MoonWalk names: setting up a topic, developing on the host, on hardware (build, flash, verify), testing, committing, merging and releasing, and the CI feedback between a push and its result. The commit and merge gates cost more time than the change they guard: a round on 2026-11-17 ran the desktop build three times, the suite three times and the docs checks four times, each rerun after a one-line fix the agent could have avoided by writing the rule right the first time. The gates stay as strict as they are; what changes is when a rule is applied and how much a check reads.

## What exists

- **The trigger table** is machine-readable already: each gate in `moonwalk/13-document-commit.yaml` and `14-merge.yaml` carries its `given: changed:` globs and the script it runs. An agent reads it and types the gate chain by hand each round.
- **The checks read the whole tree**: `check_docgen`, `check_prose` (Vale) and `check_code` (lizard, jscpd) measure every file and compare totals with the committed counts, though a finding is listed per file already. `test_host.py` runs all 3,394 cases, `test_tooling.py --python` all 770.
- **Rough costs, measured on this laptop on 2026-11-17**: a desktop build after a widely included header changes, 5 to 8 minutes; the desktop suite, about 3 minutes; the Python tests, 1.5 to 2.5 minutes; `collect_kpi`, 1 to 2 minutes; an ESP32 build, several minutes; docgen, prose and check_code, under a minute each; the JS tests, 5 seconds.
- **Rules are applied after the fact**: an agent writes, the checks find a help line over its cap, a hard wrap, a negation or a function over the complexity limit, and the agent fixes and reruns. On 2026-11-17 that loop alone cost four docgen runs on one file.
- **Step 1 of the host plan, the same day, showed where a round's time goes**: a rename's two compile errors (a header declaration and a test helper) surfaced one full rebuild each, 5 to 8 minutes apiece, since the renamed headers are widely included; a BSD `sed -i -E` backup file (`ReceiverList.h-E`) was staged as the rename target and only the Reviewer found it; Network Send's help passed its 250-word cap after one added sentence, found by docgen four runs later; and the ESP32 build and the Python tests run side by side slowed each other on the laptop's cores.
- **Lessons of the host rename's rounds, the same day**:
  - **A check reads only tracked files**: files moved with `mv` are invisible to docgen, prose and check_code until staged, so their counts read low before staging and jump after; the runner reports untracked files under its globs rather than measuring without them.
  - **A rename carries its lines' old findings**: a line changed only by a substitution counts as added, so an old `today` or negation on it fails the gate; the hook (step 3) rewords such a line as the rename touches it.
  - **A gate builds what it measures**: `build_desktop.py --tests` links only the test binaries, so the app binary looked stale after it; the runner builds the targets each gate reads.
  - **The agent edits nothing in a change the product owner is staging**: a measurement that trimmed a test file in place was staged trimmed; a measurement works on a copy.
  - **A gate run starts once the change is complete**: every open decision (a list of identifiers for the product owner, a batch still reporting) is answered first, since a gate started while the change still moves runs again for the part that moved; step 6 of the host rename stopped one run midway for this. An agent's repo-wide command runs under `nice` too: three `git grep` runs with a heavy pattern took every core, raised the load to 77 and stalled the laptop's MoonLight encode worker.
  - **The Reviewer runs beside the first gate run**: it uses no local core, so the gates run while it reads; its fixes and the run's findings then go in one batch and one rerun, which the cache keeps to the gates whose inputs moved (the 2026-11-17 commit round, below). A batch touching every area reruns every gate once.
  - **A local gate compares with the base CI uses**: `check_prose` diffs against the local `main`, which lagged `origin/main`, so a dated word passed locally and failed in CI; the runner reads `origin/main` after a fetch.
  - **CodeRabbit reviews at most 100 files at once and a few pushes an hour**: a push of four commits went unreviewed on its rate limit, and the full review it was then asked for refused the branch's 371 files; each push stays under 100 files and spaced past the rate, or the outside review drops out without a failing check.
  - **A plan's verify step reads CI**: the Android, ESP32 and Teensy builds CI runs on every push are read from the pull request, not rebuilt locally, as step 6 does for the merge gate.
- **CI runs every build and test** on each push (macOS, Windows, Linux, Android, Teensy, the sanitizers, JS, Python, Vale), and the merge gate reruns much of it locally.
- **The gate runner** the Project's card "A gate runner that runs each commit check once, on its own inputs" described is this plan's step 2; the card is removed, so the topic has this one home.

## After-action review: the first commit round through the runner (2026-11-17)

**Intended**: one gate run beside the Reviewer, the Reviewer's and the run's findings fixed in one batch, one narrow rerun, commit. **Happened**: two full runs (418 s, 471 s) and a third needed, with the work around them done by hand as well. The records are `build/gates/run-20261117-225040.json` and `run-20261117-231838.json`.

**What ran twice, and why**

- **The whole gate set**: the rerun repeated all 16 gates, since the batch of fixes (twenty review findings and the first run's) touched C++, JavaScript, Python, the docs and the YAML, and the cache reruns a gate whose inputs moved. The cache pays off when fixes are narrow; a broad batch reruns everything once, which is still once rather than per fix.
- **The checks, by hand and in the runner**: before the first run the agent ran the full docgen, code and prose checks by hand to see where things stood (docgen three times, code three, prose six), each rewriting the committed counts, which the agent then restored. A look at the findings is `run_gates.py --only` or a check's `--files`, recorded and cached, not a full run.
- **A third run, for findings the write-time hook would have caught**: five docgen errors reached the rerun because the agent made those edits with shell scripts, and the hook fires on the Edit and Write tools only.
- **The S3 firmware**: rebuilt once mid-round and stale again by the rerun, since C++ fixes followed it; the commit process rebuilds a stale firmware without asking, so the runner does it once, after the last C++ change.
- **The KPI**, the slowest gate (168 s, 176 s), ran in full both times; the first run's tick (10 to 12 µs) was noise from gates beside it, the quiet rerun measured 7 µs.
- **The Reviewer** started twice, the first stopped by the Fable usage limit; the Opus fallback finished in 10 minutes.
- **help.json, by hand twice**: once after the second run found it stale, then again after the third run, since a guide shortened after the first regeneration left it stale once more. Docgen reads the committed help.json for the word caps, so one stale file failed it twice (stale, and a guide over 40 words that the source no longer had).
- **The host build, inside check_code**: the third run's code gate took 466 s, where the second run's took 63 s. Its incremental build (`cmake --build build/macos`, 4 jobs, for the compiler's hot-path warnings) recompiled 202 of 498 objects after one-line comment edits in widely included headers (Scheduler.h, Drivers.h, SystemModule.h); build-host then found the tree current (3.9 s). One build, then, but under a quick check's label, so the runner scheduled it as one, and the comment edits cost a third of the tree. ccache stood at its 5.0 GiB cap with 1,628 cleanups and a 40 % hit rate, the host, the tests and every ESP32 target sharing it; a comment-only change hits in its preprocessed mode only while the entry survives, so the cap evicting them is the hypothesis to measure.
- **The KPI on a comment edit**: its cache is keyed on the diff, so a guide shortened in a header reruns its 3 minutes, though the binaries it measures barely change.

**What took long, and how it gets quicker** (the rerun's gates; its 471 s is the sequential lane's sum, so that lane is the critical path)

| Gate | Time | Quicker |
|--|--|--|
| KPI | 176 s | Find what it spends: the tick matrix runs the app again after the scenarios already ran it; one run measured twice is the textbook move |
| Python suite | 95 s | Starts at once, beside the C++ lane, and shards with pytest-xdist: about 30 s off the critical path entirely |
| Scenarios | 72 s | Beside the host suite rather than after it; both read the same test build |
| check_code | 63 s | Its build and its whole-tree measure run only when a source changed since its pass (the cache), and step 4's per-file counts for a commit |
| Host suite | 49 s | Shards by test-case filter over the tokens |
| docgen | 39 s | Its help freshness parses every header with libclang; cached under the headers' hash, it reruns when a header changed |

With step 15's scheduling the critical path becomes the test build, then the longest of the suite, the scenarios and the Python shards, then the KPI alone: about 260 s for a tree like this one.

**Sustained**: the Reviewer found two real defects (a retry that re-initialized every driver, a hook that could unstage the product owner's files); a progress line per gate and per minute kept the product owner informed; the Reviewer beside the gates cost no local core.

**Actions**, each a step below: step 15 (scheduling by need); step 16 (the write-time hook on every file change); step 17 (the runner rebuilds a stale firmware, then checks it); step 18 (the KPI measures what the scenarios ran instead of running it again); step 19 (docgen's help freshness cached by its inputs); step 20 (a proposal that names a bypassed hook rather than asking for a check the hook already makes); step 21 (help.json generated once, just before the commit); step 22 (check_code reads build-host's build); step 23 (the KPI cached by the binaries it measures); step 24 (ccache sized for every target). Steps 21 to 24 are tuned before the next commit's gate run. The lesson on the Reviewer below changes with this round's evidence.

## After-action review: the second commit round (2026-11-18)

**Intended**: one run beside the Reviewer, one fix batch, one narrow rerun. **Happened**: 30 min 19 s from the product owner's go to a tree ready to commit, in three runs (495.7 s, 627.3 s, a narrow 71.3 s), the Reviewer reading 9.6 minutes beside the first. Every gate ran twice; docgen, prose and help.json three times. Records: `build/gates/run-20261118-083023.json`, `-084700.json`, `-085839.json`.

**What worked**: the KPI read the kept suite output and took 21.7 s, from 176 s the day before (step 18); help.json was generated once per run, first (step 21); the cache skipped the one gate whose inputs held; the Reviewer found six real defects, among them an out-of-bounds read in the OSC Reader and a deletion that could never win.

**What ran again, and why**

- **A card's image is a header line, not a file**: run 1's docgen error was "no image", and the agent took the screenshot without checking that a card names its image with `@card`; run 2 failed on the same error. A docgen error is read in the rule's code before it is fixed.
- **The hook by hand, 17 times**: every edit made by script bypassed the write-time hook, so the agent ran it per file to keep the rerun clean (step 16).
- **A test's notify counted as a blocking call**: the render-path rule counts test code too, and a fix to a test added a `notify_all` in a tick, found by check_code after the 81 s run rather than as it was written.
- **A broad fix batch reruns the whole C++ lane**: the Reviewer's findings touched seven source files, so run 2 rebuilt and retested everything once, as the 2026-11-17 review expected.

**Measures**: ccache since its statistics were zeroed, 82 hits of 2,151 (3.8 %), mostly first builds of each target after the cap was raised; the next rounds read the effect. The quick gates ran three to seven times slower in run 2 (prose 90 s, docs 92 s) beside the test build, which step 15's scheduling addresses.

## After-action review: the third commit round (2026-11-18 afternoon)

**Intended**: one run beside the Reviewer, one fix batch, one narrow rerun. **Happened**: 38 min 32 s from the product owner's go (15:10:58) to the last passing run (15:49:30), in five runs: a full one (463.7 s), a narrow one (119.7 s, docgen, build-host, code), a full one after the Reviewer's batch (388.2 s, all 17 passing), a `--only kpi` (29.5 s) and a cache-narrowed one (209.8 s, 9 run and 8 cached). The Reviewer read 17.1 minutes beside the first run and found 10 items, all fixed. Records: `build/gates/run-20261118-151123.json`, `-152441.json`, `-153702.json`, `-154344.json`, `-154600.json`; the round itself is still timed by hand (step 1).

**Every script, how long and how often** (in the runner unless marked)

| Script | Runs | Times |
|--|--|--|
| gen_help (help.json) | 4 | 30.8, 29.6, 29.3, 29.7 s |
| check_docgen | 4 | 39.2 (fail), 33.5 (fail), 61.3, 36.7 s |
| check_code | 3, then cached | 70.7 (fail), 61.6 (fail), 47.5 s |
| build_host | 3 | 4.2, 23.3, 5.5 s |
| build-tests, test_host, run_scenario | 2 each | 12.6 and 35.7 s; 34.7 and 32.3 s; 63.4 and 61.5 s, and once by hand alone (62 s) |
| check_esp32_built --build (S3) | 2 | 163.7, 63.7 s |
| collect_kpi | 3, and once cached | 23.7, 15.9, 111.6 s |
| Python suite | 3 | 52.7, 32.0, 30.2 s |
| docs, prose, specs, backlog; js | 3 each; 2 | 7 to 24 s, then 2 to 14 s |
| the clone comparison against a HEAD worktree, by hand | 3 | about 40 s each |
| pytest and node subsets, by hand | 12 | under 15 s each |

**What ran again, and why**

- **Every failure came from a quick check that ran last**: run 1's docgen and code started at 348 and 392 s, after the S3 build (all four tokens), the KPI and the Python suite, so the two findings surfaced 6.5 and 7.7 minutes in. The longest-path-first order minimizes a passing run's total; a failing run wants the cheap checks that fail first, as CI runs its lint stage before its tests. Every failure of this round and of the two before it was docgen, check_code or a docs build.
- **Ratchet rises the hook does not check yet**: docgen's two errors (a guide over its word cap, a hard wrap) and four rises, and check_code's five (complexity, nesting, name spread, clones) all reached the gate; the hook checks prose, compiles, pyflakes, and docgen and complexity per file; the `@card` rule stays open in step 3.
- **A clone pair found by hand**: check_code reports the duplicated-block count, not which pair is new, so finding the two new pairs took three comparisons against a HEAD worktree. One of them was the test import preamble, which conftest.py now holds.
- **A generated file the gate reads without naming it**: CodeRabbit's F5 fix kept a generator only when a kept gate's globs name its output; docgen reads help.json without naming it, so run 2's docgen failed on a stale copy. The first repair kept a generator whenever a kept gate's sources overlapped its own, and `--only kpi` then regenerated help.json for 29 s. Fixed the make way: docs and docgen declare `needs: [help]`, and a filtered run keeps the generators a kept gate needs or names.
- **The KPI reported the code account before the code check ran**: its Commit line reads the counts check_code's last run wrote, and the KPI ran first, so run 3's line said "duplicated block +4" where the tree had −2. Fixed: the KPI needs the code gate, and the counts are among its inputs.
- **The KPI ran the scenario suite again in the last run** (111.6 s, from 15.9 s): its tick series differs from run 3's by a few µs, so a kept output missed though the scenarios gate was cached; why the key moved is not traced yet.
- **The KPI's tick measured under load**: the Reviewer flagged host tick 14 to 317 µs with no cause in the diff. The KPI reads the scenarios gate's kept output (step 18), and that gate ran with one token at load 8 beside the test suite and a compile; alone, the scenario reads 7 µs. The KPI's `cores: all` isolates its own window, which no longer holds the measurement.

**What worked**: the S3 rebuild took 64 s where run 1's took 164 s (ccache, step 24); the Python suite 32 s on four workers; the cache held build-tests' and the KPI's passes where their inputs held; a full passing run took 388 s, from 418 to 627 s in the earlier rounds.

**Actions**: step 15 extended (the cheap, often-failing checks first; the scenarios gate isolated as the measurement it now is); step 3's next part unchanged (docgen and complexity per file in the hook); step 25 (check_code names each new clone pair against the committed list).

## After-action review: the fourth commit round (2026-11-19)

A day's work, about 70 files and 2,200 insertions, took five gate runs from 12:33 to 14:22. Run 1 stopped when the Reviewer, beside the gates, found two fleet-clock defects; run 2 failed three ratchets written during the day (code +24, prose +39, docgen 3 errors); the fixes in rounds 3 to 5 moved code inputs each time, and one refactor surfaced an order-dependent test (a process-wide `FleetTime` no case reset). The write-time hook had not run since 08:35 (`build/hook/checked.json` untouched), most likely because the session continued from a summary and its watcher was not registered again (a hypothesis); nothing reported its silence, and the agent read the silence as a clean tree. The last run passed every gate but the code ratchet at +2, both named in the commit.

## After-action review: the fifth commit round (2026-11-19 evening)

An afternoon and evening of bench-driven work, 42 files: the look pushed to the group, 25 PR review findings, Discovery and driver fixes. The gates ran as agreed: `--list` first, the KPI left out on the product owner's go, the Reviewer beside the gates.

- **Run 1, 20:03 to 20:17 (13 min 16 s)**: 13 of 15 gates passed; two ratchets failed, code +10 (complex functions +4, duplicated blocks +4, a large file, a long function) and prose +2 (a British spelling). The firmware build was the long pole (394 s), the code check waited behind the host build (155 s after it). The Reviewer, beside the gates, found five defects: a null write after a refused allocation, a regression the agent made the same afternoon (the picker's status view dropping the device card's URL and File rows), one membership rule in three places, a stale sentence, a file read once per group.
- **Correction, 20:17 to about 20:35**: the five findings fixed with a test each, and every rise cleared by Extract Function; the code check ran three times by hand (2.5 min each) and jscpd once to find the clones, since check_code `--files` does not show duplicates.
- **Run 2, 20:34 to 20:48 (13 min 11 s)**: 15 of 16 passed, the help regenerated first; the firmware build alone took the first 5.5 minutes, every other gate waiting behind it, then the code check 214 s. The unit suite failed two MQTT cases that pass alone and as `test_host.py` runs them; it ran beside the scenarios and the docs gates, and a port collision in its log shows two processes contending: a flake of the parallel schedule. Its rerun alone passed in 31 s. The round: two full runs and one single-gate rerun, about 27 minutes of gates and 18 of correction between them.

**What went wrong: correction afterwards instead of prevention beforehand.**

1. **The write-time hook had not run all day.** `build/hook/checked.json` last changed at 08:35, as in the fourth round; the fourth review named the cause (a session continued from a summary loses the watcher) and nothing re-armed it. Every rise run 1 found, the complex and long functions, the large file, the British spelling, is a rule the hook reports per file in seconds.
2. **Most edits bypassed the hook's trigger anyway.** The agent edited through Python and `sed` in the shell rather than the Edit tool, and a `FileChanged` watcher only sees what it is told to watch; the same edits through the editor tools would still have needed the watcher alive.
3. **Duplication is visible only to a whole-tree run.** Four clones came from this change (two in the look's header code, HLS's even rule made identical to RTSP's, a test's setup copied); no per-file check reports them, so the first sign was the 13-minute gate.
4. **The Reviewer read the push only at commit time.** The look push was a plan step finished at about 19:15; its crash path and the picker regression waited an hour for the commit's Reviewer. The step loop the textbook table names (the Reviewer per finished step) did not run.
5. **Checks run by hand are not cached.** The agent ran the unit suite, the JS and Python suites, docgen and prose many times outside the runner during the day, and the runner ran them all again, its cache knowing none of them.

**Improvements, in the order they pay back:**

- **The hook proves it is alive, and the gate runs it first** (step 20's purpose, the textbook table's "per-file checks at commit" row): `run_gates.py` runs `hook_written.check()` over every changed file as its first gate, before any build, failing in seconds on what run 1 found after 13 minutes; and the agent checks `build/hook/checked.json`'s age at the start of a session and after a summary, re-arming the watcher when it is stale.
- **Edits go through the editor tools**, so a write-time check sees them; a shell edit is for a mechanical rename across files, followed by the hook's check on the files it touched.
- **Clones per change**: jscpd run over the changed files against the tree (check_code's own `clones()`, filtered to the diff) inside that first gate, so a copied block shows before the build; about a minute where the whole check costs 2.5.
- **The Reviewer at every finished plan step**, on that step's diff, as the step loop says; the commit's Reviewer then reads a diff already read.
- **The agent runs a check through the runner** (`run_gates.py --only <gate>`), never by hand, so every pass is cached and the commit run repeats nothing.
- **The code check split in two**: lizard, jscpd and the boundary rules report in seconds without a build; only the blocking-call and stack-frame rules wait for check_nonblocking's build.
- **The firmware build with ccache** (`CCACHE_ENABLE=False` today): the long pole of every round, mostly recompiling what did not change.
- **No gate waits behind the firmware build that does not need it**: in run 2 every gate waited 5.5 minutes for it, since it holds every core token; the cheap checks start first (step 15's own next).
- **A gate that shares a port or a folder with another runs after it, never beside it**: the unit suite and the scenarios each declare what they hold, as a `needs` or a resource the scheduler keeps exclusive.

## After-action review: the sixth commit round (2026-11-20 afternoon)

56 files, +1,584 / −661: SuperSync's first steps and 14 CodeRabbit findings. **Planned**: about 10 minutes clean, 20 with one fix batch. **Happened**: the product owner's go at 13:26, every gate green at 14:03 (37 minutes), the commit at 15:01 after a decision on the host tick. Records: `build/gates/run-20261120-132839.json`, `-135526.json`, `-140247.json`.

| Step | Planned | Actual |
|--|--|--|
| Run 1 | about 8 min | 11.5 min: 14 passed, 3 ratchets failed; the S3 firmware the gate measures (esp32s3-n16r8) built for 5.5 min, every all-cores gate waiting behind it |
| Reviewer, beside run 1 | about 10 min | 8 min: 12 points, one a real defect (places parked the 20 ms read) |
| Finding the failures | none planned | about 9 min: the runner keeps only a failing gate's tail, so the errors were read by hand, including one blind `--only` rerun (3 min) |
| Fix batch | about 5 min | about 3 min, 15 files |
| Rerun | about 3 min | 4.7 min: four gates cached, the firmware incremental (60 s), the KPI 21 s; one temporal word left, in a C++ comment |
| Last word | none planned | 1 min: the comment reworded and prose alone rerun, the skipped code gates named in the commit |

The change grew during the gates from 51 to 56 files: six generated (help.json and the metrics), 15 written in the fix batch.

**What went wrong**

1. **Run 1's progress was hidden**: the runner piped through `tail`, so the minute lines the commit process asks for reached the product owner only at the end.
2. **The blocking-call ratchet rose 67 at once, seen only in the whole-tree check**: a virtual `footprint()` in `canvas()`, which the write-time hook compiles but whose `-Wfunction-effects` warnings it does not count.
3. **A failing gate's findings were cut off**: docgen's three errors and the temporal word sat above the tail the record keeps.
4. **The bench builds missed the gate's firmware target**: the round built esp32 and esp32s3-n32r16 for the boards, and the gate rebuilt esp32s3-n16r8 from scratch.
5. **The host tick had no baseline**: the two commits before skipped the KPI, so a 7 to 46 µs move could not be placed in this change or theirs.

**Actions**, as steps below: 29 (the hook counts `-Wfunction-effects` per compiled file), 30 (a failing gate's findings kept whole), 31 (the last bench build includes the gate's firmware target), 32 (classified changes skip the firmware), 33 (a fix round carries no new behavior), 34 (the KPI tick measured every commit, or its skip named with its baseline).

## A contributor's gates: Anjin's audit of his PRs (2026-11-21)

Anjin measured his 21 merged PRs of 10-28 to 11-21 from GitHub's API, his Claude Code transcripts and the gate records, and shared the report with the product owner. The first measurement from a contributor's side of the gates.

- **#258's gates, the one PR with gate records**: 13 `run_gates` runs, 58 min of wall time, about 4.4 min a run. The KPI gate took 27 min of it (47 %), the scenarios 12 min, the host tests 10 min. One failure in 13 runs: the prose check, on the first run.
- **The KPI at about 2.1 min a run** sits near its 176 s before step 18, where this plan's own rounds read 16 to 24 s from the kept suite output since. Whether his runs predate step 18 or the cache missed on his branch is the question to settle first: the answer is either nothing to do or the KPI cache key, keyed on the diff today (first after-action review).
- **Thirteen full runs for one PR** is the repeat the runner's cache targets: a run after a narrow fix reruns only the gates whose inputs moved.
- **Gate records vanish with the worktree**: `run_gates.py` writes `build/gates/` inside the worktree, and his other PRs' worktrees kept none, so #258 is the only PR he could time per gate. A record that outlives the worktree, or travels with the PR, makes every contributor's round measurable.
- **CI is not the bottleneck**: a median 6 min from PR open to the first green round, a round a median 4.2 min, 8 of 47 rounds failed (sanitizers, `checks`, Windows once).
- **Review waiting is out of scope here**: a median 6.6 h from PR open to merge, across a 9-hour time difference, which the product owner judged fast for a review of every line.
- **Limits**: agent minutes are estimates from transcripts, where parallel sessions overlap; foreground gate minutes are a floor, since a run sent to the background returns at once.

## After-action review: the ffmpeg hotfix round (2026-12-15 to 16)

14 files, +76 / −48: a video error message that names ffmpeg, the `.deb` recommending ffmpeg, ffmpeg's stderr kept, two docs, the release plan and three generated files. The tests covering the change run in under a second. **Happened**: "run pre-commit" at 23:59, the commit at 07:51 (7 h 52 min), of which about 30 minutes were gate runs. Records: `build/gates/run-20261216-001923.json`, `-004006.json`, `-074142.json`; the two stopped runs left logs only (`run-20261215-235941/`, `run-20261216-001231/`).

| Run | Start | Gates | Gate time | Result |
|--|--|--|--|--|
| 1 | 23:59 | 16 | 6 min | stopped for the Reviewer's fixes; its 5 passes lost, the cache being written at a run's end |
| 2 | 00:12 | 16 | 5 min | stopped to leave out scenarios and kpi; its 4 passes lost |
| 3 | 00:19 | 14 | 12.5 min | plans failed on a stale `docs/work/index.md` |
| 4 | 00:40 | 7 | 5.8 min, in 2 h 55 min of clock | the Mac slept mid-run; three timing tests failed at a load of 45 |
| 5 | 07:41 | 1 | 1.1 min | the suite passed |

Run 3 spent 812 gate-seconds in 749 s, nearly serial on a budget of four jobs:

| Gate | Time | Read | The change needed |
|--|--|--|--|
| esp32-fresh | 228 s, 1,069 objects | `platform_video.h`, through `platform.h`, which 42 files include | one stub line compiled |
| help | 157 s, alone and first, in all five runs | every header through libclang | one header's entry |
| docgen | 153 s | the whole tree | nine files |
| code | 76 s | the whole tree | seven files |
| test | 64 s | 4,468 cases | about 18 |
| hook | 48 s | the branch diff | 14 files |
| python | 32 s | the whole suite | the tests importing `package_host.py` |
| seven more | 33 s | | |

The whole-tree text checks (help, docgen, code, hook) took 434 s, 58 % of the run, for two changed doc lines and about 60 code lines; help.json was rebuilt whole five times, about 13 minutes.

**What went wrong**

1. **Two stopped runs**: 11 minutes of passes thrown away, the cache being written once a run ends. The agent stopped both, the second to change the gate set, where letting the run finish keeps them.
2. **The Reviewer's fixes reran every code gate**: it read beside run 1, as the process says, and its four real findings changed the code.
3. **A stale plan index**: a plan edited earlier left `docs/work/index.md` behind, which the write-time hook leaves to the plans gate, 12 minutes into the run.
4. **The Mac slept mid-run**, three hours of clock for six minutes of gates.
5. **Three timing tests fail under load**: `unit_platform_hub75pio_buffer.cpp:343`, `unit_platform_hub75pio_stub.cpp:408` and `unit_MoonShineModule.cpp:151` failed at a load of 45 and pass alone.
6. **One umbrella header**: a constant added to `platform_video.h` reached every ESP32 object through `platform.h`.

**Actions**: steps 41 to 45 below, beside the open steps this round measured: 4 (checks per changed file, about 280 s here), 5 (affected tests, about 90 s), 19 (help.json per header, about 150 s), 27 (the cost on screen) and 28 (each gate on what it reads: about 7 gates for this change, where 16 ran). The target for a change this size: about 7 gates in 2 minutes, plus the firmware build when an ESP32 file changes.

## The plan against the textbook (2026-11-19)

The textbook shape is layered, each layer catching its class of defect at its cheapest moment: **shift left and fail fast** (Humble and Farley's commit stage: [under five minutes, never ten](https://www.oreilly.com/library/view/continuous-delivery-reliable/9780321670250/ch07.xhtml)), an **inner loop** of seconds on the file written and an **outer loop** of CI on the whole tree, every stage checking **only what changed** ([pre-commit](https://pre-commit.com/) on the staged files, [Nx affected](https://nx.dev/docs/features/ci-features/affected)), fed by **small batches** ([Google: about 100 lines a change](https://google.github.io/eng-practices/review/developer/small-cls.html); [DORA](https://dora.dev/guides/dora-metrics-four-keys/)). Agentic development adds that the agent needs a verification signal at every step ([Anthropic's best practices](https://code.claude.com/docs/en/best-practices)), that a guardrail must prove it is alive, since an agent cannot notice a missing check, and that the agent's memory and rule changes stay visible to the human.

| Layer | When | What runs | Catches |
|--|--|--|--|
| Inner loop | every edit, seconds | the per-file checks on the file written (docgen, code, prose, compile) | budgets, complexity, wording, as written |
| Step loop | per finished plan step, minutes | the affected tests, and the Reviewer on that step's diff | design and logic defects while the step is fresh |
| Commit stage | once, under ten minutes | the per-file checks over the whole diff first, then the affected builds and tests | what slipped, in seconds rather than minutes |
| Outer loop | merge, on CI | everything, whole tree | cross-cutting and platform breakage |

| Practice | Textbook | MoonLight has | Gap | Refinement, and what it removes |
|--|--|--|--|--|
| Per-file checks at commit | pre-commit and [lefthook](https://lefthook.dev/usage/commands/run) run their hooks on the staged files | `hook_written.py` at write time; the gate runs whole-tree checks | the gate trusts the hook ran; on 2026-11-19 it had not | `run_gates.py` runs the hook's `check()` over every changed file as its first gate, before any build; removes step 20's bypass proposal and the by-hand hook runs |
| A guardrail that proves it is alive | a [dead man's switch](https://healthchecks.io/docs/monitoring_cron_jobs/): alert when the heartbeat stops | the hook writes `build/hook/checked.json` | nothing reads it, so a silent watcher reads as a clean tree | the runner's first line: "hook last ran at <time>; N of M changed files unchecked" |
| Editor-time feedback | on-save checks; Claude Code's [FileChanged](https://code.claude.com/docs/en/hooks) fires whatever wrote the file | step 16 | whether a resumed session re-registers the watcher is untraced | trace it once (`claude --debug hooks` on a resumed session); the first row holds either way |
| Ratchet per file and rule | [Spotless `ratchetFrom`](https://github.com/diffplug/spotless/blob/main/plugin-gradle/README.md), [Betterer](https://phenomnomnominal.github.io/betterer/docs/introduction), [Notion's per-file counts](https://www.notion.com/blog/how-we-evolved-our-code-notions-ratcheting-system-using-custom-eslint-rules) | totals per rule in `code.json` and `docgen.json` | a rise written at 10:00 shows at 13:00 as a whole-tree total | step 4's open half: counts per file and rule, the gate checks each changed file's row, the total a sum; removes the whole-tree lizard and docgen runs per commit |
| Cheap checks first | the commit stage's compile, unit tests and analysis in minutes | longest-path scheduling; step 15's cheap-first open | every failure of four rounds came from docgen, check_code or the docs build, 6 to 8 minutes in | the per-file gate above is the fail-fast stage; removes the open part of step 15 |
| Review of a small change, early | Google reviews one self-contained change and measures [response time](https://google.github.io/eng-practices/review/reviewer/speed.html) | step 8: the Reviewer per finished step | on 2026-11-19 it read the whole day at the end | step 11's reviewed ref, and `--list` printing the unreviewed diff's size |
| Small batches | DORA; the repo's own 400 lines and ten files for a contribution (`14-merge.yaml`) | one combined commit per cycle, the product owner's call | evidence: the rounds took 30, 38, over 60 and 110 minutes | none proposed; the numbers are for the product owner to weigh |
| Test isolation | [pytest-randomly](https://adamj.eu/tech/2018/01/08/pytest-randomly-history/): a leaky test rarely survives a shuffled order | `test_main.cpp` resets each process-wide state by hand | each new static needs its reset; the missing one surfaced in a commit round | CI's sanitizer lane runs doctest `--order-by=rand` and prints the seed |
| Measure the gates | DORA's lead time, change fail rate, rework | step 1: a record per run | no number per round | a round record: lead time, runs per round, time to first failure, fail rate per gate, hook coverage; removes the hand-timed reviews above |

**The five refinements with the most saving per effort**, from the research: (1) the hook's checks as the runner's first gate over the diff, an hour; (2) the heartbeat line, minutes; (3) counts per file and rule, a day; (4) the round record, half a day; (5) random test order in CI's sanitizer lane, minutes.

## End states

| | End state | Gains | Loses |
|---|---|---|---|
| A | **The gate runner only**: the card as written. | Each gate runs once per round, a rerun only where its inputs changed. | Every check still reads the whole tree, and the rules are still met after the fact. |
| **B** | **Rules at write time, checks per changed file, CI as the full sweep**: the steps below. | Most findings never happen; a commit round costs the changed files' checks and the affected tests; the merge gate reads CI instead of repeating it. | A per-file mode in three checks and a test map to maintain. |

**Recommended: B.**

## Steps

The steps still open are v9's gate work: [the v9 plan](Plan-20261214%20-%20v9%2C%20one%20architecture%20from%20the%20top%20down.md#the-gates-revisited) links them from its steps 21 and 24.

| # | Step | Status | Effort |
|---|---|---|---|
| 1 | **Every gate run improves the next, Plan-Do-Check-Act**: [run_gates](../../moondeck/MoonDeck.md#run_gates). Next: a record of the whole round, first run to first pass. | ✅ | half a day, on the runner |
| 2 | **The gate runner**: [run_gates](../../moondeck/MoonDeck.md#run_gates). | ✅ | a day |
| 3 | **Rules at write time**: a project hook (`.claude/settings.json`, FileChanged since step 16) runs the per-file checks of step 4 on the file just written and hands the findings back to the agent at once: a help line over its cap, a hard wrap, a negation, an em-dash, a British spelling, a complexity rise. The agent fixes the line while it is open, so the commit gate finds what the hook already reported. It also compiles the written C++ file alone (`-fsyntax-only` with the flags from the build's `compile_commands.json`), and runs pyflakes on a written Python file, so a broken declaration or a half-renamed variable surfaces in seconds rather than in a rebuild or a KPI run (step 6 of the host rename left `collect_kpi.py` reading a variable it no longer defined), and it reports a stray backup file (`*-E`, `*.orig`, `*.bak`) beside the file it wrote. The rules keep their one home in the standards and the checks; the hook calls them. | 🚧 `hook_written.py` (2026-11-17), the one write-time hook, run in the background and reaching the agent on a finding: the prose rule, a single-file C++ compile with the host build's flags (headers too), pyflakes, docgen and the code check per file through their `--files` mode, a stray backup file; next: a module card without `@card` read from its header, since docgen reads that rule from help.json and on 2026-11-18 it failed two runs | half a day |
| 4 | **Checks per changed file**: `check_docgen`, `check_prose` and `check_code` take the changed files and update the committed counts by their delta, since the counts are per file already. Cross-file measures (jscpd's clones, name spread) run in full at the merge gate and in CI. | 🚧 `--files` on check_docgen and check_code: the per-file rules' findings for the named files, which the write-time hook runs (2026-11-17); next: the committed counts updated by the changed files' delta, so the full run leaves the commit round | a day |
| 5 | **Affected tests first**: the build's dependency files map a changed header to the test files that include it; a commit round runs those cases, and the full suite runs at the merge gate and in CI. `pytest` does the same for a changed script, by import. Scenarios the same way: each names the module types it builds, so a changed file maps to the scenarios that build its module, and a shared core header still runs them all; the KPI keeps the last measurement of the rest (step 18). | ⏳ | a day |
| 6 | **CI is the merge gate's full sweep**: [Merge](../moonwalk.md#pre-merge). | ✅ | an hour, in the YAML |
| 7 | **KPI per merge**: `collect_kpi` runs at the merge gate, and a commit message carries "as measured at <commit>" unless the change reaches the render path, which the trigger table can say by glob. | ❌ the product owner kept CLAUDE.md principle 4, every commit measured (2026-11-17), so the commit KPI runs on every code change; step 15 runs it alone and earlier, which wins back part of its time | an hour |
| 8 | **The Reviewer per step**: [Commit](../moonwalk.md#commit). | ✅ | the process text |
| 9 | **Each commit of a split passes on its own**: when a round splits for size, the runner checks each commit's tree, since `check_prose` reads the committed branch (`main...HEAD`) and CI runs on each push: on 2026-11-17 the first of two commits carried a `today` and a docgen rise whose fixes sat in the second, and its push failed CI. A split is cut by the runner's rename classifier (step 10), not by hand. | ❌ a split commit is rare, and CI checks every push (2026-12-14) | half a day |
| 10 | **A rename classifier for review**: the runner sorts a diff's files into provably mechanical (every changed line turns back into its old line when the rename's substitutions are undone, or the file is generated) and the rest, so the product owner reads only the rest. On 2026-11-17 it cut a 125-file rename to 28 files to read. | ❌ it serves reading a diff and enforces no rule (2026-12-14) | an hour |
| 11 | **Incremental review**: each Reviewer pass records the last commit it read (a ref such as `refs/reviewed/<branch>`), and the next one reads only the commits after it, as CodeRabbit's incremental review does; the pre-merge review adds one branch-wide pass for what only the whole shows (leftover greps, the release contract end to end, migrations against MIGRATING) instead of rereading every file. On 2026-11-17 the pre-merge Reviewer reread 428 files that seven commit-time reviews had read already, and its findings were the branch-wide kind. | ⏳ | half a day |
| 12 | **Split `platform.h` by concern**: built as step 7 of the builds plan, [the platform page](../moonmodules/platform/index.md). | ✅ | a day, mechanical, with the builds on every target proving it |
| 13 | **Every build compiles in parallel, bounded**: `build_jobs()` in [build_host.py](../../moondeck/build/build_host.py). | ✅ | an hour |
| 14 | **A shared job budget, the jobserver way**: one budget per machine, min(cores less two, GB of memory less four), in `moondeck/_budget.py`, handed out through GNU make's jobserver protocol itself (a named pipe holding one token per job, announced as `MAKEFLAGS=--jobserver-auth=fifo:<path>`), not a look-alike, so a gate run, a MoonDeck card and an agent's batch started together never exceed it and a later one waits for a token. Heavy work (a build, an ESP32 compile, a full suite) takes tokens; light checks run in what is left; everything dispatched runs niced. make and ninja (1.13 and later, its jobserver client) take tokens from the same pipe, so the compilers inside a build count too. The gate runner (step 2) is its first user; `build_host.py`'s bound (step 13) moves into it. On 2026-11-17 three agent `git grep` runs, an ESP32 build and the Python tests at once raised the load to 77 and stalled the laptop's MoonLight. | ✅ `moondeck/_budget.py`, the jobserver pipe the runner's gates take tokens from (2026-11-17); the cards and builds taking tokens dropped 2026-12-14, as machine load rather than a rule's enforcement | a day |
| 15 | **Gates scheduled by what they need, not by a label**: the first run's record (2026-11-17, 418 s) showed one or two of eight cores busy for six of its seven minutes, since `run_gates.py`'s `HEAVY` lumps the gates that fill every core (a compile) with the long single-threaded ones (the suites, the scenarios, the KPI) and runs them all one at a time. The textbook shape is make's: each gate declares what it needs, the tests and scenarios after the test build and nothing else after a build; a compile takes the tokens ninja fills, the KPI runs alone since a gate beside it skews its timings (the run's tick moved 10 to 12 µs), and every other gate takes one token, the Python and JavaScript suites starting at once. The long suites shard: pytest-xdist (`-n` tokens) for Python, doctest's test-case filters for the host suite. About 7 minutes to 3 or 4 for a tree like this one. | 🚧 each gate's `needs` and `cores` in the YAML, `run_gates.py` starting a gate once its needs passed and its tokens are free, all at once or none (`JobBudget.try_acquire`), the longest path to the end first by the records' times, the count reaching the gate's builds (`CMAKE_BUILD_PARALLEL_LEVEL`) and the Python suite's pytest-xdist workers: 792 tests in 33 s on 4 workers, from about 95 s (2026-11-18); next: the host suite sharded by doctest's `--first`/`--last`, and a full round's record to measure the whole; the cheap checks that fail most (docgen, check_code, the docs build) started first, ahead of the longest path, since on 2026-11-18 every failure surfaced from them 6 to 8 minutes into a run; the scenarios gate holding every core, since the KPI's tick is its run's (step 18) and measured 317 µs at load 8 where the scenario alone reads 7 µs | half a day |
| 16 | **The write-time hook**: [hook_written.py](../../moondeck/check/hook_written.py), run on `PostToolUse`. | ✅ | an hour |
| 17 | **A firmware is stale by content, rebuilt once by the runner**: [check_esp32_built](../../moondeck/MoonDeck.md#check_esp32_built). | ✅ | an hour |
| 18 | **The KPI measures what the scenarios ran**: [collect_kpi](../../moondeck/MoonDeck.md#collect_kpi). Next: a record per scenario rather than per run. | ✅ | half a day, after measuring where its time goes |
| 19 | **docgen's help freshness cached by its inputs**: help.json's rebuild parses every header with libclang; it reruns when a header changed since its pass. check_code's build is step 22. | ⏳ | half a day |
| 20 | **A proposal that fits the rule**: [run_gates](../../moondeck/MoonDeck.md#run_gates). | ✅ | an hour |
| 21 | **help.json generated once, just before the commit**: [Commit](../moonwalk.md#commit). Next: the generator cached by its inputs' hash (step 19). | ✅ | an hour |
| 22 | **A check reads the build, it does not make one**: [Commit](../moonwalk.md#commit). | ✅ | an hour |
| 23 | **The KPI cached by what it measures**: its cache key is the hash of the binaries it runs and the scenario inputs, not the diff, so a comment or a doc edit reuses the last measurement. | ❌ its premise does not hold: the KPI counts lines and comments too, and a comment that shifts lines changes the binary through `__LINE__`; most of its 122 s is the unit and scenario suites run again, which is step 18 (2026-11-18) | an hour |
| 24 | **ccache sized for every target**: [the compiler cache](../reference/build-system.md#the-compiler-cache). | ✅ | minutes |
| 25 | **check_code names a new clone pair**: the duplicated-block rule reports a count, so a rise means finding the new pair by hand; on 2026-11-18 that took three comparisons against a HEAD worktree. The check compares its pairs, by file and without line numbers, with the committed run's and names each new one, as it names a new complex function. | ✅ `clone_rises` and `clones_created` in [hook_written.py](../../moondeck/check/hook_written.py) name a new pair as it is written | an hour |
| 26 | **A merge from a green branch runs no gate**: with `MERGE_HEAD` present, the runner asks `gh` whether the merged-in commit's CI passed (main's does, by branch protection); if it did, the files that came over unchanged are checked by that CI and the branch's own by its last commit, and the files differing from both parents (git's combined diff, `git diff --cc`) go to CI on the merge push. The run says "nothing to run: merged from main, green at <sha>". The metrics stay out of the trigger: code.json merges three-way per counter (ours + theirs − base), repo-health keeps the branch's copy for the next commit's KPI to rewrite. On 2026-11-18 merging #257's main ran every gate for 13 minutes, since main's `platform.h` change recompiled the tests (340 s) and the S3 (174 s), where both parents were green. | ⏳ | an hour |
| 27 | **No gate run starts without its cost on screen**: `run_gates.py --list` prints each gate's expected time from the records and flags a rebuild when the diff touches a widely included header (by includer count, step 12), and the agent shows that line and waits for the product owner's go before running. On 2026-11-18 a merge's run was announced as 5 to 7 minutes and took 13. | ⏳ | an hour |
| 28 | **Every gate runs only on what it reads, the next change** (product owner, 2026-11-19): a rerun after a two-file fix (a MoonWalk YAML and a Python test) ran nine gates where two could be affected, docgen and the Python suite, since triggers name more than their inputs. Each gate's `given` names the files whose change can move its result, and "every change" goes: specs on the spec files, backlog on the plan and backlog files, firmwares on the firmware catalog and its scripts, help and docs on what reaches their output, prose and the hook gate on the files changed since the last pass rather than the whole branch diff. Verified by the next round's record: each gate it runs traces to a changed file it reads. The pragmatic rule the product owner applied by hand before any runner, run what the change can affect, written into the triggers. | ⏳ next | half a day |
| 29 | **The hook counts `-Wfunction-effects` per compiled file** (2026-11-20): it already compiles each header it checks; counting the blocking-call warnings against HEAD's compile of the same file reports the render-path ratchet at write time, where the sixth round saw a rise of 67 only in the whole-tree check. | open | hours |
| 30 | **A failing gate's findings kept whole** (2026-11-20): the record keeps a gate's error section in full beside its tail, so a failure is read from the record, never from a rerun. | ✅ the record keeps each gate's tail and the path of its whole log (`run_gate` in [run_gates.py](../../moondeck/check/run_gates.py)) | an hour |
| 31 | **The last bench build includes the gate's firmware target** (2026-11-20): after the last C++ change, the board build also builds esp32s3-n16r8, so the freshness gate checks rather than builds. | ❌ the target it names is gone: the gate builds esp32s3-opi (2026-12-14) | minutes |
| 32 | **Classified changes skip the firmware** (product owner, 2026-11-20): a C++ change whose token stream equals HEAD's once comments are stripped, and a change to host-only files (`src/platform/host`, `test/`), skip the firmware build and the KPI; the runner proves the class rather than trusting it. A pure move stays built, the ESP32's compiler differing from the host's. | open | half a day |
| 33 | **A fix round carries no new behavior** (product owner, 2026-11-20): after the first gate run, a batch holds only what makes the gates pass and the Reviewer's correctness findings; a new behavior goes to the backlog for the next change. | open | a rule |
| 34 | **The KPI tick measured every commit, or its skip named with its baseline** (2026-11-20): a commit that skips the KPI leaves the next without a baseline, as the sixth round found a 7 to 46 µs move it could not place. | open | a rule |
| 35 | **The merge run's cache reads the last passing commit run** (product owner, 2026-11-20): the pre-merge gates compare with `main`, so every file the branch changed counts as new though each commit passed its gates; on 2026-11-20 the hook, MoonBase and part of the docs reran for files unchanged since. A gate reruns for files changed since its last pass, the merge's resolution and `main`'s files whose own CI skipped that gate (#258 skipped the ESP32 build). | open | half a day |
| 36 | **The MoonBase gate builds MoonBase alone** (product owner, 2026-11-20): `esp32-fresh-moonbase` runs `build_esp32.py --firmware esp32`, the whole classic family, the app, MoonBase, every board's bootloader and the migration image, 421 s on 2026-11-20, where the check needs the MoonBase image. | open | an hour |
| 37 | **The firmware freshness reads ninja's dependencies** (2026-11-20): after its build, `check_esp32_built.py` walks the source folders file by file (`newest_source`, an `rglob` per folder), about four of the 502 s of the 2026-11-20 merge run at one core; `ninja -t deps`, which the script already reads, names every input. | ❌ about 4 of 502 s by its own measure, and ninja's dependencies already scope the build (2026-12-14) | an hour |
| 38 | **The hook compares prose findings with HEAD** (product owner, 2026-11-20): `diff_gate` fails on any prose warning in a touched file, so a file met for a one-line fix fails on sections it never changed (five long sections in moonlight.md and mooncore.md on 2026-11-20); it compares as it does for lizard and jscpd, failing on what the change raised. | ✅ `check_prose --files` reports a change's added lines and only the sections it lengthened | an hour |
| 39 | **A manual hook run cannot hang** (2026-11-20): four manual `hook_written.py` runs waited on the queue's lock for up to six and a half hours, each behind the one before; a stale holder is detected by its process and a run waits a bounded time. | ✅ the hook takes its lock without waiting, and a deadline bounds every check | an hour |
| 40 | **The code check's build uses its cores** (2026-11-20): after a widely included header changed, its build compiled the test target one file at a time (`make -s`, no jobs), 324 s of the code gate, where the host build before it took 19 s; it builds with the runner's job tokens or reads that build (step 22). | ✅ `check_nonblocking` builds with `--parallel build_jobs()` | minutes |
| 41 | **A pass is cached as its gate finishes** (2026-12-16): `save_result` writes each gate's result to `build/gates/cache.json` the moment it finishes, so a stopped run keeps every pass before the stop. | ✅ | an hour |
| 42 | **A run keeps the machine awake** (2026-12-16): `run_gates.py` holds `caffeinate -i` on macOS for its length, as a build does, so a sleeping laptop pauses no gate. | ⏳ | minutes |
| 43 | **The hook regenerates the plan index** (2026-12-16): a written `docs/work/Plan-*.md` reruns `plan_index.py`, so the plans gate reads an index already current. | ⏳ | minutes |
| 44 | **A file includes the concern header it uses** (2026-12-16): sources include `platform_video.h` and its siblings directly, `platform.h` stays for the few that need all, so an edit to one platform API rebuilds the files using it. Step 12 split the headers; this ends the umbrella's reach. | ⏳ | half a day, mechanical |
| 45 | **The timing tests hold under load** (2026-12-16): the three of the review above wait on their condition for a bound that a loaded machine meets, so a shared CI runner and a busy laptop pass them. | ⏳ | an hour |
| 46 | **An editable gate plan per tree** (product owner, 2026-12-16): `run_gates.py --plan` writes the plan for the tree as it stands, one line per gate as `git rebase -i`'s todo list has one per commit: `run` or `skip`, its parameters (the files a check reads, the test cases, the firmware), its scope and the reason it is in, its expected time from the records, and the total. The scope comes from MoonModel's reverse links (a changed file, its component or module, the tests and checks covering it) and the compiler's dependency files, as regression test selection and Bazel's `rdeps` select; MoonModel's view shows the plan as a change-impact overlay. The product owner reviews it, in the file or in MoonDeck, turns lines off or narrows them, each change with its reason, and `--apply` runs exactly that plan, refusing a tree changed since, as Terraform's `apply` refuses a stale plan. A skipped or narrowed line is a recorded risk acceptance: its reason reaches the run record and the commit message, and the merge gate and CI run everything, as Google's TAP runs all tests after submit. Builds on steps 4, 5, 27, 28 and 41; the plan lives in `build/gates/` beside the records, an instance the model computes rather than an item it holds. | ⏳ | a day |

## Every script, its cost and its value

Measured on 2026-11-17: the PR runs of #255 and `hub75-encoder` and the main push that merged #254. GitHub Actions is free on a public repository, so a CI job costs wall time and attention, never money; a PR's CI finishes when ThreadSanitizer does, 6 to 8 minutes. Local figures are this plan's measurements; "est." marks an estimate from what the script runs. Two facts the code shows that the process text does not: `check_code` runs an incremental desktop build itself (`check_nonblocking.build_output`), so after a header change it carries the 5 to 8 minutes and `build_host` then costs seconds; and `collect_kpi` runs `mm_tests` and the whole `mm_scenarios` suite again, so a code commit round runs the unit suite twice.

| Script or job | Where it runs | Cost | What it catches | Overlap | Conclusion | The change |
|---|---|---|---|---|---|---|
| **Local commit gates** | | | | | | |
| Reviewer reads the staged diff | local commit, on ten files | 5 to 15 min agent time (est.) | design, duplication, hot path, spec drift | CodeRabbit on request | change trigger | per finished step (step 8), so commit time carries only the last step's |
| `check_specs` | local commit, every change | seconds | an undocumented module, a dead doc link or `docPath` | `findings.yml` | keep | the hook runs it per written file |
| `check_prose` | local commit, every change | under 1 min | em-dash, British spelling, negation, "e.g." on added lines | `findings.yml`, `prose.yml` | optimize | the hook on the written file (step 3); the gate reads the diff as now |
| `build_docs --strict` | local commit, `**/*.md`, `docs/**`, `moonwalk/**` | 10 to 20 s | a broken link or dead anchor | none before the merge: `deploy-pages` renders after it | keep | the same call in `findings.yml`, so CI is the sweep |
| `check_docgen` | local commit, `**/*.md`, `src/**`, `test/**` | under 1 min | help-line caps, comment rules, hard wraps, a stale help.json | `findings.yml` | optimize | per changed file with a delta on the counts (step 4); the hook calls it |
| `project_mirror --check` | local commit, every change | seconds, network | a card edited on the Project since the last render | none | change trigger | pre-merge only: drift comes from the Project, never from the diff |
| `check_taglines` | local commit, README or CLAUDE.md | seconds | the platform sentence differing between the two | `findings.yml` | keep | none |
| `check_code` | local commit, `src/**`, `test/**` | under 1 min, plus the incremental build it triggers (30 s to 8 min) | complexity, length, nesting, clones, boundaries, hot-path calls, frames over 512 bytes | `findings.yml` runs the text half; the compiler half is local only | optimize | lizard and the compiler rules per changed file; jscpd and name spread at the merge and in CI |
| `build_host` | local commit, `src/**`, `test/**` | 30 s to 2 min incremental, 5 to 8 min after a wide header | a compile error or warning on clang | `check_code` built already; CI builds on 5 systems and GCC | keep | runs once per round through the runner (step 2) |
| `build_host --tests` and `test_host` | local commit, `src/**`, `test/**` | about 3 min, 3,403 cases | a behavior regression | CI's ASan lane runs the unit suite; `collect_kpi` runs it again | optimize | affected cases per commit (step 5), the full suite at the merge and in CI |
| `check_esp32_built --firmware esp32s3-n16r8` | local commit, `src/**` | 0.1 s; a stale binary costs an ESP32 build, 5 to 9 min | an ESP32 compile break; nothing else compiles ESP32 before main | `release.yml` builds 16 firmwares on a main push only | change trigger | one S3 build in CI on pull requests; local at the merge and when `src/platform/esp32/**` changes |
| `check_esp32_built --firmware esp32` | local commit, `moonbase/**` | as above | a MoonBase image break | same | keep | rare trigger |
| `build_host --no-jit` | local commit, `src/*/moonlive/**` | 2 to 8 min (est., a second build tree) | a helper left outside its guard, fatal under GCC | CI's GCC builds compile with the JIT on | keep | rare trigger |
| `collect_kpi --commit` | local commit, `src/**`, `test/**` | 1 to 2 min: `mm_tests` again, `mm_scenarios`, `idf.py size`, a serial tick capture | a tick, flash or size regression; the one gate that runs the scenario suite | its unit run repeats `test_host` | change trigger | per merge (step 7); its `mm_tests` run goes; the scenario suite moves to `host-tests` |
| `test_tooling --js` | local commit, `src/ui/**`, `mooninstaller/**` | 5 s | UI and installer logic, the Improv golden vector | `test.yml` js | keep | none |
| `check_devices` | local commit, `src/ui/**`, `mooninstaller/**` | seconds | a device catalog entry its three clients disagree on | `findings.yml` | keep | none |
| `test_tooling --python` | local commit, `moondeck/**`, `moonwalk/**`, `docs/moonmodules/**/*.md` | 1.5 to 2.5 min, 770 cases | MoonDeck scripts, MoonLive scripts as C++, the checks' own rules | `test.yml` python | optimize | the tests that import the changed script (step 5); a `moonwalk/**` or `.md` edit runs the generator's tests |
| `check_firmwares` | local commit, `moondeck/**` | seconds | `firmwares.json` drifted from `FIRMWARES` | `findings.yml` | keep | none |
| `improv_smoke_test` | local commit, Improv files, a board attached | 1 to 2 min (est.) | provisioning end to end on a real board | none | keep | rare trigger |
| **Local merge gates** | | | | | | |
| The commit checks over `main...HEAD` | local merge | 12 to 20 min for a code branch | what a green series of commits hides | every build and test CI ran on the PR | change trigger | read CI's checks (step 6); local keeps the ESP32 freshness, the KPI and the judgment gates |
| `build_host --gcc --tests` | local merge, when CI asks | 8 to 12 min (est., a full GCC tree) | `-Wstringop-truncation`, transitive includes | CI's Linux jobs compile with GCC on every PR | keep | conditional on a CI failure already |
| Judgment: docs in sync, title, perf snapshot, README | local merge | 5 to 10 min agent time | drift between docs, commits and the PR text | none | keep | none |
| **Release** | | | | | | |
| Every commit check, triggers ignored | release | 20 to 30 min | the sweep before the binary ships | CI on the tag reruns the builds | keep | one event per release |
| `build_esp32` per chip family | release | 5 families at 5 to 9 min each | a family that compiles differently | `release.yml` builds all 16 after the tag | keep | none |
| `verify_version`, `release_stage`, container, Pages | CI on tag and main push | 0.3, 0.7, 2.0, 1.2 min | a tag that disagrees with `library.json`; staging | none | keep | none |
| **CI jobs** | | | | | | |
| `findings.yml` checks | CI, every PR and main push | 1.7 to 2.0 min | the seven text checks, annotated and as SARIF | the local gates above | keep | the full sweep the local per-file checks lean on |
| `prose.yml` vale | CI, PR touching `.md`, `.h`, `.cpp` | 0.5 min | Vale errors on added lines, never failing | `findings.yml` runs Vale on the same lines and fails | delete | `findings.yml` covers it fully; its own header plans its removal |
| `generated-files.yml` | CI, fork PRs touching metrics or scenarios | seconds, skipped on our PRs | a contributor's measured file | none | keep | none |
| `test.yml` python | CI, every PR and main push | 0.9 to 1.1 min | as local | the local gate | keep | none |
| `test.yml` js | CI, every PR and main push | 0.3 to 0.4 min | as local | the local gate | keep | none |
| `test.yml` restore | CI, every PR and main push | 0.8 to 2.4 min, ccache | a restore regression with two readers | none locally | keep | none |
| `test.yml` teensy | CI, every PR and main push | 1.5 to 2.2 min | a platform seam the Teensy lacks; the one Teensy compile before main | `release.yml` on a main push | keep | none |
| `test.yml` sanitizers (address, thread, realtime) | CI, every PR and main push | 3 to 5.5, 5.7 to 9, 2.8 to 5 min; TSan is the PR's critical path | use-after-free, data races, hot-path allocation; TSan found four races in recent commits | the ASan lane repeats the unit suite | keep | none |
| `release.yml` on a PR: macOS, Windows, Linux x64 and arm64, Android | CI, PR touching `src/**`, `test/**` | 1 to 2.8 min each, about 12 runner min, 3 to 7 wall | MSVC and GCC breaks, installable programs | the local clang build | keep | one S3 ESP32 build added here (see `check_esp32_built`) |
| `release.yml` on main: 16 ESP32 builds | CI, main push | 4 to 9 min each, about 100 runner min, 9 wall | every shipped variant for `latest` | the local S3 gate | keep | none |
| `release.yml` on main: teensy, release, container, Pages | CI, main push | 2.2, 0.7, 2.0, 1.2 min | the published artifacts | none | keep | none |
| `codeql.yml` | CI, push to main and `next-iteration`, weekly | 7.2 min, never a gate | taint across the six packet parsers; three `localtime` findings | a branch push doubles it with main | change trigger | main and the weekly run, as its header says |
| CodeRabbit | on request on the PR | minutes, an hourly budget | an outside read | the Reviewer | keep | none |

### The largest savings, ranked

1. **Reruns after a rule fix, 15 to 25 min per commit round.** The 2026-11-17 round ran the build three times and the suite three times. The hook at write time (step 3) and the cached runner (step 2) cut each to one run.
2. **The merge gate reads CI, 12 to 20 min per merge.** Build, suite, Python, JS, docgen and the text half of `check_code` ran on the PR already; what stays local is the ESP32 freshness, the KPI, the bench and the judgment gates.
3. **One ESP32 build per branch, 5 to 9 min per commit.** `check_esp32_built` rebuilds the S3 after nearly any `src/**` edit; a CI S3 build on pull requests and a local build at the merge keep the guard at one build per branch plus platform changes.
4. **Affected tests, 3 to 4 min per commit.** The suite's affected cases instead of 3,403, and the Python tests that import the changed script instead of 770.
5. **KPI per merge and one suite run, 1 to 2 min per commit.** `collect_kpi` moves to the merge gate and stops running `mm_tests`; the scenario suite it carries moves into `host-tests`.
6. **Two CI changes with no wall saving:** `prose.yml` goes (fully covered by `findings.yml`), and CodeQL runs on main and weekly only (7 runner min per branch push).

## Open questions

- **How far "affected tests" may go before a full run**: every commit round runs the affected cases only, or the full suite once per round as now and the affected cases on a rerun. **Recommended**: affected only per commit, full at the merge gate and in CI, since CI runs the full suite on every push already.
- **Whether a hook may block**: the hook reports, or refuses the edit until its findings are fixed. **Recommended**: reports; a half-written change legitimately fails a check for a minute.

## Backlog

- **A Windows compile gate on the Mac (2026-11-24).** Windows builds with clang-cl since 2026-11-24, and Clang cross-compiles: `clang-cl` and `lld-link` on macOS or in a Linux container, against the Windows SDK and Microsoft's C++ library that `xwin` downloads from Microsoft (used, not redistributed, so no public image carries them), through a CMake toolchain file and Ninja. It compiles and links, and runs nothing, so the tests and the released build stay on Windows. It would have caught both Windows-only errors clang-cl found that day (an unused capture and three unused variables in `platform_host.cpp`) before any Windows machine built, in minutes against 27 on the mini PC. A spike first, after CI has built with clang-cl once: install `xwin`, write the toolchain file, link the app target. A gate triggered by Windows-guarded code if the spike holds.
- **One warning list for every compiler (2026-11-24).** Windows' clang-cl takes `/W4 /WX` alone; the five tier-zero warnings and the nonblocking check (`-Wfunction-effects`, `-Wframe-larger-than`) are added on Clang and GCC, so code under `#ifdef _WIN32` is held to less. clang-cl accepts those flags, so the two branches of `CMakeLists.txt` can share one list. After the cross-compile above, which makes each round of build, read and fix a matter of minutes where the mini PC takes 27.

## What it removes

The hand-typed gate chain and its rerun judgment; whole-tree reruns after a one-line fix; local reruns of what CI runs; a KPI run per commit; and most rerun loops, since the hook reports a rule as the line is written.
