# SPDX-License-Identifier: Apache-2.0
"""Interface designs in the editor: what the Menu editor's canvas and a running game are given,
the choice on the Project Page, and the Look of an element."""
import json

import pytest
from test_ui_designs import SCRIPT, make_design

from midgard_editor import engine, menus, ui_baker, ui_designs
from midgard_editor.docks.menu_editor import MenuEditor
from midgard_editor.docks.project_page import ProjectPage


@pytest.fixture
def design(project, tmp_path, qapp):
    return ui_designs.import_design(project, make_design(tmp_path / "Tiny.itdesign", SCRIPT))


def test_the_preview_gets_the_bake_and_its_pictures_as_files(project, design):
    warnings: list[str] = []
    assert ui_baker.preview_files(project, warnings) == ("", {})   # (no design chosen)
    project.set_config(ui_baker.CONFIG_KEY, design.id)
    text, files = ui_baker.preview_files(project, warnings)
    side = json.loads(text)
    assert side["design"] == design.id and side["defaults"] == {"button": "buttons_1"}
    assert files and all(c.startswith(f"design:{design.id}/") for c in files)
    for p in side["pictures"]:
        assert (design.id, p["file"]) and f"design:{design.id}/{p['file']}" in files
    from pathlib import Path
    assert all(Path(f).is_file() for f in files.values())
    assert ui_baker.design_choices(project) == [(design.id, "Tiny")]


def test_the_project_page_chooses_the_design_and_undo_changes_it_back(qtbot, project, design):
    page = ProjectPage()
    qtbot.addWidget(page)
    page.set_project(project)
    page.show_game_settings()
    assert [page.ui_design.itemData(i) for i in range(page.ui_design.count())] == ["", design.id]
    page.ui_design.setCurrentIndex(1)
    page._set_design(page.ui_design.currentData())
    assert ui_baker.configured_design(project) == design.id
    project.undo_stack.undo()
    assert ui_baker.configured_design(project) == ""
    assert page.ui_design.currentData() == ""


def test_choosing_a_design_gives_the_project_a_portal_screen_once(qtbot, project, design):
    page = ProjectPage()
    qtbot.addWidget(page)
    page.set_project(project)
    page.show_game_settings()
    portals = lambda: [s for s in menus.load_all(project) if s["screen"].get("role") == "portal"]  # noqa: E731
    assert portals() == []                   # (the engine's own is used until the project has one)
    page._set_design(design.id)
    assert len(portals()) == 1
    page._set_design("")                     # (none: the screen stays, it is the project's now)
    page._set_design(design.id)
    assert len(portals()) == 1               # (not made again)
    assert menus.ensure_portal(project) is False


def test_the_project_page_sets_the_sizes_the_design_is_baked_at(qtbot, project, design):
    page = ProjectPage()
    qtbot.addWidget(page)
    page.set_project(project)
    page.show_game_settings()
    assert page.ui_scales.text() == "1, 2" and not page.ui_scales.isEnabled()  # (no design yet)
    page.ui_design.setCurrentIndex(1)
    page._set_design(design.id)
    assert page.ui_scales.isEnabled()
    page.ui_scales.setText("1, 3x 2")
    page._set_scales()
    assert ui_baker.configured_scales(project) == (1.0, 2.0, 3.0)
    assert page.ui_scales.text() == "1, 2, 3"
    page.ui_scales.setText("two")           # (not a list: put back)
    page._set_scales()
    assert page.ui_scales.text() == "1, 2, 3"
    page.ui_scales.setText("1, 9")          # (out of range: put back)
    page._set_scales()
    assert ui_baker.configured_scales(project) == (1.0, 2.0, 3.0)
    project.undo_stack.undo()
    assert ui_baker.configured_scales(project) == ui_baker.DEFAULT_SCALES
    assert page.ui_scales.text() == "1, 2"
    assert ui_baker.parse_scales("") is None and ui_baker.parse_scales("1 2 3 1.5 2.5") is None


def test_an_element_picks_its_look_from_the_designs_elements(qtbot, project, design):
    editor = MenuEditor()
    qtbot.addWidget(editor)
    editor.set_project(project)
    sid = editor.new_screen("Menu")
    editor.choose_element("close")
    assert editor.form.isRowVisible(editor.look) is False   # (no design: nothing to pick)
    project.set_config(ui_baker.CONFIG_KEY, design.id)
    editor.choose_element("close")
    assert editor.form.isRowVisible(editor.look) is True
    assert [editor.look.itemData(i) for i in range(editor.look.count())] == [
        "", "none", "buttons_1"]
    editor.look.setCurrentIndex(1)
    editor.look.activated.emit(1)
    e = next(e for e in menus.load(project, sid)["screen"]["elements"] if e["id"] == "close")
    assert e["look"] == "none"
    editor.look.setCurrentIndex(0)
    editor.look.activated.emit(0)
    e = next(e for e in menus.load(project, sid)["screen"]["elements"] if e["id"] == "close")
    assert "look" not in e


def test_the_canvas_and_the_running_game_get_the_baked_design(qtbot, project, design):
    if engine.module() is None:
        pytest.skip("the engine isn't here to draw")
    editor = MenuEditor()
    qtbot.addWidget(editor)
    editor.set_project(project)
    told: list[int] = []
    editor.design_changed = lambda: told.append(1)
    editor.new_screen("Menu")
    editor.render()
    if editor.canvas.image is None:
        pytest.skip(editor.canvas.message)
    plain = editor.canvas.image.copy()
    assert editor.design_message() == ("", {})
    project.set_config(ui_baker.CONFIG_KEY, design.id)   # (the editor bakes it, then draws)
    qtbot.waitUntil(lambda: not editor._design_baking, timeout=60000)
    assert told and editor.design_message()[0]
    assert editor.design_message()[1]
    assert editor.canvas.image != plain                   # (the buttons are the design's now)
    assert "being made" not in editor.problems.text()
    # Back to none: the game's own look again.
    project.set_config(ui_baker.CONFIG_KEY, "")
    assert editor.design_message() == ("", {})
    assert editor.canvas.image == plain
