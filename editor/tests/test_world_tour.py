# SPDX-License-Identifier: Apache-2.0
"""The World Tour sample (milestone 5.18 step 1): a hub and one world of each shape, each the
engine's own sample world type at its own size and seed."""
import json
import math

import pytest

from midgard_editor import engine, samples, scenes, world_tour
from midgard_editor.cook import cook
from midgard_editor.project import MAIN_SCENE

needs_engine = pytest.mark.skipif(
    engine.module() is None or not hasattr(engine.module(), "sample_world_types"),
    reason="needs the engine module (its sample world types)")


@pytest.fixture(scope="module")
def tour(tmp_path_factory, qapp):
    if engine.module() is None:
        pytest.skip("needs the engine module")
    return world_tour.make_world_tour(tmp_path_factory.mktemp("tour"))


def by_name(project, scene):
    return {e.name: e for e in project.entities(scene)}


@needs_engine
def test_a_hub_and_a_world_of_each_shape_at_the_samples_sizes(tour):
    names = {s["id"]: s["name"] for s in scenes.load_all(tour)}
    assert set(names.values()) == {"Main", "Archipelago", "Habitat", "Planet", "Hollow World"}
    samples_by_id = {s["id"]: s for s in engine.module().sample_world_types()}
    shapes = set()
    for scene, name in names.items():
        if scene == MAIN_SCENE:
            continue
        settings = tour.scene_settings(scene)
        sample = samples_by_id[settings["terrain"]["world_type"]]
        body = json.loads(sample["body"])
        assert settings["terrain"]["seed"] == body["seed"]
        for key in ("shape", "radius", "length", "width"):
            assert settings["body"].get(key) == body.get(key), (name, key)
        shapes.add(settings["body"]["shape"])
        assert settings["weather"]  # (each its own)
        # The arrival stands on the ground, above the sea, with the world's portal (named for
        # it) beside it on the same ground.
        entities = by_name(tour, scene)
        arrival = entities["From the Hub"].components["transform"]["position"]
        portal = entities[name].components
        assert arrival[1] >= world_tour.ABOVE_SEA + 1.0
        assert portal["portal"]["name"] == name
        if name == "Planet":  # on the equator: level with the planet's middle, on land
            centre = settings["body"]["origin"]
            at = [portal["transform"]["position"][i] - centre[i] for i in range(3)]
            assert abs(at[1]) < 0.01
            assert math.dist(at, [0, 0, 0]) - settings["body"]["radius"] > world_tour.ABOVE_SEA
        else:  # beside where the doors bring you, on the same ground
            assert abs(portal["transform"]["position"][1] - 1.6 - (arrival[1] - 1.0)) < 0.01
        assert entities["Sun"].components["light"]["follows_clock"] is True
    assert shapes == {"bounded_area", "curved_cylinder", "sphere_outside", "sphere_inside"}
    assert tour.scene_settings(scenes.load_all(tour)[0]["id"]) is not None


@needs_engine
def test_every_door_and_pad_leads_to_an_arrival_there(tour):
    arrivals = {}
    for s in scenes.load_all(tour):
        for e in tour.entities(s["id"]):
            if "arrival" in e.components:
                arrivals.setdefault(s["id"], set()).add(e.id)
    exits = 0
    for s in scenes.load_all(tour):
        for e in tour.entities(s["id"]):
            leads = e.components.get("scene_exit")
            if not leads:
                continue
            exits += 1
            target = s["id"] if leads["scene"] == "@space" else leads["scene"]
            assert leads["arrival"] in arrivals[target], (s["name"], e.name)
    assert exits == 4 + 2  # (four doors, the dock and the exit site; the portals have none)
    portals = sorted(e.components["portal"]["name"] for s in scenes.load_all(tour)
                     for e in tour.entities(s["id"]) if "portal" in e.components)
    assert portals == ["Archipelago", "Habitat", "Hollow World", "Hub", "Planet"]
    planet = next(s["id"] for s in scenes.load_all(tour) if s["name"] == "Planet")
    assert tour.scene_settings(planet)["ceiling"] == world_tour.PLANET_CEILING
    assert "player.flying = True" in (tour.root / "scripts" / "launch_pad.py").read_text("utf-8")
    assert by_name(tour, planet)["Launch Pad"].components["script"]["module"] == "launch_pad"


@needs_engine
def test_the_tour_cooks_and_the_engine_loads_it(tour, tmp_path):
    result = cook(tour, tmp_path / "pkg")  # (the engine's own check: raises if it can't load)
    # (The hollow world's sample ground is a little over the streaming budget: step 4.)
    assert [w for w in result.warnings if "costs" not in w] == []  # (its scripts' words are keys)


