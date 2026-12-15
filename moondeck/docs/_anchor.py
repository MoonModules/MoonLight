"""The anchor the docs site gives a heading, the one home MoonDeck, MoonModel and the docs build read it from."""
import re

from markdown.extensions.toc import slugify


def heading_id(heading: str) -> str:
    """Python-Markdown's toc slugify over the heading's text with its inline markup removed, as the site renders it; a hand-rolled
    mimic drifts on accents and repeated separators."""
    return slugify(re.sub(r"[`*]|\[([^\]]*)\]\([^)]*\)", r"\1", heading), "-")
