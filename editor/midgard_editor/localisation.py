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

import csv
import io
import json
import re
import shutil
from pathlib import Path
from typing import Any

from PySide6.QtGui import QUndoCommand

from . import menus, stats
from .project import Project

PREFIXES = ("screen.", "stat.", "difficulty.", "action.", "touch.")  # (the rows sync() owns)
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
    from . import input_actions
    for a in input_actions.load_all(project):
        if a.get("name"):
            found[f"action.{a['id']}"] = (a["name"], "A control's name, in a prompt (Press Jump)"
                                          " when it has no key")
    for b in input_actions.touch_layout(project):
        if b.get("id") and b.get("label"):
            found[f"touch.{b['id']}"] = (str(b["label"]), "A touch button's label")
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
    if changed:  # (one signal for the lot: many would redraw the start page for each)
        project.string_changed.emit(changed[0] if len(changed) == 1 else "")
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


# ---- language packs in the project (milestone 6.4 step 4) ------------------------------------
# A pack is languages/<code>/pack.json + strings.po (see engine/core/include/midgard/
# language_pack.h). The Localisation panel edits them; each entry keeps the English it was
# translated from (the PO's msgid), so a changed English shows as needing review.

CODE = re.compile(r"^[a-z]{2,3}(-[A-Za-z0-9]{2,8})?$")
STATUSES = ("missing", "review", "done")


def languages_dir(project: Project) -> Path:
    return Path(project.root) / "languages"


def engine_rows() -> list[dict[str, str]]:
    from . import engine
    module = engine.module()
    return [dict(r, group="engine") for r in module.engine_strings()] if module else []


def rows(project: Project) -> list[dict[str, str]]:
    """Everything that can be translated: {key, english, note, group}, the project's text and
    then the engine's. (Run sync() first so the project's keys are in its table.)"""
    out = [{"key": r["key"], "english": r["english"], "note": r["context"],
            "group": r["key"].split(".", 1)[0]} for r in table_rows(project)]
    return out + engine_rows()


def list_packs(project: Project) -> list[dict[str, str]]:
    found = []
    for meta in sorted(languages_dir(project).glob("*/pack.json")):
        try:
            data = json.loads(meta.read_text("utf-8"))
        except (OSError, ValueError):
            continue
        if isinstance(data, dict) and data.get("code"):
            found.append({"code": str(data["code"]), "name": str(data.get("name", data["code"])),
                          "folder": str(meta.parent)})
    return found


def _folder(project: Project, code: str) -> Path:
    for p in list_packs(project):
        if p["code"] == code:
            return Path(p["folder"])
    return languages_dir(project) / code


def new_pack(project: Project, code: str, name: str) -> None:
    if not CODE.match(code):
        raise ValueError(f"'{code}' is not a language code (fr, de, pt-BR).")
    if any(p["code"] == code for p in list_packs(project)):
        raise ValueError(f"The project already has a '{code}' language.")
    folder = languages_dir(project) / code
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "pack.json").write_text(
        json.dumps({"code": code, "name": name or code}, ensure_ascii=False, indent=2) + "\n",
        "utf-8")
    write_entries(project, code, {})


def delete_pack(project: Project, code: str) -> None:
    shutil.rmtree(_folder(project, code), ignore_errors=True)


def _po_escape(text: str) -> str:
    return (text.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
            .replace("\t", "\\t"))


def _po_unescape(text: str) -> str:
    out, i = [], 0
    while i < len(text):
        if text[i] == "\\" and i + 1 < len(text):
            out.append({"n": "\n", "t": "\t", "r": "\r"}.get(text[i + 1], text[i + 1]))
            i += 2
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


Entry = dict  # {"text": str, "english": str (what it was translated from), "review": bool}