def test_a_sample_gets_a_name_not_taken(tmp_path):
    assert samples.free_name(tmp_path, "WorldTour") == "WorldTour"
    (tmp_path / "WorldTour").mkdir()
    (tmp_path / "WorldTour2").mkdir()
    assert samples.free_name(tmp_path, "WorldTour") == "WorldTour3"
    assert [label for label, *_ in samples.samples()] == ["World Tour", "Scene Tour"]


@needs_engine
def test_file_new_sample_project_makes_and_opens_it(window, settings, tmp_path):
    settings.set("projects_dir", str(tmp_path / "projects"))
    project = window.new_sample(world_tour.TOUR)
    assert project is not None and project.name == "WorldTour"
    assert project.root == tmp_path / "projects" / "WorldTour"
    again = window.new_sample(world_tour.TOUR)
    assert again.name == "WorldTour2"
    window.new_sample(samples.TOUR)
    assert window.project.name == "SceneTour"


# ---- step 2: life ------------------------------------------------------------------------------
@needs_engine
def test_the_sounds_are_midgards_cc0_samples_in_the_projects_library(tour):
    from midgard_editor import asset_library as lib
    assets, problems = lib.scan(tour)
    assert problems == []
    by_name = {a.name: a for a in assets}
    for name in ("Footsteps on grass", "Footsteps on snow", "Sea", "Calm wind", "Desert Theme",
                 "Superhero", "Universal Animation Library"):
        assert by_name[name].licence == "CC0-1.0", name
    assert by_name["Desert Theme"].author == "yd"
    assert by_name["Sea"].author == "Nox Sound"
    # The hub's bell: Midgard's own synthesised bell, a sound event the bell's script plays.
    assert by_name["Bell"].licence == "CC0-1.0" and by_name["Bell"].author == "Midgard"
    from midgard_editor import sound_events
    assert any(e["name"] == "Bell" for e in sound_events.load_all(tour))
    script = (tour.root / "scripts" / "bell.py").read_text(encoding="utf-8")
    assert 'midgard.audio.play("Bell", at=entity)' in script
    # The night sky's moons: two over the Planet, one over the Archipelago, Midgard's own
    # moon picture on each (CC0), packed by the cook.
    from midgard_editor import world_types
    assert by_name["Moon"].licence == "CC0-1.0" and by_name["Moon"].author == "Midgard"
    planet = world_types.recipe(tour, "wt_sample_temperate_planet")["sky"]
    assert [m["name"] for m in planet["moons"]] == ["Luna", "Pip"]
    assert planet["moons"][0]["image"].startswith("ui:")
    sea = world_types.recipe(tour, "wt_sample_archipelago")["sky"]
    assert [m["name"] for m in sea["moons"]] == ["Selene"]
    assert {image for _who, image in world_types.used_moon_pictures(tour)} == {
        planet["moons"][0]["image"]}


@needs_engine
def test_each_scene_has_the_character_and_its_own_ambience(tour):
    from midgard_editor import ambience, music
    sets = {a["ambience"]["scenes"][0]: a for a in ambience.load_all(tour)}
    for s in scenes.load_all(tour):
        player = by_name(tour, s["id"])["Player"].components
        assert player["character"]["model"] == world_tour.HERO
        assert player["character"]["ik"] == {"feet": True}
        assert set(player["footsteps"]["sounds"]) >= {"grass", "rock", "sand", "snow"}
        assert by_name(tour, s["id"])["Camera"].components["camera"]["view"] == "third"
        assert s["id"] in sets, s["name"]
    [playlist] = music.load_all(tour)
    assert playlist["playlist"]["scenes"] == []  # (everywhere)
    assert "Walker" in by_name(tour, MAIN_SCENE)


@needs_engine
def test_the_running_tour_plays_its_music_and_ambience(tour, tmp_path):
    import subprocess

    from midgard_editor import about
    if not about.runtime_candidates():
        pytest.skip("the runtime isn't built here")
    press_new_game(tour)
    out = cook(tour, tmp_path / "pkg").out_dir
    run = subprocess.run([str(about.runtime_candidates()[0]), "--package", str(out),
                          "--simulate", "300", "--dump-scene"],
                         capture_output=True, text=True, timeout=120)
    assert run.returncode == 0, run.stderr
    dump = json.loads(run.stdout[run.stdout.index("{"):run.stdout.rindex("}") + 1])
    audio = dump["audio"]
    assert audio["music"]["playlist"] == "mus_tour"
    assert audio["ambience"]["set"] == f"amb_{MAIN_SCENE}"
    # The walker has set off, and its steps sound on the hub's stone.
    walker = next(e for e in dump["entities"] if e.get("name") == "Walker")
    assert walker["position"][0] > -6.5
    assert any(f["surface"] == "stone" for f in audio["footsteps"])


