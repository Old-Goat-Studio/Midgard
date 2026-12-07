# SPDX-License-Identifier: Apache-2.0
"""The Project Page's New World options and Difficulty levels (milestone 6.2 step 3): kept in
the game settings with undo, and seen by scripts (midgard.difficulty, midgard.worlds.new_world)."""
import pytest
from test_scripting import needs_scripting, simulate, write_script

from midgard_editor import menus
from midgard_editor.cook import cook
from midgard_editor.docks import difficulty_editor as de
from midgard_editor.docks.project_page import ProjectPage
from midgard_editor.scene_model import Entity


@pytest.fixture
def page(qtbot, project):
    p = ProjectPage()
    qtbot.addWidget(p)
    p.set_project(project)
    return p


def test_a_new_project_has_no_levels_and_new_world_allows_all(page, project):
    settings = menus.game_settings(project)
    assert "difficulties" not in settings and "new_world" not in settings
    assert page.difficulty.table.isHidden()
    assert not page.difficulty.empty.isHidden()
    assert page.new_world.seed.isChecked()
    assert not any(b.isChecked() for b in page.new_world.shapes.values())


def test_the_standard_levels_then_edits_each_one_undo_step(page, project):
    d = page.difficulty
    d.add_standard()
    settings = menus.game_settings(project)
    assert [lv["id"] for lv in settings["difficulties"]] == ["easy", "normal", "hard"]
    assert settings["difficulty"] == "normal"
    assert d.table.rowCount() == 3 and d.default.currentData() == "normal"
    # Hard takes double damage (typed into its cell).
    d.table.item(2, 1).setText("2")
    hard = menus.game_settings(project)["difficulties"][2]
    assert hard["damage_taken"] == 2.0
    # Not a number: as it was.
    d.table.item(2, 1).setText("lots")
    assert menus.game_settings(project)["difficulties"][2]["damage_taken"] == 2.0
    assert d.table.item(2, 1).text() == "2"
    # A number of your own: every level has it; then set for Easy.
    d.add_number("loot")
    assert all(lv["values"]["loot"] == 1.0 for lv in menus.game_settings(project)["difficulties"])
    d.table.item(0, 4).setText("3")
    assert menus.game_settings(project)["difficulties"][0]["values"] == {"loot": 3.0}
    # Renamed; the default chosen; a level added and removed.
    d.table.item(1, 0).setText("Medium")
    assert menus.game_settings(project)["difficulties"][1]["name"] == "Medium"
    d.default.setCurrentIndex(2)
    d._default_chosen(2)
    assert menus.game_settings(project)["difficulty"] == "hard"
    d.add_level()
    assert menus.game_settings(project)["difficulties"][3]["id"] == "new_level"
    assert menus.game_settings(project)["difficulties"][3]["values"] == {"loot": 0.0}
    d.table.setCurrentCell(3, 0)
    d.remove_level()
    assert len(menus.game_settings(project)["difficulties"]) == 3
    # Undo steps back through each.
    stack = project.undo_stack
    stack.undo()
    assert len(menus.game_settings(project)["difficulties"]) == 4
    while stack.canUndo():
        stack.undo()
    assert "difficulties" not in menus.game_settings(project)
    assert not d.table.isVisible()


def test_removing_the_default_level_falls_back_to_the_first(project):
    settings = de.with_levels({}, [{"id": "a", "name": "A", "values": {}},
                                   {"id": "b", "name": "B", "values": {}}], "b")
    assert settings["difficulty"] == "b"
    assert "difficulty" not in de.with_levels(settings, settings["difficulties"][:1])
    assert de.new_id("Very Hard!", {"very_hard"}) == "very_hard_2"


def test_new_world_options(page, project):
    nw = page.new_world
    nw.shapes["sphere_outside"].setChecked(True)
    assert menus.game_settings(project)["new_world"] == {"shapes": ["sphere_outside"]}
    nw.size_min.setValue(9000)
    nw.size_max.setValue(2000)
    nw._changed()  # (as editing finishes)
    assert menus.game_settings(project)["new_world"]["size_min"] == 2000  # (put in order)
    assert menus.game_settings(project)["new_world"]["size_max"] == 9000
    nw.seed.setChecked(False)
    assert menus.game_settings(project)["new_world"]["seed"] is False
    while project.undo_stack.canUndo():
        project.undo_stack.undo()
    assert "new_world" not in menus.game_settings(project)
    assert nw.seed.isChecked()


@needs_scripting
def test_scripts_see_the_difficulty_and_damage_follows_it(project, tmp_path):
    settings = menus.game_settings(project)
    settings["difficulties"] = [{"id": "hard", "name": "Hard", "damage_taken": 2,
                                 "values": {"loot": 0.5}}]
    settings["new_world"] = {"shapes": ["sphere_outside"], "seed": False}
    menus.save_game_settings(project, settings)
    write_script(project, "probe", '''
import midgard

def on_start(entity):
    d = midgard.difficulty
    midgard.stats.set("Health", 100)
    left = midgard.stats.damage("Health", 10)
    print("DIFF", d.id, d.name, d.damage_taken, d.value("loot"), d.value("gold", 7),
          len(midgard.difficulty.levels()), left, midgard.worlds.new_world["shapes"],
          midgard.worlds.new_world["seed"])
''')
    project.put_entity(Entity(project.next_entity_id(), "Probe", None, {
        "transform": {}, "script": {"module": "probe"}}))
    package = cook(project, tmp_path / "pkg").out_dir
    _scene, run = simulate(package, 2)
    assert run.returncode == 0, run.stderr
    line = next(x for x in run.stdout.splitlines() if x.startswith("DIFF"))
    assert line == "DIFF hard Hard 2.0 0.5 7.0 1 80.0 ['sphere_outside'] False"
