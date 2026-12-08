# SPDX-License-Identifier: Apache-2.0
"""The Localisation panel and the packs it edits (milestone 6.4 step 4)."""
import json
from pathlib import Path

import pytest
from test_scripting import needs_scripting, simulate, write_script

from midgard_editor import engine, localisation, menus
from midgard_editor.cook import cook
from midgard_editor.docks.localisation_panel import LocalisationPanel
from midgard_editor.scene_model import Entity

needs_engine = pytest.mark.skipif(engine.module() is None, reason="needs the engine")


@pytest.fixture
def panel(qtbot, project):
    menus.save_all(project, [{"id": "scr_title", "name": "Title", "screen": {
        "role": "title", "elements": [{"id": "play", "kind": "button", "text": "Play"}]}}])
    p = LocalisationPanel()
    qtbot.addWidget(p)
    p.set_project(project)
    return p


def make(panel, code="fr", name="Français"):
    localisation.new_pack(panel.project, code, name)
    panel.refresh_languages(code)


def row_of(panel, key):
    return next(i for i in range(panel.table.rowCount()) if panel.key_at(i) == key)


def test_a_language_is_started_and_its_texts_listed_as_missing(panel):
    assert panel.language.count() == 0 and "No language yet" in panel.summary.text()
    make(panel)
    assert panel.language.count() == 1 and panel.code() == "fr"
    keys = {panel.key_at(i) for i in range(panel.table.rowCount())}
    assert "screen.scr_title.play" in keys
    assert "Missing" in {panel.table.item(i, 3).text() for i in range(panel.table.rowCount())}
    assert "0 done" in panel.summary.text()
    with pytest.raises(ValueError):
        localisation.new_pack(panel.project, "fr", "Again")
    with pytest.raises(ValueError):
        localisation.new_pack(panel.project, "Not A Code", "x")


def test_typing_a_translation_is_one_undo_step_and_survives_a_reload(panel):
    make(panel)
    i = row_of(panel, "screen.scr_title.play")
    for text in ("J", "Jou", "Jouer"):  # (typing in one cell: one step)
        panel.table.item(i, 2).setText(text)
        i = row_of(panel, "screen.scr_title.play")
    stack = panel.project.undo_stack
    assert localisation.read_entries(panel.project, "fr")["screen.scr_title.play"]["text"] == \
        "Jouer"
    panel.project.undo_stack.undo()
    assert "screen.scr_title.play" not in localisation.read_entries(panel.project, "fr")
    assert stack.canRedo()
    stack.redo()
    panel.reload()
    i = row_of(panel, "screen.scr_title.play")
    assert panel.table.item(i, 2).text() == "Jouer" and panel.table.item(i, 3).text() == "Done"
    panel.table.item(i, 2).setText("")  # (cleared: untranslated again)
    assert "screen.scr_title.play" not in localisation.read_entries(panel.project, "fr")


def test_a_changed_english_needs_review_until_marked_reviewed(panel):
    make(panel)
    key = "screen.scr_title.play"
    panel.table.item(row_of(panel, key), 2).setText("Jouer")
    screens = menus.load_all(panel.project)
    screens[0]["screen"]["elements"][0]["text"] = "Start"
    menus.save_all(panel.project, screens)
    panel.reload()
    i = row_of(panel, key)
    assert panel.table.item(i, 3).text() == "Needs review"
    panel.table.selectRow(i)
    panel.mark_reviewed()
    assert panel.table.item(row_of(panel, key), 3).text() == "Done"
    panel.project.undo_stack.undo()
    assert panel.table.item(row_of(panel, key), 3).text() == "Needs review"


@needs_engine
def test_a_broken_translation_is_flagged_and_filtered(panel):
    make(panel)
    key = "engine.worlds.deleted"
    panel.table.item(row_of(panel, key), 2).setText("{oops")
    panel.table.selectRow(row_of(panel, key))
    assert "The game shows the English" in panel.problem.text()
    panel.table.item(row_of(panel, key), 2).setText("{other} gone")
    assert "doesn't" in localisation.problem_of("Deleted '{name}'.", "{other} gone")
    panel.filter.setCurrentText("Problems")
    assert {panel.key_at(i) for i in range(panel.table.rowCount())} == {key}
    assert any("engine.worlds.deleted" in w and "English shows" in w
               for w in localisation.pack_problems(panel.project))
    panel.table.item(row_of(panel, key), 2).setText("'{name}' supprimé.")
    panel.reload()  # (the filter is applied again when the table is redrawn)
    assert panel.table.rowCount() == 0  # (no longer a problem)


def test_the_filter_and_the_search_narrow_the_table(panel):
    make(panel)
    panel.table.item(row_of(panel, "screen.scr_title.play"), 2).setText("Jouer")
    panel.filter.setCurrentText("Done")
    assert [panel.key_at(i) for i in range(panel.table.rowCount())] == ["screen.scr_title.play"]
    panel.filter.setCurrentText("All")
    panel.search.setText("jouer")
    assert panel.table.rowCount() == 1
    panel.search.setText("saved")
    assert all("saved" in (panel.key_at(i) + panel.table.item(i, 1).text()).lower()
               for i in range(panel.table.rowCount()))


