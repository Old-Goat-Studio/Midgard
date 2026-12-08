# SPDX-License-Identifier: Apache-2.0
"""Screens made in the Menu editor (milestone 6.0): the title screen, menus, pause, game over.

A screen is a row of the screen table (schema/migrations/0021_screen.sql): an id, a name, and
JSON as engine/core/include/midgard/screen.h describes it:

    {"modal": true, "pauses": false, "background": [r, g, b, a],
     "elements": [{"id": "play", "kind": "button", "parent": "", "anchor": "center",
                   "x": 0, "y": 0, "w": 240, "h": 56, "text": "New Game",
                   "style": {...}, "action": {"do": "close"}}, ...]}

Elements are panels (holding others), text, buttons, sliders, checks and pictures, each hung on
an anchor of its parent and placed in dp. Any of them can show a picture from the Asset
Library's GUI section ("image": a "ui:" id, the file's path in the project), stretched over it;
the cook packs the pictures used. Scripts show screens and hear their buttons (midgard.ui.show,
on_click); the game draws them as the Menu editor's canvas does.
"""
import copy
import json
import math
import re
from pathlib import Path
from typing import Any

from PySide6.QtGui import QUndoCommand

from .input_actions import SLOT_PATTERN
from .project import Project

KINDS = {"panel": "Panel", "text": "Text", "button": "Button", "slider": "Slider",
         "check": "Check box", "option": "Option button", "image": "Picture",
         "field": "Text box", "list": "List"}
# The pictures each kind has: its "image", then those for its states ("images"), with the
# names the Menu editor gives them. A state left empty falls back (the engine's screen.h).
PICTURES: dict[str, list[tuple[str, str]]] = {
    "button": [("image", "Normal picture"), ("hover", "Hover picture"),
               ("pressed", "Pressed picture"), ("disabled", "Disabled picture")],
    "check": [("unchecked", "Unchecked picture"), ("checked", "Checked picture")],
    "option": [("unchecked", "Unselected picture"), ("checked", "Selected picture")],
    "slider": [("track", "Background picture"), ("pointer", "Pointer picture")],
}
STATES = {kind: [state for state, _label in slots if state != "image"]
          for kind, slots in PICTURES.items()}
IMAGE_PREFIX = "ui:"
IMAGE_SUFFIXES = (".png", ".jpg", ".jpeg")  # (what the game's UI reads: not KTX2)
ANCHORS = {"top_left": "Top left", "top": "Top", "top_right": "Top right", "left": "Left",
           "center": "Middle", "right": "Right", "bottom_left": "Bottom left",
           "bottom": "Bottom", "bottom_right": "Bottom right", "fill": "Fill (stretch)"}
ACTIONS = {"none": "Nothing", "close": "Close this screen", "open": "Open a screen…",
           "quit": "Quit the game", "respawn": "Respawn the player", "event": "Tell scripts only",
           "reset_controls": "Reset the controls (the game's own again)",
           "rename": "Rename (a portal menu's name; it says Save while editing)",
           # (the worlds' and characters' screens, milestone 6.2)
           "play_world": "Play the chosen world",
           "rename_world": "Rename the chosen world (its Name and Description)",
           "delete_world": "Delete the chosen world (pressed twice)",
           "create_world": "Make the new world and play it",
           "choose_character": "Play as the chosen character",
           "create_character": "Make a character (its Name)",
           "rename_character": "Rename the chosen character",
           "delete_character": "Delete the chosen character (pressed twice)",
           # (the Saves screen and the pause menu, milestone 6.3)
           "save_slot": "Save the game (over the chosen slot if the Name is empty or its own)",
           "load_slot": "Load the chosen save",
           "delete_slot": "Delete the chosen save (pressed twice)",
           "quicksave": "Quicksave (the one quick save slot)",
           # (the Language screen, milestone 6.4)
           "set_language": "Use the chosen language",
           "export_strings": "Write every text and its translation for a translator"}
# What the game uses a screen for by itself (engine/core/include/midgard/screen.h).
ROLES = {"": "Only when shown", "splash": "Splash screen (while the game loads)",
         "title": "Title screen (when the game starts)",
         "pause": "Pause menu (Esc, Start, a phone's Back)", "settings": "Settings",
         "game_over": "Game over (when a stat runs out)",
         "portal": "Portal menu (Use at a portal)",
         "worlds": "Worlds (the player's worlds; the title's Play opens it)",
         "new_world": "New World (a new world's name, seed, shape, size, difficulty)",
         "characters": "Characters (choose or make one)",
         "saves": "Saves (the player's saves: save, load, delete)",
         "languages": "Language (choose the game's language; Settings opens it)"}
# The parts of the worlds' and characters' screens (midgard/screen.h): what each kind can show.
WORLD_BINDS: dict[str, list[tuple[str, str]]] = {
    "list": [("worlds:list", "The player's worlds"),
             ("characters:list", "The player's characters"),
             ("world:shapes", "The shapes New World offers"),
             ("world:difficulties", "The difficulty levels"),
             ("saves:list", "The player's saves"),
             ("languages:list", "The languages to choose from (English and each pack)")],
    "field": [("world:name", "A world's name"), ("world:description", "A world's description"),
              ("world:seed", "A new world's seed"), ("character:name", "A character's name"),
              ("save:name", "A save's name")],
    "image": [("save:thumbnail", "The chosen save's picture")],
    "slider": [("world:size", "A new world's size")],
    "text": [("world:size", "A new world's size, in metres or km"),
             ("worlds:said", "What the Worlds screen says (\"Deleted.\")"),
             ("world:said", "What the New World screen says"),
             ("characters:said", "What the Characters screen says"),
             ("characters:current", "Who is playing (\"Playing as Astrid\")"),
             ("saves:said", "What the Saves screen or the pause menu says (\"Saved.\")"),
             ("save:details", "The chosen save's date, time played, scene and character"),
             ("languages:said", "What the Language screen says (\"Language: Français\")")]}
WORLD_ROLES = ("worlds", "new_world", "characters", "saves")
SCREEN_ROLES = (*WORLD_ROLES, "languages")  # (the roles whose text and images can be bound)
# What a portal menu's parts show (midgard/screen.h): its name, the other portals, a message.
PORTAL_BINDS = {"field": ("portal:name", "The portal's name"),
                "list": ("portal:destinations", "The other portals (a button each)"),
                "text": ("portal:said", "What the menu says (\"Renamed.\")")}
BUSES = {"master": "Volume (everything)", "music": "Music volume", "effects": "Effects volume",
         "voice": "Dialogue (voices) volume", "ambience": "Ambience volume",
         "interface": "Menu sounds volume"}
# The player's settings a check can stand for (midgard/screen.h).
CHECK_BINDS = {"video:vsync": "VSync (the picture waits for the display)"}


