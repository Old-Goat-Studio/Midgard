# SPDX-License-Identifier: Apache-2.0
"""The Project Page's Saves options (milestone 6.3 step 4).

They live in the game settings (menus.game_settings, the meta table's "game.settings"):

    "saves": {"autosave_room_change": true, "autosave_quit": true, "autosave_minutes": 5,
              "keep_autosaves": 3, "quicksave": true, "manual_slots": 10, "thumbnails": true}

(midgard/game_settings.h reads them, and clamps them.) A setting left at its default is not
written, so the key goes when everything is default. Each change is one undo step.
"""
from __future__ import annotations

import copy
from typing import Any

from PySide6.QtWidgets import QCheckBox, QFormLayout, QLabel, QSpinBox, QWidget

from .. import menus
from ..project import Project

DEFAULTS: dict[str, Any] = {
    "autosave_room_change": True, "autosave_quit": True, "autosave_minutes": 5,
    "keep_autosaves": 3, "quicksave": True, "manual_slots": 10, "thumbnails": True,
}
LIMITS = {"autosave_minutes": (0, 120), "keep_autosaves": (1, 20), "manual_slots": (0, 100)}


def saves(settings: dict[str, Any]) -> dict[str, Any]:
    """The save options in these settings, every one, as the game reads them."""
    raw = settings.get("saves", {})
    out = dict(DEFAULTS)
    if not isinstance(raw, dict):
        return out
    for key, default in DEFAULTS.items():
        value = raw.get(key)
        if isinstance(default, bool):
            if isinstance(value, bool):
                out[key] = value
        elif isinstance(value, (int, float)) and not isinstance(value, bool):
            low, high = LIMITS[key]
            out[key] = int(min(max(value, low), high))
    return out


def with_saves(settings: dict[str, Any], options: dict[str, Any]) -> dict[str, Any]:
    """The settings with these save options (only those that aren't the default are kept)."""
    out = copy.deepcopy(settings)
    changed = {k: v for k, v in options.items() if k in DEFAULTS and v != DEFAULTS[k]}
    if changed:
        out["saves"] = changed
    else:
        out.pop("saves", None)
    return out


class SavesOptions(QWidget):
    """When the game saves by itself, how many saves it keeps, and whether a player may save."""

    def __init__(self, parent: QWidget | None = None):
        super().__init__(parent)
        self.project: Project | None = None
        self.room_change = QCheckBox("When the player arrives in a new scene")
        self.on_quit = QCheckBox("When the player quits")
        self.quicksave = QCheckBox("A quick save slot (one slot, overwritten each time)")
        self.thumbnails = QCheckBox("Keep a small picture of the world with each save")
        self.minutes = QSpinBox(minimum=0, maximum=120, suffix=" min")
        self.minutes.setSpecialValueText("Never")
        self.keep = QSpinBox(minimum=1, maximum=20)
        self.manual = QSpinBox(minimum=0, maximum=100)
        self.manual.setSpecialValueText("None: the player can't save")
        self.minutes.setToolTip("An autosave this often while the game is played (not while "
                                "it is paused or changing scene)")
        self.keep.setToolTip("Autosaves kept; the oldest goes when there are more")
        self.manual.setToolTip("Slots the player can save into by hand (autosaves and the "
                               "quick save are extra)")
        self.room_change.setToolTip("Saved about a second after arriving, so the picture is "
                                    "of the new scene")
        for box in (self.room_change, self.on_quit, self.quicksave, self.thumbnails):
            box.toggled.connect(self._changed)
        for box in (self.minutes, self.keep, self.manual):
            box.setMinimumWidth(190)
            box.editingFinished.connect(self._changed)
        form = QFormLayout(self)
        form.setContentsMargins(0, 0, 0, 0)
        note = QLabel("Each world keeps its own saves. The game saves by itself at these "
                      "moments; the player's Save and Load screens come from the Menu editor.")
        note.setWordWrap(True)
        form.addRow(note)
        form.addRow("Autosave", self.room_change)
        form.addRow("", self.on_quit)
        form.addRow("Autosave every", self.minutes)
        form.addRow("Autosaves kept", self.keep)
        form.addRow("Save slots", self.manual)
        form.addRow("Quick save", self.quicksave)
        form.addRow("Pictures", self.thumbnails)

    def set_project(self, project: Project | None) -> None:
        self.project = project
        self.refresh()

    def _widgets(self) -> list[QWidget]:
        return [self.room_change, self.on_quit, self.quicksave, self.thumbnails, self.minutes,
                self.keep, self.manual]

    def refresh(self) -> None:
        if self.project is None:
            return
        options = saves(menus.game_settings(self.project))
        for w in self._widgets():
            w.blockSignals(True)
        self.room_change.setChecked(options["autosave_room_change"])
        self.on_quit.setChecked(options["autosave_quit"])
        self.quicksave.setChecked(options["quicksave"])
        self.thumbnails.setChecked(options["thumbnails"])
        self.minutes.setValue(options["autosave_minutes"])
        self.keep.setValue(options["keep_autosaves"])
        self.manual.setValue(options["manual_slots"])
        for w in self._widgets():
            w.blockSignals(False)

    def _changed(self, *_args) -> None:
        if self.project is None:
            return
        settings = menus.game_settings(self.project)
        new = with_saves(settings, {
            "autosave_room_change": self.room_change.isChecked(),
            "autosave_quit": self.on_quit.isChecked(),
            "autosave_minutes": self.minutes.value(),
            "keep_autosaves": self.keep.value(),
            "quicksave": self.quicksave.isChecked(),
            "manual_slots": self.manual.value(),
            "thumbnails": self.thumbnails.isChecked(),
        })
        if new != settings:
            self.project.undo_stack.push(
                menus.SetGameSettingsCommand(self.project, new, "Set the save options"))
        else:
            self.refresh()
