# SPDX-License-Identifier: Apache-2.0
"""The Project Page's Saves options (milestone 6.3 step 4).

They live in the game settings (menus.game_settings, the meta table's "game.settings"):

    "saves": {"autosave_room_change": true, "autosave_quit": true, "autosave_minutes": 5,
              "keep_autosaves": 3, "quicksave": true, "manual_slots": 10, "thumbnails": true,
              "format": 1, "oldest": 1,
              "migrations": [{"from": 1, "steps": [{"do": "rename", "name": "a", "to": "b"},
                                                   {"do": "default", "name": "c", "value": 0},
                                                   {"do": "drop", "name": "d"},
                                                   {"do": "script"}]}]}

(midgard/game_settings.h reads them, and clamps them; midgard/save_migrate.h says what the steps
do.) A setting left at its default is not written, so the key goes when everything is default.
Each change is one undo step. problems() is what the cook says is wrong with them.
"""
from __future__ import annotations

import copy
import json
from typing import Any

from PySide6.QtWidgets import (
    QCheckBox,
    QComboBox,
    QFormLayout,
    QHBoxLayout,
    QHeaderView,
    QLabel,
    QPushButton,
    QSpinBox,
    QTableWidget,
    QTableWidgetItem,
    QWidget,
)

from .. import menus
from ..project import Project

DEFAULTS: dict[str, Any] = {
    "autosave_room_change": True, "autosave_quit": True, "autosave_minutes": 5,
    "keep_autosaves": 3, "quicksave": True, "manual_slots": 10, "thumbnails": True,
    "format": 1, "oldest": 1,
}
LIMITS = {"autosave_minutes": (0, 120), "keep_autosaves": (1, 20), "manual_slots": (0, 100),
          "format": (1, 1000), "oldest": (1, 1000)}
STEPS = {"rename": "Rename a saved name", "default": "Give a name a value if it has none",
         "drop": "Remove a saved name", "script": "Run migrations.py (scripts/)"}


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
    out["oldest"] = min(out["oldest"], out["format"])
    return out


def migrations(settings: dict[str, Any]) -> list[dict[str, Any]]:
    """The migrations in these settings: {"from": n, "steps": [{"do", "name", "to", "value"}]},
    those that are well formed."""
    raw = settings.get("saves", {})
    found = raw.get("migrations", []) if isinstance(raw, dict) else []
    out = []
    for m in found if isinstance(found, list) else []:
        if isinstance(m, dict) and isinstance(m.get("from"), int) and not isinstance(
                m["from"], bool) and isinstance(m.get("steps", []), list):
            out.append({"from": m["from"], "steps": [x for x in m.get("steps", [])
                                                     if isinstance(x, dict)]})
    return out


def flat_steps(settings: dict[str, Any]) -> list[tuple[int, dict[str, Any]]]:
    """Every step with the format it takes a save from, in order."""
    return [(m["from"], step) for m in migrations(settings) for step in m["steps"]]


def grouped(steps: list[tuple[int, dict[str, Any]]]) -> list[dict[str, Any]]:
    """Steps by the format they start from (each format's in the order given), formats in order."""
    by_format: dict[int, list[dict[str, Any]]] = {}
    for start, step in steps:
        by_format.setdefault(start, []).append(step)
    return [{"from": f, "steps": by_format[f]} for f in sorted(by_format)]


def with_saves(settings: dict[str, Any], options: dict[str, Any],
               steps: list[dict[str, Any]] | None = None) -> dict[str, Any]:
    """The settings with these save options (only those that aren't the default are kept) and
    migrations (None: as they are)."""
    out = copy.deepcopy(settings)
    changed = {k: v for k, v in options.items() if k in DEFAULTS and v != DEFAULTS[k]}
    kept = migrations(settings) if steps is None else steps
    if kept:
        changed["migrations"] = kept
    if changed:
        out["saves"] = changed
    else:
        out.pop("saves", None)
    return out