def _volume_rows(rows: list[tuple[str, str, str]], top: float) -> list[dict]:
    """A row each: the volume's name beside its slider (a finger's height), from `top`."""
    out = []
    for i, (eid, label, binds) in enumerate(rows):
        y = top + 50 * i
        out.append({"id": f"{eid}_label", "kind": "text", "parent": "panel",
                    "anchor": "top_left", "x": 16, "y": y + 10, "w": 96, "h": 24,
                    "text": label, "style": {"font_size": 16}})
        out.append({"id": eid, "kind": "slider", "parent": "panel", "anchor": "top_left",
                    "x": 112, "y": y, "w": 212, "h": 44, "binds": binds})
    return out


def _settings_rows() -> list[dict]:
    """The Settings screen's rows (it fits a phone held either way: 340 by 330 dp): the main
    volume and the music's, VSync, then Sounds (the other volumes), Controls and Back."""
    return [*_volume_rows([("volume", "Volume", "volume:master"),
                           ("music", "Music", "volume:music")], 56),
            {"id": "vsync", "kind": "check", "parent": "panel", "anchor": "top_left", "x": 16,
             "y": 156, "w": 140, "h": 44, "text": "VSync", "value": True,
             "binds": "video:vsync", "style": {"font_size": 16}},
            _at(_button("language", "Language", 0, {"do": "open", "screen": "{languages}"}),
                164, 156, 160, 44),
            {**_button("sounds", "Sounds", -66, {"do": "open", "screen": "{sounds}"}),
             "anchor": "bottom", "x": -82, "w": 152, "h": 46},
            {**_button("controls", "Controls", -66, {"do": "open", "screen": "{controls}"}),
             "anchor": "bottom", "x": 82, "w": 152, "h": 46},
            {**_button("back", "Back", -12, {"do": "close"}), "anchor": "bottom", "w": 316,
             "h": 46}]


def _button(eid: str, text: str, y: float, action: dict, **more) -> dict:
    return {"id": eid, "kind": "button", "parent": "panel", "anchor": "top", "x": 0, "y": y,
            "w": 260, "h": 56, "text": text, "action": action, **more}


def _title(text: str, colour: list[float] | None = None) -> dict:
    style = {"font_size": 34, "align": "center", "bold": True}
    if colour:
        style["color"] = colour
    return {"id": "title", "kind": "text", "parent": "panel", "anchor": "top", "x": 0, "y": 24,
            "w": 300, "h": 50, "text": text, "style": style}


def _at(element: dict, x: float, y: float, w: float, h: float) -> dict:
    """An element placed from its panel's top left corner."""
    return {**element, "anchor": "top_left", "x": x, "y": y, "w": w, "h": h}


def _label(eid: str, text: str, x: float, y: float, w: float = 200) -> dict:
    return {"id": eid, "kind": "text", "parent": "panel", "anchor": "top_left", "x": x, "y": y,
            "w": w, "h": 22, "text": text, "style": {"font_size": 15}}


def _list(eid: str, binds: str, x: float, y: float, w: float, h: float) -> dict:
    return {"id": eid, "kind": "list", "parent": "panel", "anchor": "top_left", "x": x, "y": y,
            "w": w, "h": h, "binds": binds}


def _field(eid: str, binds: str, x: float, y: float, w: float, h: float) -> dict:
    return {"id": eid, "kind": "field", "parent": "panel", "anchor": "top_left", "x": x, "y": y,
            "w": w, "h": h, "binds": binds}


def _said(eid: str, binds: str, y: float, w: float) -> dict:
    """A line the game writes on (what happened, who is playing)."""
    return {"id": eid, "kind": "text", "parent": "panel", "anchor": "top_left", "x": 16, "y": y,
            "w": w, "h": 24, "text": "", "binds": binds,
            "style": {"font_size": 15, "italic": True}}


def _solid_panel() -> dict:
    """A phone-sized panel that hides what's under it (the title, behind Worlds)."""
    return {**_panel(330), "w": 340, "style": {"background": [0.11, 0.13, 0.19, 1.0]}}


def _panel(h: float) -> dict:
    return {"id": "panel", "kind": "panel", "anchor": "center", "x": 0, "y": 0, "w": 340, "h": h}