@needs_engine
def test_po_and_csv_round_trip_and_import_is_one_undo_step(panel, tmp_path, monkeypatch):
    from PySide6.QtWidgets import QMessageBox
    said = []
    monkeypatch.setattr(QMessageBox, "warning", lambda *a: said.append(a[2]))
    make(panel)
    key = "screen.scr_title.play"
    panel.table.item(row_of(panel, key), 2).setText("Jouer \"vite\"\nici")
    po = tmp_path / "out.po"
    panel.export_file(str(po))
    text = po.read_text("utf-8")
    assert 'msgctxt "screen.scr_title.play"' in text and "#. Title screen, button 'play'" in text
    assert text.count("msgstr") > 5  # (every text, the untranslated empty)
    assert localisation.parse_po(text)[key]["text"] == "Jouer \"vite\"\nici"
    csv_file = tmp_path / "out.csv"
    panel.export_file(str(csv_file))
    assert localisation.parse_csv(csv_file.read_text("utf-8"))[key]["text"] == \
        "Jouer \"vite\"\nici"
    # Import into a second language: one step, only keys the game has, fuzzy kept.
    make(panel, "de", "Deutsch")
    (tmp_path / "de.po").write_text(
        'msgctxt "screen.scr_title.play"\nmsgid "Play"\nmsgstr "Spielen"\n\n'
        '#, fuzzy\nmsgctxt "engine.saves.saved"\nmsgid "Saved."\nmsgstr "Gespeichert."\n\n'
        'msgctxt "no.such.key"\nmsgid "x"\nmsgstr "y"\n', "utf-8")
    before = panel.project.undo_stack.count()
    assert panel.import_file(str(tmp_path / "de.po")) == 2
    assert panel.project.undo_stack.count() == before + 1
    got = localisation.read_entries(panel.project, "de")
    assert got["screen.scr_title.play"]["text"] == "Spielen"
    assert got["engine.saves.saved"]["review"] is True and "no.such.key" not in got
    panel.project.undo_stack.undo()
    assert localisation.read_entries(panel.project, "de") == {}
    assert panel.import_file(str(tmp_path / "missing.po")) == 0 and said


@needs_engine
def test_the_assistants_drafts_keep_placeholders_and_come_marked_for_review(panel):
    make(panel)

    class Reply:
        def __init__(self, text):
            self.content = [type("B", (), {"text": text})()]

    asked = []

    class Client:
        class messages:  # noqa: N801
            @staticmethod
            def create(**kw):
                asked.append(json.loads(kw["messages"][0]["content"]))
                return Reply('Here: {"screen.scr_title.play": "Jouer", '
                             '"engine.worlds.deleted": "{nom} supprimé", '
                             '"engine.saves.saved": "Sauvegardé."}')

    drafted = localisation.draft(Client, panel.rows, {}, "French", "model", batch=1000)
    assert asked and "screen.scr_title.play" in asked[0]
    assert asked[0]["engine.worlds.deleted"]["english"] == "Deleted '{name}'."
    assert drafted["screen.scr_title.play"] == {"text": "Jouer", "english": "Play",
                                                "review": True}
    assert drafted["engine.saves.saved"]["review"] is True
    if engine.module() is not None:
        assert "engine.worlds.deleted" not in drafted  # ({nom}: not in the English)
    panel.apply_draft(drafted)
    i = row_of(panel, "screen.scr_title.play")
    assert panel.table.item(i, 3).text() == "Needs review"
    panel.project.undo_stack.undo()
    assert localisation.read_entries(panel.project, "fr") == {}


def test_deleting_a_language_removes_its_folder(panel):
    make(panel)
    localisation.delete_pack(panel.project, "fr")
    panel.refresh_languages()
    assert panel.language.count() == 0


@needs_scripting
def test_a_pack_the_editor_wrote_is_read_by_the_engine(project, tmp_path):
    menus.save_all(project, [])
    localisation.new_pack(project, "fr", "Français")
    entries = {"engine.saves.saved": {"text": "Sauvegardé.", "english": "Saved.",
                                      "review": False},
               "engine.worlds.deleted": {"text": "« {name} » supprimé.",
                                         "english": "Deleted '{name}'.", "review": True}}
    localisation.write_entries(project, "fr", entries)
    assert localisation.read_entries(project, "fr") == entries
    write_script(project, "speaker", '''
import midgard

def on_start(entity):
    midgard.set_language("fr")
    print("FR", midgard.text("engine.saves.saved") == "Sauvegard\\u00e9.",
          midgard.text("engine.worlds.deleted", name="X") == "\\u00ab X \\u00bb supprim\\u00e9.")
''')
    project.put_entity(Entity(project.next_entity_id(), "Speaker", None, {
        "transform": {}, "script": {"module": "speaker"}}))
    package = cook(project, tmp_path / "pkg").out_dir
    _scene, run = simulate(package, 4, "--world", str(tmp_path / "world"))
    assert run.returncode == 0, run.stderr
    assert "FR True True" in run.stdout


