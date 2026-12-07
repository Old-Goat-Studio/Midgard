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