@needs_engine
def test_a_world_greets_you_with_a_clear_sky(tour, tmp_path):
    """The first time you arrive, an hour of clear weather (then the world's own)."""
    import subprocess

    from midgard_editor import about
    if not about.runtime_candidates():
        pytest.skip("the runtime isn't built here")
    archipelago = next(s["id"] for s in scenes.load_all(tour) if s["name"] == "Archipelago")
    out = cook(tour, tmp_path / "pkg", entry_scene=archipelago).out_dir
    run = subprocess.run([str(about.runtime_candidates()[0]), "--package", str(out),
                          "--simulate", "60", "--dump-scene"],
                         capture_output=True, text=True, timeout=120)
    assert run.returncode == 0, run.stderr
    dump = json.loads(run.stdout[run.stdout.rindex("\n{") + 1:])
    assert dump["weather"]["now"] == "clear" and dump["weather"]["forced"] is True


@needs_engine
def test_the_tour_comes_with_its_checklist(tour):
    checklist = (tour.root / "CHECKLIST.md").read_text("utf-8")
    for world in ("Archipelago", "Habitat", "Planet", "Hollow World"):
        assert world in checklist


# (The title and game over screens pause the game: on_update isn't called while they show, so
# the tester presses their buttons from on_start, which still runs, and from a stats callback.)
EXIT_SCRIPT = """
import midgard

s = {"frame": 0, "died": False}


def health_changed(stat, before, after):
    if stat == "health" and after <= 0.0 and not s["died"]:
        s["died"] = True
        print("died", midgard.ui.screens, after)
        midgard.ui.click("scr_game_over", "again")
        s["frame"] = 1000


def on_start(entity):
    print("opens at", midgard.ui.screens)
    midgard.ui.click("scr_title", "play")
    midgard.ui.click("scr_worlds", "play")
    print("new game", midgard.ui.screens)
    midgard.stats.on_change(health_changed)


def on_update(entity, dt):
    s["frame"] += 1
    f = s["frame"]
    if f == 1:
        midgard.player().position = midgard.find("Coin 1").position
    elif f == 30:
        print("score", midgard.stats.get("score"))
        midgard.player().position = midgard.find("Fire Pit").position
    elif f == 1010:
        print("again", midgard.ui.screens, midgard.stats.get("health"))
"""


START_SCRIPT = """
import midgard


def on_start(entity):
    midgard.ui.click("scr_title", "play")  # (Play, then Worlds' Play: the title pauses till then)
    midgard.ui.click("scr_worlds", "play")
"""


def press_new_game(tour) -> None:
    """A script that presses the title's Play (and Worlds' Play) as the game starts, as a player
    would."""
    from midgard_editor.scene_model import Entity
    hub = next(e.id for e in tour.entities(MAIN_SCENE) if e.is_folder)
    tour.put_entity(Entity(tour.next_entity_id(), "Starter", hub, {
        "transform": {}, "script": {"module": "starter"}}), MAIN_SCENE)
    (tour.root / "scripts" / "starter.py").write_text(START_SCRIPT, encoding="utf-8")


@needs_engine
def test_the_exit_the_tour_opens_at_its_title_scores_dies_and_respawns(tmp_path):
    """6.0's exit: the title screen, New game; a coin raises the score with a note; the fire
    pit burns health away to the game over screen; Try again respawns, refilled."""
    import subprocess

    from midgard_editor import about, menus
    from midgard_editor.scene_model import Entity
    if not about.runtime_candidates():
        pytest.skip("the runtime isn't built here")
    tour = world_tour.make_world_tour(tmp_path / "exit")
    roles = {s["screen"]["role"]: s["id"] for s in menus.load_all(tour)
             if s["screen"].get("role")}
    assert roles == {"splash": "scr_splash", "title": "scr_title", "settings": "scr_settings",
                     "pause": "scr_pause", "game_over": "scr_game_over", "worlds": "scr_worlds",
                     "new_world": "scr_new_world", "characters": "scr_characters",
                     "saves": "scr_saves", "languages": "scr_language",
                     "portal": "scr_portal_menu"}
    others = {s["id"] for s in menus.load_all(tour) if not s["screen"].get("role")}
    assert {"scr_controls", "scr_sounds"} <= others  # (Settings' Controls and Sounds)
    assert menus.problems(tour) == []
    title = menus.load(tour, "scr_title")["screen"]
    assert {e["id"]: e.get("text") for e in title["elements"]}["play"] == "Play"
    hub = next(e.id for e in tour.entities(MAIN_SCENE) if e.is_folder)
    tour.put_entity(Entity(tour.next_entity_id(), "Exit Tester", hub, {
        "transform": {}, "script": {"module": "exit_tester"}}), MAIN_SCENE)
    (tour.root / "scripts" / "exit_tester.py").write_text(EXIT_SCRIPT, encoding="utf-8")
    out = cook(tour, tmp_path / "pkg").out_dir
    run = subprocess.run([str(about.runtime_candidates()[0]), "--package", str(out),
                          "--simulate", "255", "--dump-scene"],
                         capture_output=True, text=True, timeout=180)
    assert run.returncode == 0, run.stderr
    lines = run.stdout.splitlines()
    assert "opens at ['scr_title']" in lines
    assert "new game []" in lines
    assert "score 10" in lines
    died = next(line for line in lines if line.startswith("died"))
    assert "['scr_game_over']" in died and died.endswith(" 0.0")
    assert "again [] 100.0" in lines
    # (the coin's note, just after it's picked up: notes fade after a few seconds)
    run = subprocess.run([str(about.runtime_candidates()[0]), "--package", str(out),
                          "--simulate", "25", "--dump-scene"],
                         capture_output=True, text=True, timeout=180)
    dump = json.loads(run.stdout[run.stdout.rindex("\n{") + 1:])
    assert "Picked up a coin (+10)" in dump["hud"]["notes"]


