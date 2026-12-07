# SPDX-License-Identifier: Apache-2.0
"""midgard.save (milestone 6.3 step 2): scripts save, list, load and delete slots and hear of it."""
from test_scripting import needs_scripting, simulate, write_script

from midgard_editor.cook import cook
from midgard_editor.scene_model import Entity


@needs_scripting
def test_scripts_save_list_and_load_slots(project, tmp_path):
    write_script(project, "saver", '''
import midgard

heard = []
asked = False

def on_start(entity):
    slots = midgard.save.slots()
    if any(s["kind"] == "before-load" for s in slots):  # the game started again: a load
        midgard.save.on_loaded(lambda s: print("LOADED", s["id"], s["name"]))
        print("RESTARTED", len(slots))
        return
    midgard.save.on_saved(lambda s: heard.append(s["id"]))
    a = midgard.save.save("Probe")
    q = midgard.save.quick()
    midgard.save.autosave()
    print("SAVED", a["id"], a["name"], a["kind"], q["id"], q["kind"], len(midgard.save.slots()))
    try:
        midgard.save.load("nope")
    except ValueError as e:
        print("NOLOAD", e)
    try:
        midgard.save.save("x", "nope")
    except RuntimeError:
        print("NOSAVE")
    print("DELETED", midgard.save.delete("nope"))

def on_update(entity, dt):
    global asked
    if heard and not asked:
        asked = True
        print("HEARD", len(heard))
        midgard.save.load("manual-000001")
''')
    project.put_entity(Entity(project.next_entity_id(), "Saver", None, {
        "transform": {}, "script": {"module": "saver"}}))
    package = cook(project, tmp_path / "pkg").out_dir
    _scene, run = simulate(package, 12, "--world", str(tmp_path / "world"))
    assert run.returncode == 0, run.stderr
    lines = [x for x in run.stdout.splitlines()
             if x.split(" ")[0] in ("SAVED", "NOLOAD", "NOSAVE", "DELETED", "HEARD", "RESTARTED",
                                    "LOADED")]
    assert lines[0].startswith("SAVED manual-000001 Probe manual quick quick 3")
    assert lines[1].startswith("NOLOAD there is no slot 'nope'")
    assert lines[2:5] == ["NOSAVE", "DELETED False", "HEARD 3"]
    assert lines[5] == "RESTARTED 4"  # the three, and the one kept before the load
    assert lines[6].startswith("LOADED manual-000001 Probe")


@needs_scripting
def test_a_migration_script_brings_a_world_from_an_older_game_forward(project, tmp_path):
    import sqlite3

    from midgard_editor import menus
    # The first version of the game: a script saves, so the world has a slot and a state.
    write_script(project, "saver", '''
import midgard

def on_start(entity):
    midgard.save.save("First")
''')
    project.put_entity(Entity(project.next_entity_id(), "Saver", None, {
        "transform": {}, "script": {"module": "saver"}}))
    world = tmp_path / "world"
    first = cook(project, tmp_path / "v1").out_dir
    _scene, run = simulate(first, 6, "--world", str(world))
    assert run.returncode == 0, run.stderr
    with sqlite3.connect(world / "world.db") as con:
        con.execute("INSERT OR REPLACE INTO state (name, value) VALUES ('gold', '12')")
        assert con.execute("SELECT value FROM meta WHERE name = 'save_format'").fetchone() == ("1",)
    # The second: format 2, a rename, and migrations.py for what a rename can't do.
    write_script(project, "migrations", '''
def migrate(state, from_format):
    print("MIGRATING", from_format, sorted(k for k in state if not k.startswith("rooms/")))
    state["coins"] = state["coins"] + 1
    state["note"] = "from %d" % from_format
''')
    settings = menus.game_settings(project)
    settings["saves"] = {"format": 2, "migrations": [{"from": 1, "steps": [
        {"do": "rename", "name": "gold", "to": "coins"}, {"do": "script"}]}]}
    menus.save_game_settings(project, settings)
    second = cook(project, tmp_path / "v2").out_dir
    _scene, run = simulate(second, 6, "--world", str(world))
    assert run.returncode == 0, run.stderr
    assert "MIGRATING 1 [" in run.stdout and "'coins'" in run.stdout, run.stdout
    line = run.stdout.split("MIGRATING", 1)[1].splitlines()[0]
    assert "'gold'" not in line  # (renamed first)
    with sqlite3.connect(world / "world.db") as con:
        state = dict(con.execute("SELECT name, value FROM state"))
        assert con.execute("SELECT value FROM meta WHERE name = 'save_format'").fetchone() == ("2",)
    assert state["coins"] == "13"
    assert state["note"] == '"from 1"'
    assert "gold" not in state
    assert (world / "world-before-1.db").is_file()
