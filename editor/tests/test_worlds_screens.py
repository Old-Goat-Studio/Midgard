# SPDX-License-Identifier: Apache-2.0
"""The Worlds, New World and Characters screens (milestone 6.2 step 4): Menu editor templates the
title's Play leads to, their parts' settings, and the game filling them and doing their
buttons."""
import pytest
from test_scripting import needs_scripting, scripting_runtime, write_script

from midgard_editor import menus
from midgard_editor.cook import cook
from midgard_editor.docks.menu_editor import MenuEditor
from midgard_editor.scene_model import Entity


@pytest.fixture
def editor(qtbot, project):
    e = MenuEditor()
    qtbot.addWidget(e)
    e.set_project(project)
    e.resize(1200, 700)
    return e


def by_role(project) -> dict[str, dict]:
    return {s["screen"].get("role", ""): s for s in menus.load_all(project)}


def test_the_title_leads_to_worlds_new_world_and_characters(project):
    menus.save_all(project, menus.from_template(project, "title"))
    roles = by_role(project)
    assert {"title", "worlds", "new_world", "characters"} <= set(roles)
    action = {e["id"]: e.get("action") for e in roles["title"]["screen"]["elements"]}
    assert action["play"] == {"do": "open", "screen": roles["worlds"]["id"]}
    worlds = {e["id"]: e for e in roles["worlds"]["screen"]["elements"]}
    assert worlds["new"]["action"] == {"do": "open", "screen": roles["new_world"]["id"]}
    assert worlds["characters"]["action"] == {"do": "open", "screen": roles["characters"]["id"]}
    assert worlds["list"]["binds"] == "worlds:list"
    assert menus.problems(project) == []
    # A second Worlds screen is a spare (one screen per role).
    menus.save_all(project, menus.from_template(project, "worlds"))
    assert sum(s["screen"].get("role") == "worlds" for s in menus.load_all(project)) == 1


def test_wrong_parts_are_found(project):
    screen = {"role": "worlds", "elements": [
        {"id": "a", "kind": "slider", "binds": "worlds:list"},
        {"id": "b", "kind": "field", "lines": 50},
        {"id": "c", "kind": "button", "action": {"do": "fly_world"}}]}
    found = menus.problems_of(screen)
    assert any("can't be tied to 'worlds:list'" in p for p in found)
    assert any("'lines' isn't a number from 1 to 20" in p for p in found)
    assert any("unknown action 'fly_world'" in p for p in found)


def test_the_menu_editor_offers_the_new_parts(editor, project):
    sid = editor.new_from_template("worlds")
    assert by_role(project)["worlds"]["id"] == sid
    editor.choose_screen(sid)
    editor.choose_element("name")
    assert editor.form.isRowVisible(editor.lines)
    assert editor.lines.value() == 1
    assert editor.editable.isChecked()  # (a world's field: typed in)
    editor.choose_element("list")
    offered = [editor.binds.itemData(i) for i in range(editor.binds.count())]
    assert {"worlds:list", "characters:list", "world:shapes", "world:difficulties"} <= \
        set(offered)
    editor.choose_element("said")
    assert editor.form.isRowVisible(editor.binds)
    # A plain field becomes a text box of a few lines.
    editor.choose_element("name")
    editor.lines.setValue(4)
    name = next(e for e in menus.load(project, sid)["screen"]["elements"] if e["id"] == "name")
    assert name["lines"] == 4


@needs_scripting
def test_the_game_fills_worlds_and_plays_the_one_chosen(project, tmp_path):
    menus.save_all(project, menus.from_template(project, "title"))
    write_script(project, "probe", '''
import midgard

state = {"frame": 0}

def on_start(entity):  # (the title pauses the game: all of it now, as a player would)
    midgard.ui.click("scr_title", "play")
    print("SHOWN", midgard.ui.screens)
    print("CHOSEN", midgard.ui.selected("scr_worlds", "list") == midgard.worlds.current["id"],
          midgard.ui.text("scr_worlds", "name"))
    midgard.ui.click("scr_worlds", "characters")
    midgard.ui.set_text("scr_characters", "name", "Astrid")
    midgard.ui.click("scr_characters", "make")
    print("MADE", [c["name"] for c in midgard.character.list()],
          midgard.ui.text("scr_characters", "said"))
    midgard.ui.click("scr_characters", "back")
    midgard.ui.click("scr_worlds", "play")

def on_update(entity, dt):
    state["frame"] += 1
    if state["frame"] == 2:
        print("PLAYING", midgard.ui.screens)
''')
    project.put_entity(Entity(project.next_entity_id(), "Probe", None, {
        "transform": {}, "script": {"module": "probe"}}))
    package = cook(project, tmp_path / "pkg").out_dir
    import subprocess
    run = subprocess.run([str(scripting_runtime()), "--package", str(package), "--simulate",
                          "12", "--world", str(tmp_path / "play" / "world"),
                          "--player-profile", str(tmp_path / "play" / "profile")],
                         capture_output=True, text=True, timeout=60)
    assert run.returncode == 0, run.stderr
    lines = {line.split(" ", 1)[0]: line for line in run.stdout.splitlines()
             if line.split(" ", 1)[0] in ("SHOWN", "CHOSEN", "MADE", "PLAYING")}
    assert lines["SHOWN"] == "SHOWN ['scr_title', 'scr_worlds']"
    assert lines["CHOSEN"] == "CHOSEN True World"
    assert lines["MADE"] == "MADE ['Astrid'] Made Astrid."
    assert lines["PLAYING"] == "PLAYING []"