def test_the_exit_of_6_0b_the_tours_ground_is_textured_with_a_path(tour, tmp_path):
    """6.0b's exit: every world's ground layers have texture sets made with the texture
    generator (colour, normal, occlusion, metal/roughness; the Hollow World's moss glows), the
    Planet's biomes their own, a cobbled path painted where you arrive; cooked, packed and
    credited, with no warnings."""
    import zipfile

    from midgard_editor import asset_library, terrain_stamps, world_types
    sets = {a.name: a for a in asset_library.scan(tour)[0] if a.type == "textures"}
    assert set(sets) == {name for name, *_ in world_tour.GROUND_SETS}
    assert all(a.licence == "CC0-1.0" for a in sets.values())
    for _world, sample_id, _colour in world_tour.WORLDS:
        ground = world_types.recipe(tour, sample_id)["terrain"]["ground"]
        assert set(ground) == set(world_tour.GROUND_OF)
        for layer in ground.values():
            assert {"base_color", "normal", "occlusion", "metallic_roughness"} <= set(
                layer["textures"])
        assert ground["paint_1"]["name"] == "Path"
    hollow = world_types.recipe(tour, "wt_sample_hollow")["terrain"]["ground"]["grass"]
    assert "emissive" in hollow["textures"]  # (glowing moss)
    planet = world_types.recipe(tour, "wt_sample_temperate_planet")["terrain"]
    assert all("texture" in b and "dry_texture" in b for b in planet["biomes"])
    for name, *_ in world_tour.WORLDS:
        scene = next(s["id"] for s in scenes.load_all(tour) if s["name"] == name)
        paints = [s for _id, s in terrain_stamps.load(tour, scene) if s.get("paint") == "paint_1"]
        assert paints and len(paints[0]["points"]) >= 2, name
    # Cooked: every map packed (the engine's check finds them all), and credited.
    archipelago = next(s["id"] for s in scenes.load_all(tour) if s["name"] == "Archipelago")
    result = cook(tour, tmp_path / "pkg", entry_scene=archipelago)
    assert not [w for w in result.warnings if "texture" in w.lower()]
    used = {t for _who, t in world_types.used_ground_textures(tour)}
    assert used <= {c["id"] for c in result.manifest["content"]}
    with zipfile.ZipFile(result.out_dir / "game.pak") as pak:
        assert sum(n.endswith(".ktx2") for n in pak.namelist()) >= len(used)
    credits = (result.out_dir / "CREDITS.txt").read_text("utf-8")
    assert "Cobbles" in credits and "Glowmoss" in credits


SWIM_TESTER = """
import midgard

s = {"frame": 0}


def on_start(entity):
    if "scr_title" in midgard.ui.screens:  # (Play, then Worlds' Play: the title pauses till then)
        midgard.ui.click("scr_title", "play")
        midgard.ui.click("scr_worlds", "play")


def on_update(entity, dt):
    s["frame"] += 1
    player = midgard.player()
    if s["frame"] == 2 and MODE.startswith("swim"):  # out to the open sea round the islands
        player.position = (1400.0, 2.0, 1400.0)
    if s["frame"] == 200:
        print("swimming", player.swimming, "on ground", player.on_ground)
"""