def problems(project: Project) -> list[str]:
    """What the cook says about the save options: no way to save, and migrations that don't
    reach from the oldest format to the current one."""
    settings = menus.game_settings(project)
    o = saves(settings)
    found = []
    if not (o["autosave_room_change"] or o["autosave_quit"] or o["autosave_minutes"] or
            o["quicksave"] or o["manual_slots"]):
        found.append("Saves: nothing saves the game (no autosave, quick save or save slots).")
    if o["format"] > 1 or settings.get("saves", {}).get("migrations"):
        have = {m["from"] for m in migrations(settings)}
        for f in range(o["oldest"], o["format"]):
            if f not in have:
                found.append(f"Saves: a save of format {f} can't be brought forward: no "
                             f"migration from {f} to {f + 1}. (Raise 'Oldest format' if the "
                             "game no longer loads them.)")
        for f in sorted(have):
            if f >= o["format"] or f < 1:
                found.append(f"Saves: a migration from format {f} is not below the save format "
                             f"{o['format']}, so it never runs.")
    script = project.root / "scripts" / "migrations.py"
    for start, step in flat_steps(settings):
        kind = step.get("do")
        where = f"Saves: format {start} to {start + 1}, "
        if kind not in STEPS:
            found.append(where + f"'{kind}' isn't a step.")
        elif kind == "rename" and not (step.get("name") and step.get("to")):
            found.append(where + "a Rename needs a name and a new name.")
        elif kind == "rename" and str(step["name"]).endswith("/") != str(step["to"]).endswith("/"):
            found.append(where + "a Rename of a group of names (ending in /) needs a new name "
                         "that ends in / too.")
        elif kind in ("default", "drop") and not step.get("name"):
            found.append(where + f"a {kind.title()} needs a name.")
        elif kind == "default" and "value" not in step:
            found.append(where + "a Default needs a value.")
        elif kind == "script" and not script.is_file():
            found.append(where + "a Run step needs scripts/migrations.py with "
                         "migrate(state, from_format).")
    return found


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
        self.format = QSpinBox(minimum=1, maximum=1000)
        self.format.setToolTip("The number a save carries. Raise it when what the game saves "
                               "changes shape, and list below what to do to older saves")
        self.oldest = QSpinBox(minimum=1, maximum=1000)
        self.oldest.setToolTip("The oldest format the game promises to load: every format from "
                               "here up needs a migration, which the cook checks")
        self.steps = QTableWidget(0, 4)
        self.steps.setHorizontalHeaderLabels(["From format", "Step", "Name", "To / value"])
        self.steps.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeMode.Stretch)
        self.steps.verticalHeader().setVisible(False)
        self.steps.setMaximumHeight(170)
        self.steps.setToolTip(
            "What to do to the saved state of a save of the older format, in order, taking it to "
            "the next. A name ending in / means every name that starts with it")
        self.add_step = QPushButton("Add step")
        self.remove_step = QPushButton("Remove step")
        self.add_step.clicked.connect(self._add_step)
        self.remove_step.clicked.connect(self._remove_step)
        self.steps.itemChanged.connect(self._steps_changed)
        for box in (self.room_change, self.on_quit, self.quicksave, self.thumbnails):
            box.toggled.connect(self._changed)
        for box in (self.minutes, self.keep, self.manual, self.format, self.oldest):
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
        form.addRow("Save format", self.format)
        form.addRow("Oldest format", self.oldest)
        buttons = QHBoxLayout()
        buttons.addWidget(self.add_step)
        buttons.addWidget(self.remove_step)
        buttons.addStretch()
        form.addRow(QLabel("<b>Migrations</b>: bring a save of an older format forward when it "
                           "is loaded (a copy of it is kept first)."))
        form.addRow(self.steps)
        form.addRow(buttons)

    def set_project(self, project: Project | None) -> None:
        self.project = project
        self.refresh()

    def _widgets(self) -> list[QWidget]:
        return [self.room_change, self.on_quit, self.quicksave, self.thumbnails, self.minutes,
                self.keep, self.manual, self.format, self.oldest, self.steps]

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
        self.format.setValue(options["format"])
        self.oldest.setValue(options["oldest"])
        flat = flat_steps(menus.game_settings(self.project))
        self.steps.setRowCount(len(flat))
        for row, (start, step) in enumerate(flat):
            self.steps.setItem(row, 0, QTableWidgetItem(str(start)))
            kind = QComboBox()
            for key, label in STEPS.items():
                kind.addItem(label, key)
            kind.setCurrentIndex(max(0, kind.findData(step.get("do"))))
            kind.currentIndexChanged.connect(self._steps_changed)
            self.steps.setCellWidget(row, 1, kind)
            self.steps.setItem(row, 2, QTableWidgetItem(str(step.get("name", ""))))
            argument = step.get("to", "") if step.get("do") == "rename" else (
                json.dumps(step["value"]) if "value" in step else "")
            self.steps.setItem(row, 3, QTableWidgetItem(str(argument)))
        for w in self._widgets():
            w.blockSignals(False)

    def _table_steps(self) -> list[dict[str, Any]]:
        """The migrations the table shows (rows by the format they start from)."""
        rows = []
        for row in range(self.steps.rowCount()):
            start_item = self.steps.item(row, 0)
            kind = self.steps.cellWidget(row, 1)
            name = (self.steps.item(row, 2).text() if self.steps.item(row, 2) else "").strip()
            arg = (self.steps.item(row, 3).text() if self.steps.item(row, 3) else "").strip()
            try:
                start = max(1, int(start_item.text())) if start_item else 1
            except ValueError:
                start = 1
            key = kind.currentData() if isinstance(kind, QComboBox) else "rename"
            step: dict[str, Any] = {"do": key}
            if key in ("rename", "default", "drop"):
                step["name"] = name
            if key == "rename":
                step["to"] = arg
            if key == "default":
                try:
                    step["value"] = json.loads(arg) if arg else 0
                except ValueError:
                    step["value"] = arg  # (a plain word: kept as text)
            rows.append((start, step))
        return grouped(rows)

    def _steps_changed(self, *_args) -> None:
        self._changed(steps=self._table_steps())

    def _add_step(self) -> None:
        if self.project is None:
            return
        settings = menus.game_settings(self.project)
        flat = flat_steps(settings)
        flat.append((max(1, self.format.value() - 1), {"do": "rename", "name": "", "to": ""}))
        self._changed(steps=grouped(flat))

    def _remove_step(self) -> None:
        row = self.steps.currentRow()
        if self.project is None or row < 0:
            return
        flat = flat_steps(menus.game_settings(self.project))
        if row < len(flat):
            del flat[row]
            self._changed(steps=grouped(flat))

    def _changed(self, *_args, steps: list[dict[str, Any]] | None = None) -> None:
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
            "format": self.format.value(),
            "oldest": min(self.oldest.value(), self.format.value()),
        }, steps)
        if new != settings:
            self.project.undo_stack.push(
                menus.SetGameSettingsCommand(self.project, new, "Set the save options"))
        else:
            self.refresh()
