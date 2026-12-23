"""MoonDeck's Stop and its running indicator find a card's server by the program it runs, so a command that only mentions the name stays
alive: a shell working in the MoonLight checkout, a build of another firmware, an agent's job (moondeck/moondeck.py, runs_program).
Run: `uv run --with pytest pytest test/python -q`.
"""

import moondeck

CHECKOUT = "/Users/me/Developer/GitHub/MoonModules/MoonLight"


def test_the_server_binary_is_the_program_it_runs():
    assert moondeck.runs_program("./build/macos/MoonLight", "MoonLight")
    assert moondeck.runs_program(f"{CHECKOUT}/build/macos/MoonLight --port 8080", "MoonLight")


def test_a_command_that_only_mentions_the_name_runs_another_program():
    assert not moondeck.runs_program(f"/bin/zsh -c cd {CHECKOUT} && uv run moondeck/build/build_esp32.py", "MoonLight")
    assert not moondeck.runs_program(f"uv run {CHECKOUT}/moondeck/run/run_host.py", "MoonLight")
    assert not moondeck.runs_program(f"/usr/bin/python3 {CHECKOUT}/moondeck/moondeck.py", "MoonLight")


def test_an_interpreter_runs_its_script_flags_skipped():
    assert moondeck.runs_program("python3 moondeck/run/preview_installer.py --port 8000", "preview_installer.py")
    assert moondeck.runs_program("/x/.venv/bin/python -u /x/.venv/bin/mkdocs serve", "mkdocs")
    assert not moondeck.runs_program("python3 moondeck/docs/build_docs.py --serve", "mkdocs")