@pytest.mark.parametrize("mode", ["swim", "swim_forward", "jump"])
def test_the_player_swims_and_jumps_as_her_animations_show(tmp_path, mode):
    """The game sets the player's graph's "grounded" and "swimming": in the sea she swims (the
    Swim state: treading water, swimming forward), and a jump on land leaves the ground's
    animation for the jump's."""
    import subprocess

    from midgard_editor import about
    from midgard_editor.scene_model import Entity
    if engine.module() is None or not about.runtime_candidates():
        pytest.skip("needs the engine module and the runtime")
    tour = world_tour.make_world_tour(tmp_path / mode)
    archipelago = next(s["id"] for s in scenes.load_all(tour) if s["name"] == "Archipelago")
    tour.put_entity(Entity(tour.next_entity_id(), "Tester", None, {
        "transform": {}, "script": {"module": "tester"}}), archipelago)
    (tour.root / "scripts" / "tester.py").write_text(
        f"MODE = {mode!r}\n" + SWIM_TESTER, encoding="utf-8")
    out = cook(tour, tmp_path / "pkg", entry_scene=archipelago).out_dir
    frames = 40 if mode == "jump" else 220
    extra = {"swim": [], "swim_forward": ["--hold", "W:120:220"],
             "jump": ["--hold", "Space:20:24"]}[mode]
    run = subprocess.run([str(about.runtime_candidates()[0]), "--package", str(out),
                          "--simulate", str(frames), "--dump-scene", *extra],
                         capture_output=True, text=True, timeout=180)
    assert run.returncode == 0, run.stderr
    dump = json.loads(run.stdout[run.stdout.index("\n{") + 1:])
    player = next(e for e in dump["entities"] if e.get("name") == "Player")
    state = player["character"]["state"]
    if mode.startswith("swim"):
        assert "swimming True on ground False" in run.stdout.splitlines()
        assert state == "Swim"
        # Her head just above the water (treading water, upright); swimming forward, lying
        # along the surface, her hips near it too: not half a metre down.
        from midgard_editor import world_types
        sea = world_types.recipe(tour, "wt_sample_archipelago")["terrain"].get("sea_level", 0.0)
        bones = player["character"]["bones"]
        assert 0.0 < bones["head"][1] - sea < 0.3, bones["head"]
        if mode == "swim_forward":
            assert abs(bones["hips"][1] - sea) < 0.35, bones["hips"]
    else:
        assert state in ("JumpStart", "Fall", "Land"), state  # (jumped: not on the ground's)


BELL_TESTER = """
import midgard

s = {"frame": 0}


def on_start(entity):
    if "scr_title" in midgard.ui.screens:
        midgard.ui.click("scr_title", "play")
        midgard.ui.click("scr_worlds", "play")


def on_update(entity, dt):
    s["frame"] += 1
    if s["frame"] == 2:  # (to the bell, in its trigger)
        midgard.player().position = (-12.0, 1.0, 7.0)
    if s["frame"] == 20:
        print("near", midgard.ui.shown("scr_bell_hint"), midgard.prompt("ring"))
"""


def test_the_exit_of_6_1_the_tours_own_action_its_prompt_and_controls(tmp_path):
    """6.1's exit: the tour's action (R, the right bumper, the Ring touch button), its rows on
    the Controls screen, the bell's hint with the control for the device in use, and the bell's
    script ringing it."""
    import subprocess

    from midgard_editor import about, input_actions, menus
    from midgard_editor.scene_model import Entity
    if engine.module() is None or not about.runtime_candidates():
        pytest.skip("needs the engine module and the runtime")
    tour = world_tour.make_world_tour(tmp_path / "exit")
    ring = input_actions.load(tour, "ring")
    assert ring["name"] == "Ring the bell" and ring["rebindable"]
    assert {(b["device"], b["control"]) for b in ring["bindings"]} == {
        ("keyboard", "R"), ("gamepad", "rightshoulder"), ("touch", "ring")}
    assert any(b["id"] == "ring" for b in input_actions.touch_layout(tour))
    assert input_actions.touch_problems(tour) == [] and input_actions.problems(tour) == []
    controls = next(s for s in menus.load_all(tour) if s["id"] == "scr_controls")
    binds = {e.get("binds") for e in controls["screen"]["elements"]}
    assert {"key:ring", "pad:ring"} <= binds
    assert input_actions.expand_prompts(tour, "Press {ring}", "gamepad") == "Press RB"
    assert input_actions.expand_prompts(tour, "Press {ring}", "touch") == "Press Ring"
    assert menus.problems(tour) == []
    # In the game: at the bell the hint shows R; R rings it.
    tour.put_entity(Entity(tour.next_entity_id(), "Bell Tester", None, {
        "transform": {}, "script": {"module": "bell_tester"}}), MAIN_SCENE)
    (tour.root / "scripts" / "bell_tester.py").write_text(BELL_TESTER, encoding="utf-8")
    out = cook(tour, tmp_path / "pkg").out_dir
    run = subprocess.run([str(about.runtime_candidates()[0]), "--package", str(out),
                          "--simulate", "60", "--dump-scene", "--hold", "R:30:34"],
                         capture_output=True, text=True, timeout=180)
    assert run.returncode == 0, run.stderr
    assert "near True R" in run.stdout.splitlines()
    dump = json.loads(run.stdout[run.stdout.rindex("\n{") + 1:])
    assert dump["hud"]["texts"]["scr_bell_hint/hint"] == "Press R to ring the bell"
    assert "Ding! The bell rings (1)" in dump["hud"]["notes"]