# The ready-made screens (step 7): what each is called, and the screen (its Settings button
# opens "{settings}", the settings screen's id).
TEMPLATES: dict[str, tuple[str, dict]] = {
    "splash": ("Splash", {
        "role": "splash", "modal": False, "seconds": 2, "background": [0.02, 0.03, 0.06, 1.0],
        "elements": [
            {"id": "title", "kind": "text", "anchor": "center", "x": 0, "y": -20, "w": 600,
             "h": 70, "text": "My Game",
             "style": {"font_size": 48, "align": "center", "bold": True,
                       "color": [1.0, 0.82, 0.48, 1.0]}},
            {"id": "loading", "kind": "text", "anchor": "bottom", "x": 0, "y": -40, "w": 300,
             "h": 30, "text": "Loading…", "style": {"font_size": 18, "align": "center",
                                                   "color": [0.8, 0.84, 0.9, 1.0]}}]}),
    "title": ("Title", {
        "role": "title", "modal": True, "pauses": True, "background": [0.03, 0.04, 0.08, 0.85],
        "elements": [_panel(320), _title("My Game", [1.0, 0.82, 0.48, 1.0]),
                     _button("play", "Play", 96, {"do": "open", "screen": "{worlds}"}),
                     _button("settings", "Settings", 164, {"do": "open", "screen": "{settings}"}),
                     _button("quit", "Quit", 232, {"do": "quit"})]}),
    "pause": ("Pause", {
        "role": "pause", "modal": True, "pauses": True, "background": [0.0, 0.0, 0.0, 0.55],
        # (two buttons a row, so it fits a phone held sideways: 340 by 330 dp)
        "elements": [_panel(330), _title("Paused"),
                     _at(_button("resume", "Resume", 0, {"do": "close"}), 16, 88, 148, 52),
                     _at(_button("quicksave", "Quicksave", 0, {"do": "quicksave"}), 176, 88,
                         148, 52),
                     _at(_button("saves", "Save / Load", 0, {"do": "open", "screen": "{saves}"}),
                         16, 148, 148, 52),
                     _at(_button("settings", "Settings", 0, {"do": "open",
                                                             "screen": "{settings}"}),
                         176, 148, 148, 52),
                     _at(_button("quit", "Quit", 0, {"do": "quit"}), 16, 208, 308, 52),
                     _said("said", "saves:said", 270, 308)]}),
    "settings": ("Settings", {
        "role": "settings", "modal": True, "pauses": True, "background": [0.0, 0.0, 0.0, 0.55],
        "elements": [{**_panel(326), "w": 340}, {**_title("Settings"), "y": 10, "h": 40,
                                                 "w": 300},
                     *_settings_rows()]}),
    # (6.4) The game's language: the packs and English, Export Strings for a translator.
    "languages": ("Language", {
        "role": "languages", "modal": True, "pauses": True, "background": [0.0, 0.0, 0.0, 0.55],
        "elements": [
            _panel(330) | {"w": 340}, {**_title("Language"), "y": 10, "h": 40, "w": 300},
            _list("list", "languages:list", 16, 56, 308, 118),
            _said("said", "languages:said", 180, 308),
            _at(_button("choose", "Use", 0, {"do": "set_language"}), 16, 214, 148, 44),
            _at(_button("export", "Export Strings", 0, {"do": "export_strings"}), 172, 214,
                152, 44),
            _at(_button("back", "Back", 0, {"do": "close"}), 16, 268, 308, 44)]}),
    # (the volumes Settings has no room for: its Sounds button opens it)
    "sounds": ("Sounds", {
        "modal": True, "pauses": True, "background": [0.0, 0.0, 0.0, 0.55],
        "elements": [{**_panel(268), "w": 340}, {**_title("Sounds"), "y": 10, "h": 40, "w": 300},
                     *_volume_rows([("effects", "Effects", "volume:effects"),
                                    ("dialogue", "Dialogue", "volume:voice"),
                                    ("ambience", "Ambience", "volume:ambience")], 56),
                     {**_button("back", "Back", -12, {"do": "close"}), "anchor": "bottom",
                      "w": 316, "h": 46}]}),
    # (6.1 step 4) Its rows are the game's own controls, made when it is (controls_screen).
    "controls": ("Controls", {
        "modal": True, "pauses": True, "background": [0.0, 0.0, 0.0, 0.6], "elements": []}),
    "game_over": ("Game over", {
        "role": "game_over", "stat": "health", "modal": True, "pauses": True,
        "background": [0.25, 0.0, 0.0, 0.6],
        "elements": [_panel(260), _title("You died", [1.0, 0.45, 0.4, 1.0]),
                     _button("again", "Try again", 100, {"do": "respawn"}),
                     _button("quit", "Quit", 168, {"do": "quit"})]}),
    # Midgard's own portal menu (the engine's), to restyle: the game shows it at a portal.
    "portal": ("Portal menu", {}),
    # (6.2) The player's worlds, a new one, and their characters.
    # (each fits a phone held either way, as the others do: 340 by 330 dp; buttons, fields
    # and sliders stand a finger high, 44 dp, and nothing overlaps, so a gamepad reaches each)
    "worlds": ("Worlds", {
        "role": "worlds", "modal": True, "pauses": True, "background": [0.03, 0.04, 0.08, 0.9],
        "elements": [
            _solid_panel(), {**_title("Worlds"), "y": 6, "h": 38},
            _list("list", "worlds:list", 16, 48, 308, 112),
            _field("name", "world:name", 16, 164, 200, 44),
            _at(_button("rename", "Rename", 0, {"do": "rename_world"}), 224, 164, 100, 44),
            _said("said", "worlds:said", 210, 308),
            _at(_button("play", "Play", 0, {"do": "play_world"}), 16, 236, 148, 44),
            _at(_button("new", "New World", 0, {"do": "open", "screen": "{new_world}"}), 176,
                236, 148, 44),
            _at(_button("characters", "Characters", 0, {"do": "open",
                                                        "screen": "{characters}"}),
                16, 284, 140, 44),
            _at(_button("delete", "Delete", 0, {"do": "delete_world"}), 160, 284, 88, 44),
            _at(_button("back", "Back", 0, {"do": "close"}), 252, 284, 72, 44)]}),
    # (6.3) The player's saves: the chosen one's picture and details, the list, a name to save
    # under, and Save, Load, Delete and Back; 340 by 330 dp like the others.
    "saves": ("Saves", {
        "role": "saves", "modal": True, "pauses": True, "background": [0.03, 0.04, 0.08, 0.9],
        "elements": [
            _solid_panel(), {**_title("Saves"), "y": 6, "h": 38},
            {"id": "picture", "kind": "image", "parent": "panel", "anchor": "top_left", "x": 16,
             "y": 46, "w": 112, "h": 63, "binds": "save:thumbnail",
             "style": {"background": [0.0, 0.0, 0.0, 0.5], "radius": 4}},
            {"id": "details", "kind": "text", "parent": "panel", "anchor": "top_left", "x": 136,
             "y": 46, "w": 188, "h": 63, "text": "", "binds": "save:details",
             "style": {"font_size": 13}},
            _list("list", "saves:list", 16, 114, 308, 72),
            _field("name", "save:name", 16, 190, 308, 40),
            _said("said", "saves:said", 234, 308),
            _at(_button("save", "Save", 0, {"do": "save_slot"}), 16, 270, 68, 44),
            _at(_button("load", "Load", 0, {"do": "load_slot"}), 88, 270, 68, 44),
            _at(_button("delete", "Delete", 0, {"do": "delete_slot"}), 160, 270, 88, 44),
            _at(_button("back", "Back", 0, {"do": "close"}), 252, 270, 68, 44)]}),
    "new_world": ("New World", {
        "role": "new_world", "modal": True, "pauses": True,
        "background": [0.03, 0.04, 0.08, 0.9],
        "elements": [
            _solid_panel(), {**_title("New World"), "y": 6, "h": 38},
            # (the name, and the seed beside it; the size; the shapes and the difficulties)
            _field("name", "world:name", 16, 48, 188, 44),
            _field("seed", "world:seed", 212, 48, 112, 44),
            {"id": "size_is", "kind": "text", "parent": "panel", "anchor": "top_left",
             "x": 16, "y": 108, "w": 64, "h": 20, "text": "4.0 km", "binds": "world:size",
             "style": {"font_size": 15}},
            {"id": "size", "kind": "slider", "parent": "panel", "anchor": "top_left", "x": 84,
             "y": 96, "w": 240, "h": 44, "value": 0.5, "binds": "world:size"},
            _list("shapes", "world:shapes", 16, 146, 150, 134),
            _list("levels", "world:difficulties", 174, 146, 150, 134),
            _at(_button("create", "Make and Play", 0, {"do": "create_world"}), 16, 284, 200,
                44),
            _at(_button("back", "Back", 0, {"do": "close"}), 224, 284, 100, 44)]}),
    "characters": ("Characters", {
        "role": "characters", "modal": True, "pauses": True,
        "background": [0.03, 0.04, 0.08, 0.9],
        "elements": [
            _solid_panel(), {**_title("Characters"), "y": 6, "h": 38},
            _said("who", "characters:current", 46, 308),
            _list("list", "characters:list", 16, 72, 308, 88),
            _field("name", "character:name", 16, 164, 200, 44),
            _at(_button("make", "Make New", 0, {"do": "create_character"}), 224, 164, 100, 44),
            _at(_button("rename", "Rename", 0, {"do": "rename_character"}), 16, 212, 148, 44),
            _at(_button("delete", "Delete", 0, {"do": "delete_character"}), 176, 212, 148, 44),
            _said("said", "characters:said", 258, 308),
            _at(_button("choose", "Play as Them", 0, {"do": "choose_character"}), 16, 284, 200,
                44),
            _at(_button("back", "Back", 0, {"do": "close"}), 224, 284, 100, 44)]}),
}