def parse_po(text: str) -> dict[str, Entry]:
    """PO text as {key: entry}; msgctxt is the key, msgid the English, "#, fuzzy" needs review."""
    out: dict[str, Entry] = {}
    ctx = mid = mstr = None
    fuzzy = False
    field = None

    def flush():
        nonlocal ctx, mid, mstr, fuzzy, field
        if ctx and mstr:
            out[ctx] = {"text": mstr, "english": mid or "", "review": fuzzy}
        ctx = mid = mstr = field = None
        fuzzy = False

    for line in text.lstrip("\ufeff").splitlines():
        line = line.strip()
        if not line:
            flush()
        elif line.startswith("#,"):
            fuzzy = fuzzy or "fuzzy" in line
        elif line.startswith("#"):
            continue
        elif line.startswith("msgctxt"):
            if mstr:
                flush()
            ctx, field = _po_unescape(line[7:].strip()[1:-1]), "ctx"
        elif line.startswith("msgid"):
            mid, field = _po_unescape(line[5:].strip()[1:-1]), "id"
        elif line.startswith("msgstr"):
            mstr, field = _po_unescape(line[6:].strip()[1:-1]), "str"
        elif line.startswith('"') and field:
            piece = _po_unescape(line[1:-1])
            if field == "ctx":
                ctx += piece
            elif field == "id":
                mid += piece
            else:
                mstr += piece
    flush()
    return out


def parse_csv(text: str) -> dict[str, Entry]:
    """A CSV with `key` and `translation` columns (and optionally `english`, `review`)."""
    reader = csv.DictReader(io.StringIO(text.lstrip("\ufeff"), newline=""))
    names = reader.fieldnames or []
    if "key" not in names or not ({"translation", "text"} & set(names)):
        raise ValueError("The CSV needs 'key' and 'translation' columns.")
    out: dict[str, Entry] = {}
    for r in reader:
        t = r.get("translation") or r.get("text") or ""
        if r.get("key") and t:
            out[r["key"]] = {"text": t, "english": r.get("english") or "",
                             "review": (r.get("review") or "").lower() in ("1", "yes", "true")}
    return out


def read_entries(project: Project, code: str) -> dict[str, Entry]:
    file = _folder(project, code) / "strings.po"
    if not file.is_file():
        csv_file = file.with_name("strings.csv")
        return parse_csv(csv_file.read_text("utf-8")) if csv_file.is_file() else {}
    return parse_po(file.read_text("utf-8"))


def write_entries(project: Project, code: str, entries: dict[str, Entry]) -> None:
    folder = _folder(project, code)
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "strings.po").write_text(
        po_text(code, [], entries, only_translated=True), "utf-8", newline="\n")
    if (folder / "strings.csv").exists():  # (the PO is the one the editor writes)
        (folder / "strings.csv").unlink()


def po_text(code: str, all_rows: list[dict[str, str]], entries: dict[str, Entry],
            only_translated: bool = False) -> str:
    """A PO file: the rows (every key, the untranslated with an empty msgstr) or, with
    only_translated, just the entries. Notes come as #. comments."""
    parts = ['msgid ""\nmsgstr ""\n"Content-Type: text/plain; charset=UTF-8\\n"\n'
             f'"Language: {code}\\n"\n']
    notes = {r["key"]: r for r in all_rows}
    keys = sorted(entries) if only_translated else [r["key"] for r in all_rows]
    for key in keys:
        e = entries.get(key)
        row = notes.get(key)
        lines = []
        if row and row.get("note"):
            lines.append("#. " + row["note"].replace("\n", " "))
        if e and e.get("review"):
            lines.append("#, fuzzy")
        english = row["english"] if row else (e or {}).get("english", "")
        lines += [f'msgctxt "{_po_escape(key)}"', f'msgid "{_po_escape(english)}"',
                  f'msgstr "{_po_escape(e["text"]) if e else ""}"']
        parts.append("\n".join(lines) + "\n")
    return "\n".join(parts)


def csv_text(all_rows: list[dict[str, str]], entries: dict[str, Entry]) -> str:
    out = io.StringIO(newline="")
    w = csv.writer(out, lineterminator="\r\n")
    w.writerow(["key", "english", "translation", "note", "review"])
    for r in all_rows:
        e = entries.get(r["key"])
        w.writerow([r["key"], r["english"], e["text"] if e else "", r.get("note", ""),
                    "yes" if e and e.get("review") else ""])
    return out.getvalue()


