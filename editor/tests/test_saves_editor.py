# SPDX-License-Identifier: Apache-2.0
"""The Project Page's Saves options (milestone 6.3 step 4): kept in the game settings with undo,
only what differs from the default."""
import pytest

from midgard_editor import menus
from midgard_editor.docks import saves_editor as se
from midgard_editor.docks.project_page import ProjectPage


@pytest.fixture
def page(qtbot, project):
    p = ProjectPage()
    qtbot.addWidget(p)
    p.set_project(project)
    return p


def test_the_defaults_are_the_games_and_nothing_is_written(page, project):
    assert "saves" not in menus.game_settings(project)
    s = page.saves
    assert s.room_change.isChecked() and s.on_quit.isChecked() and s.quicksave.isChecked()
    assert s.thumbnails.isChecked()
    assert (s.minutes.value(), s.keep.value(), s.manual.value()) == (5, 3, 10)


def test_a_change_keeps_only_what_differs_with_undo(page, project):
    s = page.saves
    s.minutes.setValue(0)
    s.minutes.editingFinished.emit()
    s.thumbnails.setChecked(False)
    assert menus.game_settings(project)["saves"] == {"autosave_minutes": 0, "thumbnails": False}
    s.thumbnails.setChecked(True)
    assert menus.game_settings(project)["saves"] == {"autosave_minutes": 0}
    s.manual.setValue(3)
    s.manual.editingFinished.emit()
    assert menus.game_settings(project)["saves"]["manual_slots"] == 3
    project.undo_stack.undo()
    assert menus.game_settings(project)["saves"] == {"autosave_minutes": 0}
    assert s.manual.value() == 10
    while project.undo_stack.canUndo():
        project.undo_stack.undo()
    assert "saves" not in menus.game_settings(project)
    assert s.minutes.value() == 5


def test_values_are_clamped_as_the_game_does():
    got = se.saves({"saves": {"keep_autosaves": 99, "manual_slots": -4, "autosave_minutes": "x",
                              "quicksave": 1}})
    assert got["keep_autosaves"] == 20 and got["manual_slots"] == 0
    assert got["autosave_minutes"] == 5 and got["quicksave"] is True
    assert se.with_saves({"a": 1}, se.DEFAULTS) == {"a": 1}


def test_migration_steps_are_edited_in_a_table_one_undo_step_each(page, project):
    s = page.saves
    s.format.setValue(3)
    s.format.editingFinished.emit()
    assert menus.game_settings(project)["saves"] == {"format": 3}
    s.add_step.click()  # from 2 (the format below), a blank rename
    assert s.steps.rowCount() == 1
    assert menus.game_settings(project)["saves"]["migrations"] == [
        {"from": 2, "steps": [{"do": "rename", "name": "", "to": ""}]}]
    s.steps.item(0, 2).setText("gold")
    s.steps.item(0, 3).setText("coins")
    s.steps.item(0, 0).setText("1")
    assert menus.game_settings(project)["saves"]["migrations"] == [
        {"from": 1, "steps": [{"do": "rename", "name": "gold", "to": "coins"}]}]
    combo = s.steps.cellWidget(0, 1)
    combo.setCurrentIndex(combo.findData("default"))
    s.steps.item(0, 3).setText('{"a": 1}')
    step = menus.game_settings(project)["saves"]["migrations"][0]["steps"][0]
    assert step == {"do": "default", "name": "gold", "value": {"a": 1}}
    s.steps.selectRow(0)
    s.remove_step.click()
    assert "migrations" not in menus.game_settings(project)["saves"]
    project.undo_stack.undo()
    assert s.steps.rowCount() == 1


def test_the_cook_says_what_the_saves_settings_get_wrong(project):
    def said(saves):
        menus.save_game_settings(project, {"saves": saves})
        return se.problems(project)
    assert said({}) == []
    assert any("nothing saves" in p for p in said({
        "autosave_room_change": False, "autosave_quit": False, "autosave_minutes": 0,
        "quicksave": False, "manual_slots": 0}))
    # A format without a way forward from the oldest.
    got = said({"format": 3, "migrations": [{"from": 2, "steps": []}]})
    assert got == ["Saves: a save of format 1 can't be brought forward: no migration from 1 "
                   "to 2. (Raise 'Oldest format' if the game no longer loads them.)"]
    assert said({"format": 3, "oldest": 2, "migrations": [{"from": 2, "steps": []}]}) == []
    assert any("never runs" in p for p in said({"format": 2, "migrations": [
        {"from": 1, "steps": []}, {"from": 5, "steps": []}]}))
    got = said({"format": 2, "migrations": [{"from": 1, "steps": [
        {"do": "rename", "name": "a"}, {"do": "drop"}, {"do": "default", "name": "x"},
        {"do": "script"}, {"do": "rename", "name": "a/", "to": "b"}, {"do": "fly"}]}]})
    assert len(got) == 6
    assert any("migrations.py" in p for p in got)
    (project.root / "scripts").mkdir(exist_ok=True)
    (project.root / "scripts" / "migrations.py").write_text("def migrate(s, f): pass\n")
    assert not any("migrations.py" in p for p in said({"format": 2, "migrations": [
        {"from": 1, "steps": [{"do": "script"}]}]}))


def test_the_migrations_the_game_reads_are_the_ones_the_editor_wrote(project):
    menus.save_game_settings(project, se.with_saves({}, dict(se.DEFAULTS, format=2), [
        {"from": 1, "steps": [{"do": "drop", "name": "x"}]}]))
    assert menus.game_settings(project)["saves"] == {
        "format": 2, "migrations": [{"from": 1, "steps": [{"do": "drop", "name": "x"}]}]}
    # Changing another option keeps them.
    page_settings = se.with_saves(menus.game_settings(project), dict(se.saves(
        menus.game_settings(project)), thumbnails=False))
    assert page_settings["saves"]["migrations"] == [
        {"from": 1, "steps": [{"do": "drop", "name": "x"}]}]


def test_steps_on_a_characters_data_are_sound_and_the_cook_has_nothing_to_say(project):
    settings = menus.game_settings(project)
    settings["saves"] = {"format": 2, "migrations": [{"from": 1, "steps": [
        {"do": "rename", "name": "character/stats/hp", "to": "character/stats/health"},
        {"do": "drop", "name": "character/stats/old"},
        {"do": "default", "name": "character/look", "value": {"hat": {"size": 3}}}]}]}
    menus.save_game_settings(project, settings)
    assert se.problems(project) == []