def _portal_template() -> dict[str, Any]:
    """The engine's own portal menu (midgard/screen.h's default_portal_screen), else a plain
    one (no engine module)."""
    from . import engine
    m = engine.module()
    if m is not None and hasattr(m, "default_portal_screen"):
        return json.loads(m.default_portal_screen())
    return {"role": "portal", "modal": True, "pauses": True, "music": False,
            "background": [0.04, 0.05, 0.08, 0.7], "elements": [
                _panel(330), {**_title("Portal"), "y": 6, "h": 38, "w": 308},
                _field("name", "portal:name", 16, 48, 200, 44),
                _at(_button("rename", "Rename", 0, {"do": "rename"}), 224, 48, 100, 44),
                _list("places", "portal:destinations", 16, 142, 308, 120),
                {**_button("close", "Close", -12, {"do": "close"}), "anchor": "bottom",
                 "w": 308, "h": 44}]}


def ensure_portal(project: Project) -> bool:
    """Gives the project a portal menu screen if it has none (Midgard's own, made one of the
    project's so it is listed and drawn from the interface design). True if one was added."""
    screens = load_all(project)
    if any(s["screen"].get("role") == "portal" for s in screens):
        return False
    save_all(project, from_template(project, "portal"))
    return True


def from_template(project: Project, kind: str) -> list[dict[str, Any]]:
    """The project's screens with a ready-made one added (and the settings screen its Settings
    button opens, if the project hasn't one). Its id is the last one's (or the one before, with
    settings made too)."""
    screens = copy.deepcopy(load_all(project))
    taken = {s["id"] for s in screens}

    def add(which: str) -> dict:
        name, screen = TEMPLATES[which]
        if which == "portal":
            screen = _portal_template()
        names = {s["name"].lower() for s in screens}
        unique, n = name, 2
        while unique.lower() in names:
            unique, n = f"{name} {n}", n + 1
        made = {"id": new_id(taken, unique), "name": unique, "screen": copy.deepcopy(screen)}
        if any(s["screen"].get("role") == screen.get("role") for s in screens):
            made["screen"].pop("role", None)  # (one screen per role: this is a spare)
        taken.add(made["id"])
        screens.append(made)
        return made

    settings = next((s for s in screens if s["screen"].get("role") == "settings"), None)
    controls = next((s for s in screens if is_controls(s["screen"])), None)
    sounds = next((s for s in screens if is_sounds(s["screen"])), None)
    languages = next((s for s in screens if s["screen"].get("role") == "languages"), None)
    needs_settings = kind in ("title", "pause") and settings is None
    by_role = {role: next((s for s in screens if s["screen"].get("role") == role), None)
               for role in WORLD_ROLES}
    made = add(kind)
    if kind in WORLD_ROLES:
        by_role[kind] = made
    # (the title's Play opens Worlds, whose buttons open New World and Characters: each made
    # too, if the project hasn't one)
    if kind in ("title", "worlds", "new_world", "characters"):
        for role in WORLD_ROLES:
            if role != "saves" and by_role[role] is None:
                by_role[role] = add(role)
    # (the pause menu's Save / Load opens Saves, made too if the project hasn't one)
    if kind in ("pause", "saves") and by_role["saves"] is None:
        by_role["saves"] = add("saves")
    extra = [s for s in by_role.values() if s is not None]
    if kind == "controls":
        made["screen"]["elements"] = controls_elements(project)
    if needs_settings:
        settings = add("settings")
    if (kind == "settings" or needs_settings) and controls is None:
        controls = add("controls")
        controls["screen"]["elements"] = controls_elements(project)
    if (kind == "settings" or needs_settings) and sounds is None:
        sounds = add("sounds")
    if kind == "languages":
        languages = made
    if (kind == "settings" or needs_settings) and languages is None:
        languages = add("languages")
    for s in (made, settings, *extra):
        for e in (s or {}).get("screen", {}).get("elements", []):
            target = e.get("action", {}).get("screen")
            places = {"{settings}": settings, "{controls}": controls, "{sounds}": sounds,
                      "{languages}": languages,
                      **{"{" + role + "}": by_role[role] for role in WORLD_ROLES}}
            if target in places:
                found = places[target]
                e["action"]["screen"] = found["id"] if found else ""
                if not found:
                    e["action"] = {"do": "none"}
    return screens  # (the made screen first, then the settings and controls it brought)


def _has_kind(screens: list[dict[str, Any]], kind: str) -> bool:
    """Whether the project has a screen of a ready-made kind (by its role, or what it holds)."""
    if kind == "controls":
        return any(is_controls(s["screen"]) for s in screens)
    if kind == "sounds":
        return any(is_sounds(s["screen"]) for s in screens)
    role = "portal" if kind == "portal" else TEMPLATES[kind][1].get("role", "")
    return any(s["screen"].get("role") == role for s in screens)


def populate(project: Project) -> list[str]:
    """Gives the project every ready-made screen it doesn't have, wired to each other: splash,
    title, Worlds, New World, Characters, pause, Saves, Settings, Controls, Sounds, Language,
    game over and the portal menu. The splash and title say the game's title. Screens it has
    are left as they are. Returns the ids of the screens added (a new project: all of them).
    Delete any in the Menu editor: buttons and scripts that open one that isn't there do
    nothing."""
    before = {s["id"] for s in load_all(project)}
    for kind in ("splash", "title", "pause", "game_over", "portal"):
        if not _has_kind(load_all(project), kind):
            save_all(project, from_template(project, kind))
    screens = load_all(project)
    added = [s["id"] for s in screens if s["id"] not in before]
    title = project.game_title
    for s in screens:
        if s["id"] in added and s["screen"].get("role") in ("splash", "title"):
            for e in s["screen"].get("elements", []):
                if e.get("id") == "title":
                    e["text"] = title
    if added:
        save_all(project, screens)
    return added


def is_sounds(screen: dict[str, Any]) -> bool:
    """A screen of the volumes Settings has no room for (the effects', and the rest)."""
    return any(isinstance(e, dict) and e.get("binds") == "volume:effects"
               for e in screen.get("elements", []))


def is_controls(screen: dict[str, Any]) -> bool:
    """A screen of the player's controls (buttons that rebind keys or gamepad buttons)."""
    return any(isinstance(e, dict) and str(e.get("binds", "")).startswith(("key:", "pad:"))
               for e in screen.get("elements", []))


