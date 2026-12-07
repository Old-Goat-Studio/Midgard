# SPDX-License-Identifier: Apache-2.0
"""Baking an interface design for the game: the plan, the pictures, the cache, game.pak."""
import json
import shutil
import zipfile
from pathlib import Path

import pytest
from test_ui_designs import SCRIPT, make_design

from midgard_editor import content_cache, ui_baker, ui_designs
from midgard_editor.cook import cook

# a design whose corner insets are big for a small picture, with a slider that can't be baked
GROWS = SCRIPT.replace(
    '"states": ["normal", "hover"],',
    '"states": ["normal", "hover"],').replace(
    '"slice": True}},',
    '"slice": True},\n'
    '    "sliders_1": {"type": "slider", "name": "S", "states": ["normal"], "min_size": [12, 12],\n'
    '                  "default_size": [200, 30], "max_size": [400, 100], "slice": False,\n'
    '                  "vertical": False, "params": {"value": [0.0, 1.0]}},\n'
    '    "checks_1": {"type": "checkbox", "name": "C", "states": ["normal", "selected"],\n'
    '                 "min_size": [12, 12], "default_size": [220, 40], "max_size": [400, 100],\n'
    '                 "slice": False}},').replace(
    '"text_colour": [1, 1, 1, 1], "slice": [6, 6, 6, 6]}',
    '"text_colour": [1, 1, 1, 1], "slice": SLICE(width, height)}'
).replace('def describe():', '''def SLICE(w, h):
    # corners of 40 px: a picture under 80 px (its element 72 px) has no middle left
    return None if _D["elements"].get("x") else ([40, 6, 40, 6] if w < 90 else [6, 6, 6, 6])

def describe():''').replace(
    '''    if element != "buttons_1":
        raise ValueError("no such element " + element)''',
    '''    if element not in _D["elements"]:
        raise ValueError("no such element " + element)
    if element == "checks_1":
        width = height = height  # (a box as tall as asked)
''')


def project_with(project, tmp_path, script=SCRIPT, name="Tiny"):
    info = ui_designs.import_design(project, make_design(tmp_path / f"{name}.itdesign", script))
    return info


def test_the_plan_bakes_each_state_at_each_scale_and_skips_values(project, tmp_path):
    info = project_with(project, tmp_path, GROWS)
    requests, skipped = ui_baker.default_plan(info, (1.0, 2.0))
    keys = {r.key for r in requests}
    assert "buttons_1/hover/100x30@2" in keys and len(requests) == (2 + 2 + 1) * 2   # + a slider
    assert "checks_1/selected/40x40@1" in keys     # a box as tall as it is asked, not as wide
    assert not skipped      # (the slider is baked in layers, below)
    assert "sliders_1/normal/200x30@1" in keys
    assert all(dict(r.params).get("layers") for r in requests if r.element == "sliders_1")
    assert ui_baker.clean_scales([2, 2.0, 9, "x"]) == ui_baker.DEFAULT_SCALES
    assert ui_baker.clean_scales([3, 1, 1.5]) == (1.0, 1.5, 3.0)


def test_pictures_are_pngs_with_the_sidecar_the_game_reads(project, tmp_path, qapp):
    from PySide6.QtGui import QImage
    info = project_with(project, tmp_path)
    design = ui_designs.load_folder(info)
    requests, skipped = ui_baker.default_plan(info, (2.0,))
    baked = ui_baker.bake(design, requests, skipped=skipped)
    assert baked.drawn == 2 and not baked.warnings
    normal = next(p for p in baked.pictures if p.request.state == "normal")
    image = QImage.fromData(normal.png)
    assert (image.width(), image.height()) == (208, 68) == tuple(normal.meta["picture"])
    assert normal.meta["element_rect"] == [4, 4, 200, 60] and normal.meta["slice"] == [6, 6, 6, 6]
    assert normal.meta["file"] == "buttons_1_normal_100x30_2x.png"
    assert normal.meta["text_rect"] == [6, 6, 196, 56] and normal.meta["scroll_rect"] is None
    side = baked.sidecar()
    assert side["format"] == 1 and side["design"] == "tiny" and side["scales"] == [2.0]
    assert [p["state"] for p in side["pictures"]] == ["hover", "normal"]
    assert side["designer_sha256"] == info.sha256
    assert side["defaults"] == {"button": "buttons_1"}   # what a kind of element is drawn as


def test_a_second_bake_comes_from_the_cache(project, tmp_path, qapp):
    info = project_with(project, tmp_path)
    design = ui_designs.load_folder(info)
    cache = content_cache.DiskCache(tmp_path / "cache")
    requests, _ = ui_baker.default_plan(info, (1.0, 2.0))
    first = ui_baker.bake(design, requests, cache)
    again = ui_baker.bake(design, requests, cache)
    assert first.drawn == 4 and again.drawn == 0
    assert [p.png for p in again.pictures] == [p.png for p in first.pictures]
    assert again.sidecar() == first.sidecar()
    bigger = ui_baker.bake(design, [ui_baker.Request("buttons_1", "normal", 120, 30)], cache)
    assert bigger.drawn == 1       # another size is another picture


