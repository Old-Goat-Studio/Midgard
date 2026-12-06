# SPDX-License-Identifier: Apache-2.0
"""Interface designs from the Menu Designer: importing a design folder, checking it, running it."""
import hashlib
import json
import shutil
from pathlib import Path

import pytest

from midgard_editor import ui_designs
from midgard_editor.ui_designs import DesignError, DesignExists

SCRIPT = '''
API_VERSION = 1
_D = {"api": 1, "name": "Tiny", "elements": {
    "buttons_1": {"type": "button", "name": "Buttons 1", "states": ["normal", "hover"],
                  "min_size": [12, 12], "default_size": [100, 30], "max_size": [400, 200],
                  "slice": True}},
    "defaults": {"button": "buttons_1"}}

def describe():
    return _D

def render(element, state, width, height, scale=1.0, params=None):
    if element != "buttons_1":
        raise ValueError("no such element " + element)
    pad = 4
    w, h = round(width * scale) + 2 * pad, round(height * scale) + 2 * pad
    shade = 200 if state == "hover" else 100
    return {"width": w, "height": h, "rgba": bytes([shade, 50, 50, 255]) * (w * h),
            "element_rect": [pad, pad, round(width * scale), round(height * scale)],
            "text_rect": [pad + 2, pad + 2, round(width * scale) - 4, round(height * scale) - 4],
            "text_colour": [1, 1, 1, 1], "slice": [6, 6, 6, 6]}
'''