def controls_elements(project: Project) -> list[dict[str, Any]]:
    """A Controls screen's elements: a row for each control the player may rebind (its name,
    its key, its gamepad button) in a scrolling list, then Reset and Back. It is 340 by 330 dp,
    as the other screens are, so it fits a phone held either way; the rows are a finger high
    (44 dp) and scroll when there are more than fit."""
    from . import input_actions
    rows: dict[str, dict[str, str]] = {}  # name: {"Key": binds, "Gamepad button": binds}
    for binds, name, device in input_actions.rebind_slots(project):
        rows.setdefault(name, {})[device] = binds
    row_h, gap = 44, 4
    out = [_panel(330),
           {**_title("Controls"), "y": 6, "h": 38, "w": 308},
           # (a plain panel that scrolls: it holds the rows, and is never drawn from a design)
           {"id": "rows", "kind": "panel", "parent": "panel", "anchor": "top_left", "x": 8,
            "y": 48, "w": 324, "h": 216, "scroll": True,
            "style": {"background": [0.0, 0.0, 0.0, 0.0], "border": [0.0, 0.0, 0.0, 0.0],
                      "border_width": 0, "radius": 0}}]
    used: set[str] = set()
    for i, name in enumerate(rows):
        y = i * (row_h + gap)
        base = "".join(c if c.isalnum() else "_" for c in name.lower()).strip("_") or "row"
        rid, n = base, 2
        while rid in used:
            rid, n = f"{base}_{n}", n + 1
        used.add(rid)
        out.append({"id": f"{rid}_label", "kind": "text", "parent": "rows",
                    "anchor": "top_left", "x": 8, "y": y, "w": 92, "h": row_h,
                    "text": name, "style": {"font_size": 15}})
        for device, x, suffix in (("Key", 104, "key"), ("Gamepad button", 206, "pad")):
            binds = rows[name].get(device)
            if binds:
                out.append({"id": f"{rid}_{suffix}", "kind": "button", "parent": "rows",
                            "anchor": "top_left", "x": x, "y": y, "w": 98, "h": row_h,
                            "text": "Key" if suffix == "key" else "Pad",
                            "action": {"do": "none"}, "binds": binds,
                            "style": {"font_size": 14}})
    out.append(_at(_button("reset", "Reset", 0, {"do": "reset_controls"}), 16, 276, 148, 44))
    out.append(_at(_button("back", "Back", 0, {"do": "close"}), 176, 276, 148, 44))
    return out


def input_actions(project: Project) -> list[str]:
    """The project's button actions (jump, use...): what a key button can rebind."""
    with project.connect() as con:
        try:
            return [a for (a,) in con.execute(
                "SELECT id FROM input_action WHERE kind = 'button' ORDER BY id")]
        except Exception:
            return []
# What each kind starts as when it is added.
NEW_ELEMENT = {
    "panel": {"kind": "panel", "anchor": "center", "x": 0, "y": 0, "w": 400, "h": 300},
    "text": {"kind": "text", "anchor": "center", "x": 0, "y": 0, "w": 300, "h": 40,
             "text": "Text", "style": {"align": "center"}},
    "button": {"kind": "button", "anchor": "center", "x": 0, "y": 0, "w": 240, "h": 56,
               "text": "Button", "action": {"do": "none"}},
    "slider": {"kind": "slider", "anchor": "center", "x": 0, "y": 0, "w": 260, "h": 44,
               "min": 0, "max": 1, "value": 0.5},
    "check": {"kind": "check", "anchor": "center", "x": 0, "y": 0, "w": 260, "h": 44,
              "text": "Check", "value": False},
    "option": {"kind": "option", "anchor": "center", "x": 0, "y": 0, "w": 260, "h": 44,
               "text": "Option", "group": "options", "value": False},
    "image": {"kind": "image", "anchor": "center", "x": 0, "y": 0, "w": 128, "h": 128},
    "field": {"kind": "field", "anchor": "center", "x": 0, "y": 0, "w": 260, "h": 40,
              "binds": "portal:name"},
    "list": {"kind": "list", "anchor": "center", "x": 0, "y": 0, "w": 360, "h": 220,
             "binds": "portal:destinations"},
}
# A new screen: a menu in a panel, a title and one button that closes it.
NEW_SCREEN = {"modal": True, "pauses": False, "background": [0.0, 0.0, 0.0, 0.5],
              "elements": [
                  {"id": "panel", "kind": "panel", "anchor": "center", "x": 0, "y": 0,
                   "w": 420, "h": 320},
                  {"id": "title", "kind": "text", "parent": "panel", "anchor": "top", "x": 0,
                   "y": 24, "w": 380, "h": 44, "text": "Menu",
                   "style": {"font_size": 30, "align": "center"}},
                  {"id": "close", "kind": "button", "parent": "panel", "anchor": "bottom",
                   "x": 0, "y": -28, "w": 240, "h": 56, "text": "Close",
                   "action": {"do": "close"}}]}
# The preview sizes: (label, width, height, pixels a dp, safe area left, top, right, bottom).
PREVIEWS = [
    ("Desktop (1280 × 720)", 1280, 720, 1.0, (0, 0, 0, 0)),
    ("Phone, sideways", 1170, 540, 1.5, (90, 0, 90, 40)),
    ("Phone, upright", 540, 1170, 1.5, (0, 90, 0, 60)),
]


def pseudo_screen(screen: dict[str, Any]) -> dict[str, Any]:
    """The screen with its text as the built-in pseudo-language (milestone 6.4 step 3): accented
    and about 40 % longer, so the preview shows what a translation would not fit. A copy; the
    screen itself when the engine isn't here."""
    from . import engine
    module = engine.module()
    if module is None:
        return screen
    out = copy.deepcopy(screen)
    for e in out.get("elements", []):
        if isinstance(e, dict) and isinstance(e.get("text"), str) and e["text"]:
            e["text"] = module.pseudo(e["text"])
    return out


def image_ref(project: Project, file: Path) -> str:
    """A picture's id for screens: "ui:" and its path in the project."""
    return IMAGE_PREFIX + Path(file).resolve().relative_to(
        Path(project.root).resolve()).as_posix()


def image_file(project: Project, content: str) -> Path | None:
    """The file a "ui:" id names (None: not one, outside the project, or not there)."""
    if not content.startswith(IMAGE_PREFIX):
        return None
    root = Path(project.root).resolve()
    file = (root / content[len(IMAGE_PREFIX):]).resolve()
    return file if file.is_relative_to(root) and file.is_file() else None


def gui_images(project: Project) -> dict[str, str]:
    """The pictures the Asset Library's GUI section holds, by "ui:" id: their names."""
    from . import asset_library
    return {image_ref(project, path): f"{asset.name} ({path.name})"
            for asset, path in asset_library.files_of(project, ("gui",), IMAGE_SUFFIXES)}