PORTAL_TESTER = """
import midgard

s = {"frame": 0}


def on_start(entity):
    if "scr_title" in midgard.ui.screens:
        midgard.ui.click("scr_title", "play")
        midgard.ui.click("scr_worlds", "play")


def on_update(entity, dt):
    s["frame"] += 1
    if s["frame"] == 2:  # (in front of the hub's portal: it faces -X, at x = 13)
        midgard.player().position = (11.5, 1.0, -6.0)
"""


def test_portals_every_world_and_the_hub_have_one_and_e_opens_its_list(tmp_path):
    """Walking up to the hub's portal shows how to use it; E opens its list (the game waits)."""
    import subprocess

    from midgard_editor import about
    from midgard_editor.scene_model import Entity
    if engine.module() is None or not about.runtime_candidates():
        pytest.skip("needs the engine module and the runtime")
    tour = world_tour.make_world_tour(tmp_path / "portals")
    tour.put_entity(Entity(tour.next_entity_id(), "Portal Tester", None, {
        "transform": {}, "script": {"module": "portal_tester"}}), MAIN_SCENE)
    (tour.root / "scripts" / "portal_tester.py").write_text(PORTAL_TESTER, encoding="utf-8")
    out = cook(tour, tmp_path / "pkg").out_dir
    hub = next(e.id for e in tour.entities(MAIN_SCENE) if e.components.get("portal"))
    runtime = str(about.runtime_candidates()[0])
    run = subprocess.run([runtime, "--package", str(out), "--simulate", "30", "--dump-scene"],
                         capture_output=True, text=True, timeout=180)
    assert run.returncode == 0, run.stderr
    dump = json.loads(run.stdout[run.stdout.rindex("\n{") + 1:])
    assert dump["portals"] == {"here": hub, "open": ""}
    run = subprocess.run([runtime, "--package", str(out), "--simulate", "40", "--dump-scene",
                          "--hold", "E:20:24"], capture_output=True, text=True, timeout=180)
    assert run.returncode == 0, run.stderr
    dump = json.loads(run.stdout[run.stdout.rindex("\n{") + 1:])
    assert dump["portals"]["open"] == hub


SAVE_SCRIPT = """
import json

import midgard

OTHER = "{other}"
MODE = "{mode}"
s = {{"f": 0}}


def slots_text():
    return json.dumps([[x["id"], x["kind"], x["name"], x["scene"], x["format"]]
                       for x in midgard.save.slots()])


def on_start(entity):
    if "scr_title" in midgard.ui.screens:  # (Play, then Worlds' Play)
        midgard.ui.click("scr_title", "play")
        midgard.ui.click("scr_worlds", "play")
    if MODE == "save":
        midgard.save.on_saved(lambda x: print("SAVEDAT", s["f"], x["id"], x["kind"]))


def on_update(entity, dt):
    s["f"] += 1
    f = s["f"]
    if MODE == "save":
        if f == 20:
            midgard.rooms.change(OTHER)  # (an autosave follows the arrival)
        elif f == 400:
            print("AUTOS", slots_text())
            made = midgard.save.save("Exit")
            print("MADE", made["id"], made["scene"])
    elif f == 10:  # (a later run of the game: load the one made)
        wanted = [x["id"] for x in midgard.save.slots() if x["name"] == "Exit"]
        print("LOADING", wanted)
        midgard.save.load(wanted[0])
    elif f == 60:
        print("LOADED", midgard.rooms.current, slots_text())
"""