def test_a_picture_whose_corners_leave_no_middle_is_drawn_bigger(project, tmp_path, qapp):
    info = project_with(project, tmp_path, GROWS)
    design = ui_designs.load_folder(info)
    small = ui_baker.Request("buttons_1", "normal", 40, 30)   # picture 48 wide, corners 40 + 40
    baked = ui_baker.bake(design, [small])
    meta = baked.pictures[0].meta
    assert meta["width"] > 40 and meta["slice"][0] + meta["slice"][2] < meta["picture"][0]
    assert meta["file"] == "buttons_1_normal_40x30_1x.png"   # (named by what was asked)


def test_a_picture_the_design_cant_draw_is_a_warning_not_a_failure(project, tmp_path, qapp):
    info = project_with(project, tmp_path)
    design = ui_designs.load_folder(info)
    baked = ui_baker.bake(design, [ui_baker.Request("buttons_1", "normal", 5000, 30),
                                   ui_baker.Request("buttons_1", "normal", 100, 30)])
    assert len(baked.pictures) == 1 and "12 x 12 to 400 x 200" in baked.warnings[0]


def test_the_cook_packs_the_baked_pictures_and_the_artists_words(project, tmp_path, qapp):
    info = project_with(project, tmp_path)
    out = tmp_path / "out"
    first = cook(project, out)      # (no design named: nothing baked)
    assert not any(n.startswith("ui/designs") for n in
                   zipfile.ZipFile(first.out_dir / "game.pak").namelist())
    project.set_config(ui_baker.CONFIG_KEY, info.id)
    project.set_config(ui_baker.CONFIG_SCALES, [1, 2])
    result = cook(project, out)
    with zipfile.ZipFile(result.out_dir / "game.pak") as pak:
        names = set(pak.namelist())
        sidecar = json.loads(pak.read("ui/designs/tiny/bake.json"))
    assert {"ui/designs/tiny/buttons_1_normal_100x30_1x.png",
            "ui/designs/tiny/buttons_1_hover_100x30_2x.png"} <= names
    assert len(sidecar["pictures"]) == 4
    ids = {c["id"] for c in json.loads((result.out_dir / "manifest.json").read_text())["content"]}
    assert "design:tiny/bake.json" in ids and "design:tiny/buttons_1_normal_100x30_1x.png" in ids
    credits = (result.out_dir / "CREDITS.txt").read_text(encoding="utf-8")
    assert "The interface graphics:" in credits and "Made by a test." in credits


def test_a_design_that_is_gone_or_broken_leaves_the_game_its_own_look(project, tmp_path, qapp):
    project.set_config(ui_baker.CONFIG_KEY, "missing")
    result = cook(project, tmp_path / "out")
    assert any("'missing' isn't in its designs/ folder" in w for w in result.warnings)
    shutil.rmtree(tmp_path / "out")
    info = project_with(project, tmp_path)
    project.set_config(ui_baker.CONFIG_KEY, info.id)
    script = info.folder / "designer.py"
    script.write_bytes(script.read_bytes() + b"# changed\n")      # no longer the manifest's
    result = cook(project, tmp_path / "out")
    assert any("changed or damaged" in w and "its own look" in w for w in result.warnings)


FIRST_DEFAULT = Path(r"H:\Sandbox\IT\FirstDefault.itdesign")