FONT_SUFFIXES = (".ttf", ".otf")  # (what the game's UI reads)
BUILT_IN_FONTS = {"": "Inconsolata (the default)", "OpenDyslexic": "OpenDyslexic"}


def gui_fonts(project: Project) -> dict[str, str]:
    """The Asset Library's fonts (TrueType or OpenType), by "ui:" and their folder: names."""
    from . import asset_library
    found: dict[str, str] = {}
    root = Path(project.root).resolve()
    for asset, _path in asset_library.files_of(project, ("fonts",), FONT_SUFFIXES):
        found[IMAGE_PREFIX + asset.folder.resolve().relative_to(root).as_posix()] = asset.name
    return found


def font_folder(project: Project, font: str) -> Path | None:
    """The folder a "ui:" font names (None: not one, outside the project, or not there)."""
    if not font.startswith(IMAGE_PREFIX):
        return None
    root = Path(project.root).resolve()
    folder = (root / font[len(IMAGE_PREFIX):]).resolve()
    return folder if folder.is_relative_to(root) and folder.is_dir() else None


def font_files(project: Project, font: str) -> list[Path]:
    folder = font_folder(project, font)
    return sorted(p for p in folder.rglob("*") if p.suffix.lower() in FONT_SUFFIXES) \
        if folder is not None else []


def fonts_of(screen: dict[str, Any]) -> list[str]:
    """The Asset Library fonts a screen's text uses (each once)."""
    out: list[str] = []
    for e in screen.get("elements", []) if isinstance(screen, dict) else []:
        font = e.get("style", {}).get("font", "") if isinstance(e, dict) and \
            isinstance(e.get("style"), dict) else ""
        if isinstance(font, str) and font.startswith(IMAGE_PREFIX) and font not in out:
            out.append(font)
    return out


def font_folders(project: Project, screens: list[dict[str, Any]]) -> dict[str, str]:
    """The fonts some screens use (and the project's default fonts, which any text may fall
    back on), by "ui:" folder: the folders (those that are there)."""
    out = {}
    fonts = [font for s in screens for font in fonts_of(s.get("screen", s))]
    for font in [*fonts, *default_fonts_used(project)]:
        if (folder := font_folder(project, font)) is not None:
            out[font] = str(folder)
    return out


# The project-wide default fonts (the Project Page's), kept in the game settings as "fonts":
# {"captions": ..., "text": ..., "entries": ..., "values": ...}, each "" (Inconsolata),
# "OpenDyslexic" or an Asset Library font ("ui:<folder>").
DEFAULT_FONTS = {
    "captions": ("Menu captions", "The text on buttons, check boxes and option buttons"),
    "text": ("Menu text", "Text on screens"),
    "entries": ("Entry boxes", "Text boxes, text areas and lists"),
    "values": ("Status values", "The HUD's numbers: a stat's value, a score, a count"),
}


def default_fonts(project: Project) -> dict[str, str]:
    """The default fonts that are set (a key left out is Midgard's own)."""
    fonts = game_settings(project).get("fonts")
    if not isinstance(fonts, dict):
        return {}
    return {k: v for k, v in fonts.items() if k in DEFAULT_FONTS and isinstance(v, str) and v}


def default_fonts_used(project: Project) -> list[str]:
    """The Asset Library fonts the default fonts name (each once)."""
    out: list[str] = []
    for font in default_fonts(project).values():
        if font.startswith(IMAGE_PREFIX) and font not in out:
            out.append(font)
    return out


def images_of(screen: dict[str, Any]) -> list[str]:
    """The pictures a screen shows (each once)."""
    out: list[str] = []

    def add(image: Any) -> None:
        if isinstance(image, str) and image and image not in out:
            out.append(image)
    if not isinstance(screen, dict):
        return out
    add(screen.get("image"))
    for e in screen.get("elements", []):
        if isinstance(e, dict):
            add(e.get("image"))
            images = e.get("images", {})
            for image in images.values() if isinstance(images, dict) else []:
                add(image)
    return out


def image_files(project: Project, screens: list[dict[str, Any]]) -> dict[str, str]:
    """The pictures some screens show, by id: their files (those that are there)."""
    files = {}
    for s in screens:
        for image in images_of(s.get("screen", s)):
            if (file := image_file(project, image)) is not None:
                files[image] = str(file)
    return files


# ---- the game's settings for its screens (the Project Page's) ---------------------------------
# Kept in the meta table (engine/scene/include/midgard/game_settings.h):
#   {"splash": "ui:...", "crosshair": "ui:...", "crosshair_views": "first" | "all" | "none",
#    "crosshair_size": 32, "pointer": "ui:...", "menu_music": "<playlist id>"}
SETTINGS_KEY = "game.settings"
CROSSHAIR_VIEWS = {"first": "In first person", "all": "In every view", "none": "Never"}
SETTING_PICTURES = ("crosshair", "pointer")


def game_settings(project: Project) -> dict[str, Any]:
    with project.connect() as con:
        row = con.execute("SELECT value FROM meta WHERE key = ?", (SETTINGS_KEY,)).fetchone()
    try:
        settings = json.loads(row[0]) if row else {}
    except ValueError:
        settings = {}
    return settings if isinstance(settings, dict) else {}


def save_game_settings(project: Project, settings: dict[str, Any]) -> None:
    with project.connect() as con:
        con.execute("DELETE FROM meta WHERE key = ?", (SETTINGS_KEY,))
        if settings:
            con.execute("INSERT INTO meta (key, value) VALUES (?, ?)",
                        (SETTINGS_KEY, json.dumps(settings)))
    project.game_settings_changed.emit()


def settings_images(settings: dict[str, Any]) -> list[str]:
    """The pictures the game's settings use (the splash, crosshair and pointer)."""
    return [settings[k] for k in SETTING_PICTURES
            if isinstance(settings.get(k), str) and settings[k].startswith(IMAGE_PREFIX)]


def settings_problems(project: Project) -> list[str]:
    """The game settings' pictures that aren't there, and a menu music playlist that's gone."""
    from . import music
    settings = game_settings(project)
    names = {"crosshair": "crosshair", "pointer": "menu pointer"}
    found = []
    for key in SETTING_PICTURES:
        image = settings.get(key, "")
        if image and image_file(project, image) is None:
            found.append(f"The {names[key]} picture '{str(image)[3:]}' isn't in the project; "
                         "the game goes without it.")
    for key, font in default_fonts(project).items():
        if font.startswith(IMAGE_PREFIX) and not font_files(project, font):
            found.append(f"The default font for {DEFAULT_FONTS[key][0].lower()} "
                         f"'{font[len(IMAGE_PREFIX):]}' isn't in the project (or holds no .ttf "
                         "or .otf); the game uses Inconsolata there.")
        elif font and not font.startswith(IMAGE_PREFIX) and font not in BUILT_IN_FONTS:
            found.append(f"The default font for {DEFAULT_FONTS[key][0].lower()} is '{font}', "
                         "which Midgard doesn't have; the game uses Inconsolata there.")
    playlist = settings.get("menu_music", "")
    if playlist and music.load(project, playlist) is None:
        found.append(f"The menu music playlist '{playlist}' isn't in the project; menus are "
                     "quiet.")
    return found