def problem_of(english: str, text: str) -> str:
    """What's wrong with a translation (unreadable, or it uses a {name} the English doesn't),
    or ""."""
    from . import engine
    module = engine.module()
    if module is None or not text:
        return ""
    if why := module.check_message(text):
        return why
    extra = set(module.message_placeholders(text)) - set(module.message_placeholders(english))
    return f"uses {{{sorted(extra)[0]}}}, which the English doesn't" if extra else ""


def status_of(row: dict[str, str], entry: Entry | None) -> str:
    """missing, review (marked, or the English changed since), or done."""
    if not entry or not entry.get("text"):
        return "missing"
    if entry.get("review") or (entry.get("english") and entry["english"] != row["english"]):
        return "review"
    return "done"


def counts(all_rows: list[dict[str, str]], entries: dict[str, Entry]) -> dict[str, int]:
    found = dict.fromkeys(STATUSES, 0)
    for r in all_rows:
        found[status_of(r, entries.get(r["key"]))] += 1
    return found


RTL_LANGUAGES = ("ar", "he", "iw", "fa", "ur", "yi", "ps", "sd", "dv", "ku", "ckb")


def pack_meta(project: Project, code: str) -> dict:
    try:
        return json.loads((_folder(project, code) / "pack.json").read_text("utf-8"))
    except (OSError, ValueError):
        return {}


def font_problem(project: Project, code: str, entries: dict[str, Entry]) -> str:
    """What a pack's text can't be drawn in: the pack's own font (pack.json "font", a file in its
    folder) or the game's default font: the characters it lacks, or a font file that is missing.
    Right-to-left languages are said not to work yet. "" if all is well."""
    from . import engine
    meta = pack_meta(project, code)
    base = code.split("-")[0].lower()
    if meta.get("rtl") or base in RTL_LANGUAGES:
        return ("It is written right to left, which the game doesn't lay out yet: the game "
                "won't use this language.")
    module = engine.module()
    font = str(meta.get("font", ""))
    path = ""
    if font:
        file = _folder(project, code) / font
        if not file.is_file():
            return f"pack.json names the font '{font}', which isn't in the language's folder."
        path = str(file)
    if module is None or not entries:
        return ""
    lacking = module.missing_glyphs(path, "\n".join(e["text"] for e in entries.values()))
    if not lacking:
        return ""
    shown = lacking if len(lacking) <= 12 else lacking[:12] + "…"
    who = "The pack's font" if font else "The game's font"
    tail = "" if font else (" Give the pack a font that has them: a .ttf or .otf file in its "
                            "folder, named as 'font' in pack.json.")
    return f"{who} can't draw {len(lacking)} of its characters ({shown}).{tail}"


def pack_problems(project: Project) -> list[str]:
    """For the cook: what a pack lacks or gets wrong."""
    found = []
    everything = rows(project)
    known = {r["key"]: r for r in everything}
    for pack in list_packs(project):
        entries = read_entries(project, pack["code"])
        c = counts(everything, entries)
        if c["missing"]:
            found.append(f"Language {pack['name']}: {c['missing']} texts have no translation "
                         "yet (the English shows).")
        if c["review"]:
            found.append(f"Language {pack['name']}: {c['review']} translations need review.")
        if why := font_problem(project, pack["code"], entries):
            found.append(f"Language {pack['name']}: {why}")
        for key, e in entries.items():
            if key not in known:
                found.append(f"Language {pack['name']}: '{key}' is not a text in the game.")
            elif why := problem_of(known[key]["english"], e["text"]):
                found.append(f"Language {pack['name']}: '{key}' {why}; the English shows.")
    return found