def make_design(folder: Path, script: str = SCRIPT, **manifest_changes) -> Path:
    """A small valid design, as a folder made the way the Menu Designer writes one."""
    folder.mkdir(parents=True)
    (folder / "designer.py").write_bytes(script.encode("utf-8"))
    namespace: dict = {}
    try:
        exec(script, namespace)  # (the manifest holds describe(), as the real one does)
    except Exception:  # (a script made to fail: its test gives the description)
        namespace["describe"] = lambda: {}
    manifest = {"api": 1, "name": "Tiny", "requires": ["numpy"], "generated_by": "test",
                "designer": "designer.py",
                "designer_sha256": hashlib.sha256(script.encode("utf-8")).hexdigest(),
                "describe": namespace["describe"]()}
    manifest.update(manifest_changes)
    (folder / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
    (folder / "NOTICE.txt").write_text("Made by a test.", encoding="utf-8")
    return folder


def test_a_design_is_copied_into_the_project_and_listed(project, tmp_path):
    info = ui_designs.import_design(project, make_design(tmp_path / "Tiny.itdesign"))
    assert info.id == "tiny" and info.name == "Tiny"
    assert (project.designs_dir / "tiny" / "designer.py").is_file()
    assert info.notice == "Made by a test."
    assert info.resolve("button")[0] == "buttons_1"        # a type means its default element
    assert [d.id for d in ui_designs.list_designs(project)] == ["tiny"]
    assert not list(project.designs_dir.glob(".*"))       # no staging folder left behind


def test_importing_the_same_name_asks_to_replace(project, tmp_path):
    ui_designs.import_design(project, make_design(tmp_path / "a" / "Tiny.itdesign"))
    again = make_design(tmp_path / "b" / "Tiny.itdesign", SCRIPT + "\n# a newer one\n")
    with pytest.raises(DesignExists):
        ui_designs.import_design(project, again)
    info = ui_designs.import_design(project, again, replace=True)
    assert "a newer one" in (info.folder / "designer.py").read_text(encoding="utf-8")


def test_what_isnt_a_design_is_refused_with_a_reason(project, tmp_path):
    with pytest.raises(DesignError, match="no manifest.json"):
        ui_designs.import_design(project, tmp_path)
    edited = make_design(tmp_path / "Edited.itdesign")
    (edited / "designer.py").write_text(SCRIPT + "\nimport os\n", encoding="utf-8")
    with pytest.raises(DesignError, match="changed or damaged"):
        ui_designs.import_design(project, edited)
    with pytest.raises(DesignError, match="API 2"):
        ui_designs.import_design(project, make_design(tmp_path / "New.itdesign", api=2))
    with pytest.raises(DesignError, match="must be called designer.py"):
        ui_designs.import_design(
            project, make_design(tmp_path / "Path.itdesign", designer="../evil.py"))
    assert ui_designs.list_designs(project) == []


def test_a_design_draws_a_picture_that_is_checked(project, tmp_path):
    info = ui_designs.import_design(project, make_design(tmp_path / "Tiny.itdesign"))
    design = ui_designs.load_design(project, info.id)
    normal = design.render("button", "normal", 100, 30, 2.0)
    assert (normal.width, normal.height) == (208, 68) and len(normal.rgba) == 208 * 68 * 4
    assert normal.element_rect == (4, 4, 200, 60) and normal.overhang == (4, 4, 4, 4)
    assert normal.slice == (6, 6, 6, 6) and normal.content_rect is None
    assert design.render("buttons_1", "hover", 100, 30).rgba[0] == 200
    with pytest.raises(DesignError, match="no state 'selected'"):
        design.render("button", "selected", 100, 30)
    with pytest.raises(DesignError, match="12 x 12 to 400 x 200"):
        design.render("button", "normal", 1000, 30)
    with pytest.raises(DesignError, match="no element 'radio'"):
        design.render("radio", "normal", 100, 30)


def test_a_script_that_fails_is_reported_not_raised(project, tmp_path):
    broken = SCRIPT.replace('if element != "buttons_1":', "1 / 0\n    if element != 'x':")
    info = ui_designs.import_design(project, make_design(tmp_path / "Tiny.itdesign", broken))
    with pytest.raises(DesignError, match="failed drawing buttons_1.*ZeroDivisionError"):
        ui_designs.load_design(project, info.id).render("button", "normal", 100, 30)
    short = SCRIPT.replace('bytes([shade, 50, 50, 255]) * (w * h)', "b'xx'")
    info = ui_designs.import_design(project, make_design(tmp_path / "S.itdesign", short,
                                                         name="Short"), replace=True)
    with pytest.raises(DesignError, match="has 2 bytes"):
        ui_designs.load_design(project, info.id).render("button", "normal", 100, 30)


def test_a_manifest_that_disagrees_with_its_script_is_refused(project, tmp_path):
    folder = make_design(tmp_path / "Tiny.itdesign")
    manifest = json.loads((folder / "manifest.json").read_text(encoding="utf-8"))
    manifest["describe"]["elements"]["buttons_1"]["default_size"] = [1, 1]
    (folder / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
    info = ui_designs.import_design(project, folder)
    with pytest.raises(DesignError, match="manifest doesn't match its script"):
        ui_designs.load_design(project, info.id)


def test_removing_a_design(project, tmp_path):
    info = ui_designs.import_design(project, make_design(tmp_path / "Tiny.itdesign"))
    seen = []
    project.designs_changed.connect(seen.append)
    assert ui_designs.remove_design(project, info.id) and not info.folder.exists()
    assert seen == ["tiny"] and not ui_designs.remove_design(project, "tiny")


def test_the_menu_imports_a_design_and_refuses_a_bad_one(window, project, tmp_path, monkeypatch):
    from PySide6.QtWidgets import QMessageBox
    window.set_project(project)
    warned = []
    monkeypatch.setattr(QMessageBox, "warning", lambda *a: warned.append(a[2]))
    info = window.import_interface_design(str(make_design(tmp_path / "Tiny.itdesign")))
    assert info.id == "tiny" and window.import_design_action.isEnabled()
    assert window.import_interface_design(str(tmp_path)) is None and "manifest.json" in warned[0]
    # a script that won't run at all leaves nothing in the project
    crash = make_design(tmp_path / "Crash.itdesign", "API_VERSION = 1\nraise RuntimeError('x')\n",
                        name="Crash", describe=json.loads(json.dumps(
                            {"api": 1, "name": "Crash", "elements": {"b": {
                                "type": "button", "states": ["normal"]}}})))
    assert window.import_interface_design(str(crash)) is None
    assert [d.id for d in ui_designs.list_designs(project)] == ["tiny"]


FIRST_DEFAULT = Path(r"H:\Sandbox\IT\FirstDefault.itdesign")


@pytest.mark.skipif(not FIRST_DEFAULT.is_dir(), reason="the Menu Designer's sample isn't here")
def test_the_real_first_default_design_imports_and_draws(project, tmp_path):
    copy = tmp_path / "FirstDefault.itdesign"
    shutil.copytree(FIRST_DEFAULT, copy)
    info = ui_designs.import_design(project, copy)
    assert info.id == "firstdefault" and "button" in info.defaults
    assert {e["type"] for e in info.elements.values()} >= {"button", "panel", "list", "canvas"}
    design = ui_designs.load_design(project, info.id)
    pic = design.render("button", "hover", 220, 52, 1.0, {"background": (0.4, 0.2, 0.1)})
    assert pic.element_rect == (18, 18, 220, 52) and pic.slice is not None
    assert pic.text_rect is not None and pic.overhang[0] == 18
    assert design.render("list", "normal", 260, 115).row_height == 28
    assert design.render("button", "normal", 220, 52).rgba == \
        design.render("button", "normal", 220, 52).rgba      # the same pixels every time