@pytest.mark.skipif(not FIRST_DEFAULT.is_dir(), reason="the Menu Designer's sample isn't here")
def test_the_real_first_default_design_bakes_whole(project, tmp_path, qapp):
    copy = tmp_path / "FirstDefault.itdesign"
    shutil.copytree(FIRST_DEFAULT, copy)
    info = ui_designs.import_design(project, copy)
    design = ui_designs.load_folder(info)
    requests, skipped = ui_baker.default_plan(info, (1.0,))
    assert not skipped
    baked = ui_baker.bake(design, requests, skipped=skipped)
    # (7 four-state elements, the slider's three layers in four states, the tabs' three states,
    # the canvas's one and the progress bar's two layers)
    assert not baked.warnings and len(baked.pictures) == 4 * 7 + 3 * 4 + 3 + 1 + 2
    bar = {p.request.layer: p.meta for p in baked.pictures if p.request.element == "progress_1"}
    assert set(bar) == {"track", "fill"} and bar["track"]["slice"][0] > 0
    assert 12 <= bar["track"]["picture"][1] <= 20      # (a thin bar, for the HUD)
    layers = {p.request.layer: p for p in baked.pictures if p.request.element == "sliders_1"
              and p.request.state == "normal"}
    assert set(layers) == {"track", "fill", "thumb"}
    track, fill, thumb = (layers[n].meta for n in ("track", "fill", "thumb"))
    assert track["slice"][0] > 0 and track["slice"][1] == 0 and fill["slice"][2] <= 2
    assert thumb["slice"] is None and track["file"].endswith("_track.png")
    x, y, w, h = thumb["layer_rect"]
    assert thumb["picture"] == [w, h] and thumb["element_rect"][3] <= h + 2
    # (the layers come back from the cache the same)
    cache = content_cache.DiskCache(tmp_path / "cache")
    sliders = [r for r in requests if r.element == "sliders_1"]
    first = ui_baker.bake(design, sliders, cache)
    again = ui_baker.bake(design, sliders, cache)
    assert first.drawn == 4 and again.drawn == 0 and len(again.pictures) == 12
    assert again.sidecar() == first.sidecar()
    for p in baked.pictures:
        if p.request.layer:
            continue
        left, top, right, bottom = p.meta["slice"] or (0, 0, 0, 0)
        w, h = p.meta["picture"]
        assert left + right < w and top + bottom < h, p.request.key       # a middle to stretch
        assert p.meta["element_rect"][2] > 0 and p.png[:4] == b"\x89PNG"
    box = next(p for p in baked.pictures if p.request.key == "checks_1/selected/40x40@1")
    assert box.meta["text_rect"] is None and box.meta["slice"] is None
    panel = next(p for p in baked.pictures if p.request.element == "panels_1"
                 and p.request.state == "normal")
    assert panel.meta["content_colour"] == [0.1, 0.1, 0.1, 1.0]     # (dark text on its light body)
    assert next(p for p in baked.pictures if p.request.element == "buttons_1"
                ).meta["content_colour"] is None
    # (a see-through disabled button is judged on the panel body it sits on: dark text on cream)
    off = next(p for p in baked.pictures if p.request.key.startswith("buttons_1/disabled"))
    assert dict(off.request.params)["background"][0] > 0.9 and off.meta["text_colour"][0] < 0.5
    assert next(p for p in baked.pictures if p.request.key.startswith("buttons_1/normal")
                ).meta["text_colour"][0] > 0.9      # (an opaque one keeps its own)
    # (a chosen list row borrows the button's face: copper, with the button's light text)
    sel = baked.sidecar()["selection"]
    assert sel["colour"][0] > sel["colour"][2] and sel["text"][0] > 0.9
    lst = next(p for p in baked.pictures if p.request.element == "lists_1")
    assert lst.meta["row_height"] == 28 and lst.meta["scroll_rect"] is None


def test_screens_that_ask_for_a_look_the_design_hasnt_are_told_so(project, tmp_path):
    from midgard_editor import menus
    assert menus.problems_of({"elements": [{"id": "a", "kind": "button", "look": 5}]}) == [
        "element 'a''s 'look' isn't an interface design's element (or \"none\")"]
    menus.save_all(project, [{"id": "scr_menu", "name": "Menu", "screen": {"elements": [
        {"id": "play", "kind": "button", "look": "buttons_1"},
        {"id": "quit", "kind": "button", "look": "wood_9"},
        {"id": "plain", "kind": "button", "look": "none"},
        {"id": "dflt", "kind": "button"}]}}])
    # no design in use: every look it names is drawn plain
    said = menus.problems(project)
    assert len([p for p in said if "uses no design" in p]) == 2
    info = project_with(project, tmp_path)
    project.set_config(ui_baker.CONFIG_KEY, info.id)
    said = menus.problems(project)
    assert [p for p in said if "look" in p or "design" in p] == [
        "Screen 'Menu': 'quit' asks for 'wood_9', which the design 'Tiny' doesn't have (or isn't a "
        "kind of element this one can be); it is drawn in Midgard's own look."]


def test_a_look_must_suit_the_kind_of_element(project, tmp_path):
    from midgard_editor import menus
    info = project_with(project, tmp_path)
    project.set_config(ui_baker.CONFIG_KEY, info.id)
    menus.save_all(project, [{"id": "scr_menu", "name": "Menu", "screen": {"elements": [
        {"id": "box", "kind": "panel", "look": "buttons_1"},
        {"id": "ok", "kind": "button", "look": "buttons_1"}]}}])
    said = [p for p in menus.problems(project) if "asks for" in p]
    assert len(said) == 1 and "'box' asks for 'buttons_1'" in said[0]


def test_a_tab_may_dress_a_button_or_an_option_but_not_a_panel():
    from midgard_editor import menus
    assert "tab" in menus.DESIGN_TYPES["button"] and "tab" in menus.DESIGN_TYPES["option"]
    assert "tab" not in menus.DESIGN_TYPES["panel"] and "tab" not in menus.DESIGN_TYPES["check"]