class SetTranslationsCommand(QUndoCommand):
    """Changes to a language's translations, before and after: {key: (old entry or None, new
    entry or None)}. Typing in one cell merges into one step."""

    ID = 0x10CA

    def __init__(self, project: Project, code: str, changes: dict[str, tuple], label: str,
                 merge_key: str = ""):
        super().__init__(label)
        self.project, self.code = project, code
        self.changes = {k: (dict(o) if o else None, dict(n) if n else None)
                        for k, (o, n) in changes.items()}
        self.merge_key = merge_key

    def id(self) -> int:
        return self.ID

    def mergeWith(self, other: QUndoCommand) -> bool:
        if not isinstance(other, SetTranslationsCommand) or not self.merge_key or \
                other.merge_key != self.merge_key or other.code != self.code:
            return False
        for key, (_old, new) in other.changes.items():
            self.changes[key] = (self.changes[key][0], new)
        return True

    def _apply(self, which: int) -> None:
        entries = read_entries(self.project, self.code)
        for key, pair in self.changes.items():
            if pair[which]:
                entries[key] = dict(pair[which])
            else:
                entries.pop(key, None)
        write_entries(self.project, self.code, entries)
        # (one signal for the lot: a single key's, or "" for several)
        self.project.string_changed.emit(next(iter(self.changes)) if len(self.changes) == 1
                                         else "")

    def redo(self) -> None:
        self._apply(1)

    def undo(self) -> None:
        self._apply(0)


def draft(client, all_rows: list[dict[str, str]], entries: dict[str, Entry], language: str,
          model: str, batch: int = 40, only: list[str] | None = None,
          cancelled=lambda: False) -> dict[str, Entry]:
    """The assistant's draft translations of the texts that have none (or `only`): entries
    marked for review. Each message keeps its {placeholders}; one that doesn't is dropped."""
    wanted = [r for r in all_rows
              if (r["key"] in only if only is not None else r["key"] not in entries)]
    found: dict[str, Entry] = {}
    system = (f"You translate the texts of a video game into {language}. Reply with only a JSON "
              "object mapping each key to its translation. Keep every {placeholder} exactly as "
              "written, and keep the ICU plural and select syntax ({n, plural, one {...} other "
              "{...}}) working: translate only the words inside the braces' choices, add the "
              "plural categories the language needs, and always keep 'other'. The note says "
              "where a text appears.")
    for i in range(0, len(wanted), batch):
        if cancelled():
            break
        chunk = wanted[i:i + batch]
        asked = {r["key"]: {"english": r["english"], "note": r.get("note", "")} for r in chunk}
        reply = client.messages.create(
            model=model, max_tokens=8000, system=system,
            messages=[{"role": "user", "content": json.dumps(asked, ensure_ascii=False)}])
        text = "".join(getattr(b, "text", "") for b in reply.content)
        start, end = text.find("{"), text.rfind("}")
        try:
            given = json.loads(text[start:end + 1])
        except ValueError:
            continue
        by_key = {r["key"]: r for r in chunk}
        for key, translated in given.items():
            row = by_key.get(key)
            if row and isinstance(translated, str) and translated.strip() and \
                    not problem_of(row["english"], translated):
                found[key] = {"text": translated, "english": row["english"], "review": True}
    return found


KIT_README = """\
# Translating this game

`strings.po` (gettext) and `strings.csv` hold every text the player reads, with its English and a
note on where it appears. Fill in the translation (`msgstr`, or the `translation` column), keep
every {placeholder} as it is, and keep the `{n, plural, one {...} other {...}}` forms working
(translate only the words inside; add the plural categories your language needs; always keep
`other`).

To use a translation, put these in a folder named for the language code, in the game's user data
`languages/` folder (the game's Language screen lists it):

    languages/<code>/pack.json     {"code": "fr", "name": "Fran\u00e7ais"}
    languages/<code>/strings.po    (or strings.csv)

A text you leave out shows in English. The game's Language screen has Export Strings, which
writes the same files with your language's translations filled in, to update a pack when the
game changes.
"""


def cook_languages(project: Project, out: Path) -> None:
    """The project's language packs into the package (languages/<code>/), and the translator's
    kit (translations/: every text, untranslated, as PO and CSV, and a README)."""
    dest = out / "languages"
    if dest.is_dir():
        shutil.rmtree(dest)
    for pack in list_packs(project):
        shutil.copytree(pack["folder"], dest / pack["code"])
    kit = out / "translations"
    all_rows = rows(project)
    if not all_rows:
        return
    kit.mkdir(parents=True, exist_ok=True)
    (kit / "strings.po").write_text(po_text("", all_rows, {}), "utf-8", newline="\n")
    (kit / "strings.csv").write_text(csv_text(all_rows, {}), "utf-8", newline="")
    (kit / "README.md").write_text(KIT_README, "utf-8", newline="\n")