class SetGameSettingsCommand(QUndoCommand):
    """The Project Page's game settings, before and after."""

    def __init__(self, project: Project, new: dict, label: str):
        super().__init__(label)
        self.project = project
        self.old, self.new = game_settings(project), copy.deepcopy(new)

    def redo(self) -> None:
        save_game_settings(self.project, self.new)

    def undo(self) -> None:
        save_game_settings(self.project, self.old)


def has_table(project: Project) -> bool:
    with project.connect() as con:
        return con.execute(
            "SELECT 1 FROM sqlite_master WHERE name = 'screen'").fetchone() is not None


def load_all(project: Project) -> list[dict[str, Any]]:
    """Every screen, in order: {"id", "name", "screen"} (none before migration 21)."""
    if not has_table(project):
        return []
    with project.connect() as con:
        rows = con.execute("SELECT id, name, screen FROM screen ORDER BY position, name")
        return [{"id": i, "name": n, "screen": json.loads(s)} for i, n, s in rows]


def load(project: Project, screen_id: str) -> dict[str, Any] | None:
    return next((s for s in load_all(project) if s["id"] == screen_id), None)


def save_all(project: Project, screens: list[dict[str, Any]]) -> None:
    """The screens, exactly these, in this order."""
    with project.connect() as con:
        con.execute("DELETE FROM screen")
        con.executemany("INSERT INTO screen (id, name, position, screen) VALUES (?, ?, ?, ?)",
                        [(s["id"], s["name"], i, json.dumps(s["screen"]))
                         for i, s in enumerate(screens)])
    project.screens_changed.emit("")


