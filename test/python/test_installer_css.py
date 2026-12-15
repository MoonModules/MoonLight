"""The installer's stylesheet makes `hidden` hide whatever class an element carries, as the device UI's does."""

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
HIDDEN_WINS = re.compile(r"^\s*\[hidden\]\s*\{\s*display:\s*none\s*!important;\s*\}", re.MULTILINE)


def test_every_page_stylesheet_lets_hidden_win_over_a_class_display():
    # The picker's rows are `.control-row { display: flex }`, which beats the browser's own [hidden] rule: this rule
    # is what takes a hidden row, such as the -lite line under Firmware, off the screen.
    for sheet in ("mooninstaller/install.css", "src/ui/style.css"):
        assert HIDDEN_WINS.search((ROOT / sheet).read_text(encoding="utf-8")), sheet