@needs_engine
def test_the_exit_of_6_3_the_tour_saves_loads_and_brings_an_older_save_forward(tmp_path):
    """6.3's exit: a room change autosaves; a manual save is made and loaded (the world comes
    back in the scene it was saved in); then a build with a changed save format loads that old
    save, keeps a copy of it, and brings it forward."""
    import sqlite3
    import subprocess

    from midgard_editor import about, menus
    from midgard_editor.scene_model import Entity
    if not about.runtime_candidates():
        pytest.skip("the runtime isn't built here")
    tour = world_tour.make_world_tour(tmp_path / "exit")
    other = next(x["id"] for x in scenes.load_all(tour) if x["name"] == "Archipelago")
    world = tmp_path / "world"

    def play(mode: str, name: str, frames: int):
        script = tour.root / "scripts" / "exit_saves.py"
        script.write_text(SAVE_SCRIPT.format(other=other, mode=mode), encoding="utf-8")
        for scene in (MAIN_SCENE, other):  # (the script goes where the player does)
            if not any(e.name == "Exit Saves" for e in tour.entities(scene)):
                tour.put_entity(Entity(tour.next_entity_id(), "Exit Saves", None, {
                    "transform": {}, "script": {"module": "exit_saves"}}), scene)
        out = cook(tour, tmp_path / name).out_dir
        run = subprocess.run([str(about.runtime_candidates()[0]), "--package", str(out),
                              "--simulate", str(frames), "--dump-scene", "--world", str(world)],
                             capture_output=True, text=True, timeout=300)
        assert run.returncode == 0, run.stderr[-2000:]
        dump = json.loads(run.stdout[run.stdout.rindex("\n{") + 1:])
        return dump, run.stdout.splitlines()

    # The first game: a change of scene autosaves, then a manual save.
    dump, lines = play("save", "v1", 460)
    autos = json.loads(next(x for x in lines if x.startswith("AUTOS "))[6:])
    assert [a[1] for a in autos] == ["auto"], autos
    assert autos[0][3] == other and autos[0][4] == 1  # (the scene arrived in; the format)
    made = next(x for x in lines if x.startswith("MADE ")).split()
    assert made[2] == other
    assert dump["scene"] == other
    slots = sorted(p.name for p in (world / "slots").iterdir())
    assert slots[0].startswith("auto-") and made[1] in slots and "auto" in "".join(slots)

    # Another game, later: the manual save loaded: the world comes back in that scene.
    dump, lines = play("load", "v1b", 120)
    assert any(x.startswith("LOADING ['manual-") for x in lines), lines[-8:]
    loaded = next(x for x in lines if x.startswith("LOADED "))
    assert loaded.split()[1] == other
    assert '"before-load"' in loaded  # (the world as it was kept, to undo the load)
    assert dump["scene"] == other

    # A new build of the game: save format 2, a value the old saves lack. It loads the old save,
    # keeps a copy of it, and brings it forward.
    settings = menus.game_settings(tour)
    settings["saves"] = {"format": 2, "migrations": [{"from": 1, "steps": [
        {"do": "default", "name": "exit_probe", "value": 7}]}]}
    menus.save_game_settings(tour, settings)
    dump, lines = play("load", "v2", 120)
    assert any(x.startswith("LOADING ['manual-") for x in lines), lines[-8:]
    assert dump["scene"] == other
    assert (world / "world-before-1.db").is_file()  # (the world as the old game left it)
    old_slot = world / "slots" / made[1]
    assert (old_slot / "before-1" / "world.db").is_file()  # (the slot, as it was)
    assert json.loads((old_slot / "save.json").read_text("utf-8"))["format"] == 1
    with sqlite3.connect(world / "world.db") as con:
        assert con.execute("SELECT value FROM meta WHERE name = 'save_format'").fetchone() == ("2",)
        assert con.execute("SELECT value FROM state WHERE name = 'exit_probe'").fetchone() == ("7",)
    with sqlite3.connect(world / "world-before-1.db") as con:
        assert con.execute("SELECT value FROM state WHERE name = 'exit_probe'").fetchone() is None


LANGUAGE_SCRIPT = """
import midgard

def on_start(entity):
    print("LANGS", midgard.language(), [l["code"] for l in midgard.languages()])
    if {choose}:
        midgard.set_language("fr")
    print("TEXT", midgard.language(), midgard.text("engine.saves.saved"),
          midgard.text("engine.saves.choose_first"),
          midgard.text("engine.worlds.deleted", name="X"),
          midgard.text("{{n, plural, one {{# wolf}} other {{# wolves}}}}", n=2))
"""


