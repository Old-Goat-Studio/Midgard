# SPDX-License-Identifier: Apache-2.0
"""The keys for the text the player reads (milestone 6.4 step 1).

The designer writes text where it is used (a button's text on its screen, a stat's name); the
English stays there. Each such text also has a key made from its place, and its row in the
project's `string` table (key, English, a note for translators), which is what a translation is
made from (a language's text replaces the English by key):

    screen.<screen id>.<element id>     an element's text (text, button, check, option)
    stat.<id>                           a stat's name, as the HUD shows it
    difficulty.<id>                     a difficulty level's name

(The game's title, tagline and description, scene names and the Calendar's names already had
keys.) sync() keeps the rows in step with the data, so nothing has to be converted by hand and
a project from before keys is brought along the first time it opens. The engine has its own
strings (engine/core/include/midgard/strings.h), which are not in the project.
"""
from __future__ import annotations

import re
from pathlib import Path
from typing import Any

from . import menus, stats
from .project import Project

PREFIXES = ("screen.", "stat.", "difficulty.")  # (the rows sync() owns)
TEXT_KINDS = ("text", "button", "check", "option")


def collect(project: Project) -> dict[str, tuple[str, str]]:
    """Every key the data implies: {key: (English, note for translators)}."""
    found: dict[str, tuple[str, str]] = {}
    for s in menus.load_all(project):
        screen = s["screen"] if isinstance(s.get("screen"), dict) else {}
        for e in screen.get("elements", []):
            if not isinstance(e, dict) or e.get("kind", "text") not in TEXT_KINDS:
                continue
            text = e.get("text")
            if isinstance(text, str) and text.strip() and e.get("id"):
                kind = "text" if e.get("kind", "text") == "text" else e["kind"]
                found[f"screen.{s['id']}.{e['id']}"] = (
                    text, f"{s['name']} screen, {kind} '{e['id']}'")
    for st in stats.load_all(project):
        if st.get("name"):
            found[f"stat.{st['id']}"] = (st["name"], "A stat's name, on the HUD")
    for level in menus.game_settings(project).get("difficulties", []):
        if isinstance(level, dict) and level.get("id") and level.get("name"):
            found[f"difficulty.{level['id']}"] = (str(level["name"]), "A difficulty level's name")
    return found


def sync(project: Project) -> list[str]:
    """Brings the string table's rows for the data's text up to date (added, changed, and
    removed where their text is gone). Returns the keys changed."""
    wanted = collect(project)
    changed: list[str] = []
    with project.connect() as con:
        have = {k: (e, c) for k, e, c in con.execute(
            "SELECT key, english, context FROM string")}
        for key, (english, note) in wanted.items():
            if have.get(key) != (english, note):
                con.execute(
                    "INSERT INTO string (key, english, context) VALUES (?, ?, ?) "
                    "ON CONFLICT(key) DO UPDATE SET english = excluded.english, "
                    "context = excluded.context", (key, english, note))
                changed.append(key)
        for key in have:
            if key.startswith(PREFIXES) and key not in wanted:
                con.execute("DELETE FROM string WHERE key = ?", (key,))
                changed.append(key)
    for key in changed:
        project.string_changed.emit(key)
    return changed


_NOTIFY = re.compile(r"""\bnotify\s*\(\s*(?<![fF])(["'])(.+?)\1""")
_SET_TEXT = re.compile(r"""\bset_text\s*\(\s*[^,()]+,\s*[^,()]+,\s*(?<![fF])(["'])(.+?)\1""")


def script_problems(scripts: dict[str, Path]) -> list[str]:
    """Text a script shows the player as typed (notify, set_text with a literal): a translation
    can't change it."""
    found = []
    for module, file in sorted(scripts.items()):
        try:
            text = file.read_text("utf-8")
        except (OSError, UnicodeDecodeError):
            continue
        for line_no, line in enumerate(text.splitlines(), 1):
            for pattern in (_NOTIFY, _SET_TEXT):
                for m in pattern.finditer(line):
                    shown = m.group(2) if len(m.group(2)) <= 40 else m.group(2)[:37] + "..."
                    found.append(
                        f"Script '{module}' (line {line_no}) shows \"{shown}\" to the player as "
                        "typed, so a translation can't change it.")
    return found


def table_rows(project: Project) -> list[dict[str, Any]]:
    """The string table, for the Localisation editor and tests: key, english, context."""
    with project.connect() as con:
        return [{"key": k, "english": e, "context": c} for k, e, c in con.execute(
            "SELECT key, english, context FROM string ORDER BY key")]
