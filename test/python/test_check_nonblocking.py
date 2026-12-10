"""The float scan of check_nonblocking: a formatTo call whose format carries `%f`, `%g` or `%e` allocates on newlib, and a literal percent sign is text. Run: `uv run moondeck/test/test_tooling.py --python`."""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "moondeck" / "check"))

from check_nonblocking import has_float_conversion  # noqa: E402


def test_a_float_conversion_is_found():
    assert has_float_conversion('formatTo(buf, n, "%.1f A", amps);')
    assert has_float_conversion('formatTo(buf, n, "%g", x);')


def test_a_literal_percent_before_a_word_starting_with_f_is_no_conversion():
    assert not has_float_conversion('formatTo(limit, n, "%s, white capped at %d%% for %u.%u A", line, w, a, b);')


def test_integer_and_string_conversions_are_no_float():
    assert not has_float_conversion('formatTo(buf, n, "%u fps, %s", fps, name);')