@needs_engine
def test_the_cook_carries_the_packs_and_the_translators_kit(project, tmp_path):
    menus.save_all(project, [{"id": "scr_title", "name": "Title", "screen": {
        "role": "title", "elements": [{"id": "play", "kind": "button", "text": "Play"}]}}])
    localisation.new_pack(project, "fr", "Français")
    localisation.write_entries(project, "fr", {
        "screen.scr_title.play": {"text": "Jouer", "english": "Play", "review": False}})
    (project.root / "languages" / "fr" / "font.ttf").write_bytes(b"not a font")
    result = cook(project, tmp_path / "pkg")
    pkg = result.out_dir
    assert (pkg / "languages" / "fr" / "pack.json").is_file()
    assert (pkg / "languages" / "fr" / "font.ttf").is_file()
    assert "Jouer" in (pkg / "languages" / "fr" / "strings.po").read_text("utf-8")
    kit = pkg / "translations"
    po = (kit / "strings.po").read_text("utf-8")
    assert 'msgctxt "screen.scr_title.play"' in po and 'msgctxt "engine.saves.saved"' in po
    assert "Jouer" not in po  # (the kit is the English, to translate)
    assert "key,english,translation,note,review" in (kit / "strings.csv").read_text("utf-8")
    assert "placeholder" in (kit / "README.md").read_text("utf-8")
    # A pack removed from the project goes from the package at the next cook.
    localisation.delete_pack(project, "fr")
    cook(project, tmp_path / "pkg")
    assert not (pkg / "languages" / "fr").exists()


@needs_engine
def test_a_packs_font_is_checked_for_the_characters_its_text_needs(panel, tmp_path):
    make(panel, "ja", "日本語")
    entries = {"engine.saves.saved": {"text": "保存しました", "english": "Saved.", "review": False}}
    localisation.write_entries(panel.project, "ja", entries)
    # The default font can't draw it: the pack is told to bring its own.
    why = localisation.font_problem(panel.project, "ja", entries)
    assert "The game's font can't draw 5 of its characters" in why and "font" in why
    panel.refresh_languages("ja")
    assert "can't draw 5" in panel.font_note.text()
    assert any("can't draw 5" in w for w in localisation.pack_problems(panel.project))
    # A font named in pack.json that isn't there.
    folder = panel.project.root / "languages" / "ja"
    meta = json.loads((folder / "pack.json").read_text("utf-8"))
    (folder / "pack.json").write_text(json.dumps({**meta, "font": "ja.otf"}), "utf-8")
    assert "isn't in the language's folder" in localisation.font_problem(
        panel.project, "ja", entries)
    # Right to left: refused, said.
    localisation.new_pack(panel.project, "ar", "العربية")
    assert "right to left" in localisation.font_problem(panel.project, "ar", {})
    assert localisation.font_problem(panel.project, "fr", {}) == ""


def test_a_packs_font_is_what_the_game_draws_the_language_in(project, tmp_path):
    import shutil
    import subprocess

    from PIL import Image, ImageChops

    from midgard_editor.about import runtime_candidates
    if not runtime_candidates():
        pytest.skip("engine not built here")
    menus.save_all(project, [{"id": "scr_title", "name": "Title", "screen": {
        "role": "title", "modal": False, "background": [0.1, 0.1, 0.3, 1.0],
        "elements": [{"id": "play", "kind": "button", "text": "Play game",
                      "anchor": "center", "w": 200, "h": 60,
                      "action": {"do": "close"}}]}}])
    localisation.new_pack(project, "xx", "Same words")
    # The same words, in another font: only the typeface can differ.
    localisation.write_entries(project, "xx", {
        "screen.scr_title.play": {"text": "Play game", "english": "Play game", "review": False}})
    folder = project.root / "languages" / "xx"
    shutil.copy(Path(__file__).parents[2] / "engine" / "ui" / "fonts" / "OpenDyslexic3-Regular.ttf",
                folder / "f.ttf")
    (folder / "pack.json").write_text(json.dumps({"code": "xx", "name": "Same words",
                                                  "font": "f.ttf"}), "utf-8")
    package = cook(project, tmp_path / "pkg").out_dir
    pictures = {}
    for name, extra in (("en", ["--show-hud"]), ("xx", ["--show-hud", "--language", "xx"])):
        out = tmp_path / f"{name}.png"
        run = subprocess.run([str(runtime_candidates()[0]), "--package", str(package),
                              "--size", "480x270", "--screenshot", str(out), *extra],
                             capture_output=True, text=True, timeout=120)
        assert run.returncode == 0, run.stderr
        assert "language:" not in run.stderr
        pictures[name] = Image.open(out).convert("RGB")
    assert ImageChops.difference(pictures["en"], pictures["xx"]).getbbox() is not None
