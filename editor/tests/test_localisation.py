# SPDX-License-Identifier: Apache-2.0
"""Keys for the text the player reads (milestone 6.4 step 1)."""
from midgard_editor import localisation, menus, stats


def _screen(project, text="Play"):
    menus.save_all(project, [{"id": "scr_title", "name": "Title", "screen": {
        "role": "title", "elements": [
            {"id": "play", "kind": "button", "text": text},
            {"id": "pic", "kind": "image"},
            {"id": "blank", "kind": "text", "text": "  "}]}}])


def test_keys_come_from_where_the_text_is(project):
    _screen(project)
    stats.save_all(project, [{"id": "health", "name": "Health", "stat": {"kind": "stat"}}])
    got = localisation.collect(project)
    assert got["screen.scr_title.play"] == ("Play", "Title screen, button 'play'")
    assert got["stat.health"][0] == "Health"
    assert "screen.scr_title.pic" not in got and "screen.scr_title.blank" not in got


def test_sync_adds_changes_and_removes_only_its_own(project):
    _screen(project)
    with project.connect() as con:
        con.execute("INSERT OR REPLACE INTO string (key, english) VALUES ('game.title', 'My Game')")
    first = localisation.sync(project)  # (a new project's stats come along)
    assert "screen.scr_title.play" in first
    assert localisation.sync(project) == []  # (nothing to do the second time)
    _screen(project, "Start")
    assert localisation.sync(project) == ["screen.scr_title.play"]
    rows = {r["key"]: r["english"] for r in localisation.table_rows(project)}
    assert rows["screen.scr_title.play"] == "Start" and rows["game.title"] == "My Game"
    menus.save_all(project, [])
    assert localisation.sync(project) == ["screen.scr_title.play"]
    keys = {r["key"] for r in localisation.table_rows(project)}
    assert "game.title" in keys and "screen.scr_title.play" not in keys


def test_scripts_that_show_typed_text_are_warned_about(tmp_path):
    f = tmp_path / "quest.py"
    f.write_text('notify("You found it")\nnotify(f"{n} left")\nx = 1\n', encoding="utf-8")
    found = localisation.script_problems({"quest": f})
    assert len(found) == 1 and "line 1" in found[0] and "You found it" in found[0]


def test_controls_names_and_touch_labels_have_keys(project):
    from midgard_editor import input_actions
    got = localisation.collect(project)
    assert got["action.jump"][0] == "Jump" and got["touch.jump"][0] == "Jump"
    action = input_actions.load(project, "jump")
    input_actions.save(project, {**action, "name": "Leap"})
    assert localisation.collect(project)["action.jump"][0] == "Leap"
    assert "action.jump" in localisation.sync(project)
    rows = {r["key"]: r["english"] for r in localisation.table_rows(project)}
    assert rows["action.jump"] == "Leap" and rows["touch.jump"] == "Jump"
    input_actions.delete(project, "jump")
    localisation.sync(project)  # (a removed action's row goes with it)
    assert "action.jump" not in {r["key"] for r in localisation.table_rows(project)}