def new_id(taken: set[str], name: str, prefix: str = "scr_") -> str:
    """An id for something named `name`, unlike those taken."""
    stem = prefix + (re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_") or "screen")
    sid, n = stem, 2
    while sid in taken:
        sid, n = f"{stem}_{n}", n + 1
    return sid


def element_id(screen: dict[str, Any], kind: str) -> str:
    """An id for a new element of a kind: button, button_2..."""
    taken = {e.get("id") for e in screen.get("elements", [])}
    eid, n = kind, 2
    while eid in taken:
        eid, n = f"{kind}_{n}", n + 1
    return eid


def children(screen: dict[str, Any], parent: str) -> list[dict[str, Any]]:
    return [e for e in screen.get("elements", []) if e.get("parent", "") == parent]


def descendants(screen: dict[str, Any], element: str) -> set[str]:
    """An element and everything inside it (a panel's parts, theirs...)."""
    found = {element}
    grew = True
    while grew:
        grew = False
        for e in screen.get("elements", []):
            if e.get("parent", "") in found and e["id"] not in found:
                found.add(e["id"])
                grew = True
    return found


def _colour(value: Any) -> bool:
    return isinstance(value, list) and len(value) in (3, 4) and all(
        isinstance(v, int | float) and not isinstance(v, bool) for v in value)


def standard_ids() -> set[str]:
    """The ids the ready-made screens get (scr_title, scr_settings...): a button that opens one
    the game has deleted does nothing, and isn't a problem."""
    return {new_id(set(), name) for name, _ in TEMPLATES.values()}


def problems_of(screen: Any, screen_ids: set[str] | None = None) -> list[str]:
    """What's wrong with a screen, in plain words (as the engine refuses it, and an Open
    button whose screen isn't there)."""
    if not isinstance(screen, dict):
        return ["isn't a set of settings"]
    found = []
    if screen.get("role", "") not in ROLES:
        found.append(f"it has an unknown role '{screen.get('role')}'")
    if screen.get("role") == "portal" and not any(
            isinstance(e, dict) and e.get("kind") == "list" for e in screen.get("elements", [])):
        found.append("it's a portal menu without a List: the player can't choose where to go")
    for key in ("modal", "pauses"):
        if key in screen and not isinstance(screen[key], bool):
            found.append(f"'{key}' isn't true or false")
    if "background" in screen and screen["background"] is not None and \
            not _colour(screen["background"]):
        found.append("its background isn't a colour")
    if screen.get("image") and (not isinstance(screen["image"], str) or
                                not screen["image"].startswith(IMAGE_PREFIX)):
        found.append("its picture isn't one from the Asset Library's GUI section")
    elements = screen.get("elements", [])
    if not isinstance(elements, list):
        return found + ["its elements aren't a list"]
    ids: set[str] = set()
    panels: set[str] = set()
    for e in elements:
        if not isinstance(e, dict) or not e.get("id"):
            found.append("has an element without an id")
            continue
        name = f"element '{e['id']}'"
        if e["id"] in ids:
            found.append(f"has two elements called '{e['id']}'")
        ids.add(e["id"])
        kind = e.get("kind", "text")
        if kind not in KINDS:
            found.append(f"{name} has an unknown kind '{kind}'")
        if e.get("anchor", "top_left") not in ANCHORS:
            found.append(f"{name} has an unknown anchor '{e.get('anchor')}'")
        if e.get("parent") and e["parent"] not in panels:
            found.append(f"{name} is inside '{e['parent']}', which isn't a panel before it")
        for key in ("x", "y", "w", "h", "min", "max", "step"):
            v = e.get(key, 0)
            if isinstance(v, bool) or not isinstance(v, int | float) or not math.isfinite(v):
                found.append(f"{name}'s '{key}' isn't a number")
        action = e.get("action", {}).get("do", "none") if isinstance(e.get("action"), dict) \
            else "none"
        if action not in ACTIONS:
            found.append(f"{name} has an unknown action '{action}'")
        if action == "open":
            target = e["action"].get("screen", "")
            if not target:
                found.append(f"{name} opens a screen but doesn't say which")
            elif (screen_ids is not None and target not in screen_ids and
                  target not in standard_ids()):  # (a menu of the game's own, deleted: inert)
                found.append(f"{name} opens '{target}', which isn't a screen")
        if kind == "slider" and isinstance(e.get("max", 1), int | float) and \
                isinstance(e.get("min", 0), int | float) and e.get("max", 1) <= e.get("min", 0):
            found.append(f"{name}'s most isn't above its least")
        image = e.get("image", "")
        if image and (not isinstance(image, str) or not image.startswith(IMAGE_PREFIX)):
            found.append(f"{name}'s picture isn't one from the Asset Library's GUI section")
        images = e.get("images", {})
        if not isinstance(images, dict):
            found.append(f"{name}'s pictures aren't a set of pictures")
        else:
            for state, picture in images.items():
                if state not in STATES.get(kind, []):
                    found.append(f"{name} is a {KINDS.get(kind, kind).lower()}, which has no "
                                 f"'{state}' picture")
                elif not isinstance(picture, str) or not picture.startswith(IMAGE_PREFIX):
                    found.append(f"{name}'s '{state}' picture isn't one from the Asset "
                                 "Library's GUI section")
        font = e.get("style", {}).get("font", "") if isinstance(e.get("style"), dict) else ""
        if font and font not in BUILT_IN_FONTS and (not isinstance(font, str) or
                                                    not font.startswith(IMAGE_PREFIX)):
            found.append(f"{name} has the font '{font}', which isn't Midgard's or the Asset "
                         "Library's")
        if "enabled" in e and not isinstance(e["enabled"], bool):
            found.append(f"{name}'s 'enabled' isn't true or false")
        if "look" in e and not isinstance(e["look"], str):
            found.append(f"{name}'s 'look' isn't an interface design's element (or \"none\")")
        if "scroll" in e and not isinstance(e["scroll"], bool):
            found.append(f"{name}'s 'scroll' isn't true or false")
        if "editable" in e and not isinstance(e["editable"], bool):
            found.append(f"{name}'s 'editable' isn't true or false")
        lines = e.get("lines", 1)
        if isinstance(lines, bool) or not isinstance(lines, int | float) or not 1 <= lines <= 20:
            found.append(f"{name}'s 'lines' isn't a number from 1 to 20")
        binds = e.get("binds", "")
        if binds and not ((kind == "slider" and isinstance(binds, str) and
                           binds.startswith("volume:") and binds[7:] in BUSES) or
                          (kind == "button" and isinstance(binds, str) and
                           SLOT_PATTERN.match(binds)) or
                          (kind in PORTAL_BINDS and binds == PORTAL_BINDS[kind][0]) or
                          (kind == "check" and binds in CHECK_BINDS) or
                          binds in [b for b, _label in WORLD_BINDS.get(kind, [])]):
            found.append(f"{name} can't be tied to '{binds}' (a slider to a volume, a button "
                         "to a key)")
        if kind == "panel":
            panels.add(e["id"])
    return found


# The kinds of the design's elements each kind of screen element can be drawn as.
DESIGN_TYPES = {"button": ("button", "tab"), "panel": ("panel", "canvas"),
                "field": ("textentry", "textarea"), "list": ("list",), "check": ("checkbox",),
                "option": ("radio", "tab"), "slider": ("slider",)}


def look_problems(project: Project, screen: dict[str, Any]) -> list[str]:
    """Elements that name an interface design's element ("look") the project's design doesn't
    have, or that name one when the project uses no design. They are drawn in Midgard's own
    look."""
    from . import ui_baker, ui_designs
    looks = {e["id"]: (e["look"], e.get("kind", "panel"))
             for e in screen["screen"].get("elements", [])
             if isinstance(e, dict) and isinstance(e.get("look"), str)
             and e["look"] not in ("", "none") and isinstance(e.get("id"), str)}
    if not looks:
        return []
    who = f"Screen '{screen['name']}'"
    design_id = ui_baker.configured_design(project)
    if not design_id:
        return [f"{who}: '{element}' asks for the interface design's '{look}', but the project "
                "uses no design (its 'ui_design' setting); it is drawn in Midgard's own look."
                for element, (look, _kind) in looks.items()]
    try:
        info = ui_designs.design_info(project, design_id)
    except ui_designs.DesignError:
        info = None
    if info is None:   # (the cook says the design itself is missing or damaged)
        return []
    return [f"{who}: '{element}' asks for '{look}', which the design '{info.name}' doesn't have "
            "(or isn't a kind of element this one can be); it is drawn in Midgard's own look."
            for element, (look, kind) in looks.items()
            if info.elements.get(look, {}).get("type") not in DESIGN_TYPES.get(kind, ())]


def problems(project: Project) -> list[str]:
    """Every screen's problems, and names given twice."""
    screens = load_all(project)
    ids = {s["id"] for s in screens}
    found = [f"Screen '{s['name']}' {p}." for s in screens
             for p in problems_of(s["screen"], ids)]
    from . import input_actions
    for s in screens:
        for e in s["screen"].get("elements", []):
            text = e.get("text", "") if isinstance(e, dict) else ""
            for name in input_actions.unknown_prompts(project, text) if isinstance(text, str) \
                    else []:
                found.append(f"Screen '{s['name']}': '{e.get('id')}' shows {{{name}}}, which "
                             "isn't one of the game's actions (the Input editor's); it shows as "
                             "written.")
        found += look_problems(project, s)
        for font in fonts_of(s["screen"]):
            if not font_files(project, font):
                found.append(f"Screen '{s['name']}' uses the font '{font[3:]}', which isn't in "
                             "the project; its text shows in the default font.")
        for image in images_of(s["screen"]):
            if image.startswith(IMAGE_PREFIX) and image_file(project, image) is None:
                found.append(f"Screen '{s['name']}' shows the picture "
                             f"'{image[len(IMAGE_PREFIX):]}', which isn't in the project; it "
                             "is drawn without it.")
            elif Path(image).suffix.lower() not in IMAGE_SUFFIXES:
                found.append(f"Screen '{s['name']}' shows '{image[len(IMAGE_PREFIX):]}': "
                             "screens show PNG and JPEG pictures only.")
    seen: set[str] = set()
    roles: dict[str, str] = {}
    for s in screens:
        if s["name"].strip().lower() in seen:
            found.append(f"Two screens are called '{s['name']}'.")
        seen.add(s["name"].strip().lower())
        role = s["screen"].get("role", "")
        if role and role in roles:
            found.append(f"Screens '{roles[role]}' and '{s['name']}' are both the "
                         f"{ROLES.get(role, role).split(' (')[0].lower()}: only the first is "
                         "used.")
        roles.setdefault(role, s["name"])
    return found


def live_message(project: Project) -> list[dict[str, Any]]:
    """The screens for the running game (the live link's screens.put)."""
    return load_all(project)


class SetScreensCommand(QUndoCommand):
    """The Menu editor's edits: every screen, before and after. Edits of one field (typing,
    dragging) merge."""

    ID = 0x5C4E

    def __init__(self, project: Project, old: list[dict], new: list[dict], label: str,
                 merge_key: str = ""):
        super().__init__(label)
        self.project = project
        self.old, self.new = copy.deepcopy(old), copy.deepcopy(new)
        self.merge_key = merge_key

    def id(self) -> int:
        return self.ID

    def mergeWith(self, other: QUndoCommand) -> bool:
        if not isinstance(other, SetScreensCommand) or not self.merge_key or \
                other.merge_key != self.merge_key:
            return False
        self.new = copy.deepcopy(other.new)
        return True

    def redo(self) -> None:
        save_all(self.project, self.new)

    def undo(self) -> None:
        save_all(self.project, self.old)