@needs_engine
def test_the_exit_of_6_4_the_tour_fits_pseudo_localised_and_a_players_pack_changes_its_text(
        tmp_path):
    """6.4's exit: every screen of the World Tour still fits pseudo-localised at the preview sizes;
    a language pack the player installed (in their own folder, not the game's) changes the game's
    text, and what it leaves out, or gets wrong, shows in English; the choice is kept."""
    import subprocess

    from PIL import Image, ImageChops

    from midgard_editor import about, localisation, menus
    from midgard_editor.docks.menu_editor import screen_preview
    from midgard_editor.scene_model import Entity
    if not about.runtime_candidates():
        pytest.skip("the runtime isn't built here")
    tour = world_tour.make_world_tour(tmp_path / "exit")

    # Pseudo-localised, every screen still fits at every preview size.
    shown = 0
    for screen in menus.load_all(tour):
        made = menus.pseudo_screen(screen["screen"])
        for label, w, h, scale, safe in menus.PREVIEWS:
            _pixels, _boxes, checks = screen_preview().render(
                json.dumps(made), w, h, scale, list(safe), scale > 1.0)
            assert checks == [], (screen["name"], label, checks)
            shown += 1
    assert shown >= 30

    # The pack the player installs: in their own folder, with a gap, a broken message, and a key
    # the game doesn't have.
    localisation.sync(tour)
    title_key = next(r["key"] for r in localisation.rows(tour)
                     if r["key"].startswith("screen.scr_title.") and r["english"].strip())
    profile = tmp_path / "player"
    pack = profile / "languages" / "fr"
    pack.mkdir(parents=True)
    (pack / "pack.json").write_text(json.dumps({"code": "fr", "name": "Français"}), "utf-8")
    (pack / "strings.po").write_text(
        f'msgctxt "{title_key}"\nmsgid "x"\nmsgstr "Bonjour"\n\n'
        'msgctxt "engine.saves.saved"\nmsgid "x"\nmsgstr "Sauvegard\u00e9."\n\n'
        'msgctxt "engine.worlds.deleted"\nmsgid "x"\nmsgstr "{oops"\n\n'
        'msgctxt "not.a.key"\nmsgid "x"\nmsgstr "Rien"\n', "utf-8")

    def play(choose: bool, name: str):
        script = tour.root / "scripts" / "exit_language.py"
        script.write_text(LANGUAGE_SCRIPT.format(choose=choose), encoding="utf-8")
        if not any(e.name == "Exit Language" for e in tour.entities(MAIN_SCENE)):
            tour.put_entity(Entity(tour.next_entity_id(), "Exit Language", None, {
                "transform": {}, "script": {"module": "exit_language"}}), MAIN_SCENE)
        out = cook(tour, tmp_path / name).out_dir
        run = subprocess.run([str(about.runtime_candidates()[0]), "--package", str(out),
                              "--simulate", "6", "--player-profile", str(profile)],
                             capture_output=True, text=True, timeout=300, encoding="utf-8")
        assert run.returncode == 0, run.stderr[-2000:]
        return out, run

    # The first game: English, the player's pack listed; they choose it; what it has is French,
    # what it lacks or gets wrong is English.
    package, run = play(True, "v1")
    lines = {x.split(" ")[0]: x for x in run.stdout.splitlines()
             if x.split(" ")[0] in ("LANGS", "TEXT")}
    assert lines["LANGS"] == "LANGS en ['en', 'fr']"
    assert lines["TEXT"] == "TEXT fr Sauvegardé. Choose a save first. Deleted 'X'. 2 wolves"
    assert json.loads((profile / "profile.json").read_text("utf-8"))["language"] == "fr"

    # Another game: the choice is kept, and the screens are in it.
    package, run = play(False, "v2")
    # (what the pack lacks and gets wrong, in the log)
    assert "language: fr: engine.worlds.deleted" in run.stdout + run.stderr
    langs = next(x for x in run.stdout.splitlines() if x.startswith("LANGS"))
    assert langs == "LANGS fr ['en', 'fr']"
    pictures = {}
    for name, extra in (("fr", []), ("en", ["--language", "en"])):
        out = tmp_path / f"{name}.png"
        shot = subprocess.run(
            [str(about.runtime_candidates()[0]), "--package", str(package), "--size", "640x360",
             "--show-hud", "--screenshot", str(out), "--player-profile", str(profile), *extra],
            capture_output=True, text=True, timeout=300)
        assert shot.returncode == 0, shot.stderr[-2000:]
        pictures[name] = Image.open(out).convert("RGB")
    assert ImageChops.difference(pictures["fr"], pictures["en"]).getbbox() is not None


def test_the_tours_scripts_say_things_by_key_so_a_pack_can_translate_them(tour):
    from midgard_editor import localisation
    rows = {r["key"]: r["english"] for r in localisation.table_rows(tour)}
    assert rows["tour.coin"] == "Picked up a coin (+10)"
    assert "{count}" in rows["tour.bell_rung"] and rows["tour.too_hot"] == "Too hot!"
    scripts = {p.stem: p for p in (tour.root / "scripts").glob("*.py")}
    assert localisation.script_problems(scripts) == []
    for name, key in (("coin", "tour.coin"), ("bell", "tour.bell_rung"),
                      ("fire_pit", "tour.too_hot")):
        assert f'midgard.text("{key}"' in scripts[name].read_text("utf-8")
