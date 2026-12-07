# SPDX-License-Identifier: Apache-2.0
"""The Project Page's New World options and Difficulty levels (milestone 6.2).

Both live in the game settings (menus.game_settings, the meta table's "game.settings"):

    "new_world": {"shapes": [...], "size_min": m, "size_max": m, "seed": true}
    "difficulties": [{"id", "name", "damage_taken", "damage_dealt", "survival_scale",
                      "values": {name: number}}],
    "difficulty": "normal"

(midgard/game_settings.h reads them.) Each change is one undo step.
"""
from __future__ import annotations

import copy
import re
from typing import Any

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QCheckBox,
    QComboBox,
    QFormLayout,
    QHBoxLayout,
    QHeaderView,
    QInputDialog,
    QLabel,
    QPushButton,
    QSpinBox,
    QTableWidget,
    QTableWidgetItem,
    QVBoxLayout,
    QWidget,
)

from .. import menus
from ..project import Project

SHAPES = {"bounded_area": "Bounded area", "flat_cylinder": "Flat-wrap cylinder",
          "curved_cylinder": "Inside a cylinder", "sphere_outside": "Planet",
          "sphere_inside": "Hollow world"}
# The three a game starts with, when asked for: (id, name, damage taken, dealt, survival).
STANDARD_LEVELS = [("easy", "Easy", 0.5, 1.5, 0.5), ("normal", "Normal", 1.0, 1.0, 1.0),
                   ("hard", "Hard", 1.5, 0.75, 1.5)]
SCALES = [("damage_taken", "Damage taken ×"), ("damage_dealt", "Damage dealt ×"),
          ("survival_scale", "Hunger and thirst ×")]


def levels(settings: dict[str, Any]) -> list[dict[str, Any]]:
    """The game's difficulty levels (copies), each with every scale and its values."""
    out = []
    for level in settings.get("difficulties", []):
        if not isinstance(level, dict) or not isinstance(level.get("id"), str):
            continue
        level = copy.deepcopy(level)
        level.setdefault("name", level["id"])
        for key, _label in SCALES:
            level[key] = float(level.get(key, 1.0))
        if not isinstance(level.get("values"), dict):
            level["values"] = {}
        out.append(level)
    return out


def value_names(all_levels: list[dict[str, Any]]) -> list[str]:
    """The designer's own numbers, each once, in the order first seen."""
    names: list[str] = []
    for level in all_levels:
        for name in level["values"]:
            if name not in names:
                names.append(name)
    return names


def new_id(name: str, taken: set[str]) -> str:
    """An id from a level's name ("Very Hard": "very_hard"), not one already taken."""
    base = re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_") or "level"
    out, n = base, 2
    while out in taken:
        out, n = f"{base}_{n}", n + 1
    return out


def with_levels(settings: dict[str, Any], all_levels: list[dict[str, Any]],
                default: str | None = None) -> dict[str, Any]:
    """The settings with these levels (none: the key goes), and the default kept to one of
    them."""
    out = copy.deepcopy(settings)
    if all_levels:
        out["difficulties"] = all_levels
    else:
        out.pop("difficulties", None)
    ids = [level["id"] for level in all_levels]
    chosen = out.get("difficulty") if default is None else default
    if chosen in ids and chosen != ids[0]:
        out["difficulty"] = chosen
    else:
        out.pop("difficulty", None)  # (none: the first)
    return out


def with_new_world(settings: dict[str, Any], shapes: list[str], size_min: int, size_max: int,
                   seed: bool) -> dict[str, Any]:
    """The settings with these New World options (as allowed by default: the key goes)."""
    out = copy.deepcopy(settings)
    options: dict[str, Any] = {}
    if shapes:
        options["shapes"] = [s for s in SHAPES if s in shapes]
    if size_min > 0:
        options["size_min"] = size_min
    if size_max > 0:
        options["size_max"] = size_max
    if not seed:
        options["seed"] = False
    if options:
        out["new_world"] = options
    else:
        out.pop("new_world", None)
    return out


class NewWorldOptions(QWidget):
    """Which home world shapes a player's New World may choose, its least and most size, and
    whether the seed is shown."""

    def __init__(self, parent: QWidget | None = None):
        super().__init__(parent)
        self.project: Project | None = None
        self.shapes: dict[str, QCheckBox] = {}
        shape_row = QHBoxLayout()
        for key, label in SHAPES.items():
            box = QCheckBox(label)
            box.setToolTip("A player may choose this shape for the home world (where its "
                           "World Type allows it). None ticked: any the World Type allows")
            box.toggled.connect(self._changed)
            self.shapes[key] = box
            shape_row.addWidget(box)
        shape_row.addStretch()
        self.size_min = QSpinBox(minimum=0, maximum=200_000, singleStep=500, suffix=" m")
        self.size_max = QSpinBox(minimum=0, maximum=200_000, singleStep=500, suffix=" m")
        for box, which in ((self.size_min, "least"), (self.size_max, "most")):
            box.setSpecialValueText("As the World Type allows")
            box.setMinimumWidth(190)
            box.setToolTip(f"The {which} size a player may choose (a bounded area's width, a "
                           "flat cylinder's distance round, else the radius)")
            box.editingFinished.connect(self._changed)
        self.seed = QCheckBox("Show the seed (players can type one in to get the same world)")
        self.seed.setToolTip("Off: every new world gets a new seed, and players don't see it")
        self.seed.toggled.connect(self._changed)
        form = QFormLayout(self)
        form.setContentsMargins(0, 0, 0, 0)
        note = QLabel("What a player chooses when they make a <b>New World</b>. It changes the "
                      "home world: the World Type of the scene a new game starts in.")
        note.setWordWrap(True)
        form.addRow(note)
        form.addRow("Shapes", shape_row)
        form.addRow("Least size", self.size_min)
        form.addRow("Most size", self.size_max)
        form.addRow("Seed", self.seed)

    def set_project(self, project: Project | None) -> None:
        self.project = project
        self.refresh()

    def refresh(self) -> None:
        if self.project is None:
            return
        options = menus.game_settings(self.project).get("new_world", {})
        if not isinstance(options, dict):
            options = {}
        chosen = options.get("shapes", [])
        widgets = [*self.shapes.values(), self.size_min, self.size_max, self.seed]
        for w in widgets:
            w.blockSignals(True)
        for key, box in self.shapes.items():
            box.setChecked(key in chosen)
        self.size_min.setValue(int(options.get("size_min", 0)))
        self.size_max.setValue(int(options.get("size_max", 0)))
        self.seed.setChecked(bool(options.get("seed", True)))
        for w in widgets:
            w.blockSignals(False)

    def _changed(self, *_args) -> None:
        if self.project is None:
            return
        settings = menus.game_settings(self.project)
        low, high = self.size_min.value(), self.size_max.value()
        if low and high and high < low:
            low, high = high, low
        new = with_new_world(settings, [k for k, b in self.shapes.items() if b.isChecked()],
                             low, high, self.seed.isChecked())
        if new != settings:
            self.project.undo_stack.push(
                menus.SetGameSettingsCommand(self.project, new, "Set the New World options"))
        else:
            self.refresh()


class DifficultyEditor(QWidget):
    """The game's difficulty levels: a row each, with how much damage the player takes and
    deals, how fast hunger and thirst drain, and the designer's own numbers (a column each);
    and the level new worlds start at."""

    def __init__(self, parent: QWidget | None = None):
        super().__init__(parent)
        self.project: Project | None = None
        self._levels: list[dict[str, Any]] = []
        self._names: list[str] = []
        self.table = QTableWidget(0, 0)
        self.table.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeMode.Interactive)
        self.table.verticalHeader().setVisible(False)
        self.table.setMinimumHeight(140)
        self.table.setToolTip("Double-click a cell to change it. 1 is as the game is made; 2 "
                              "doubles it, 0.5 halves it")
        self.table.itemChanged.connect(self._edited)
        self.default = QComboBox()
        self.default.setToolTip("The level a new world starts at (New World can choose another)")
        self.default.activated.connect(self._default_chosen)
        self.standard = QPushButton("Add Easy, Normal and Hard")
        self.standard.clicked.connect(self.add_standard)
        add = QPushButton("Add Level")
        add.clicked.connect(self.add_level)
        self.remove = QPushButton("Remove Level")
        self.remove.clicked.connect(self.remove_level)
        add_number = QPushButton("Add Number…")
        add_number.setToolTip("A number of your own for every level (loot, enemy health…), "
                              "for scripts: midgard.difficulty.value(\"loot\")")
        add_number.clicked.connect(self.add_number)
        self.remove_number = QPushButton("Remove Number")
        self.remove_number.setToolTip("Removes the number whose column is selected")
        self.remove_number.clicked.connect(self.remove_selected_number)
        buttons = QHBoxLayout()
        for b in (self.standard, add, self.remove, add_number, self.remove_number):
            buttons.addWidget(b)
        buttons.addStretch()
        self.empty = QLabel("No levels: the game plays at Midgard's Normal (everything × 1).")
        default_row = QHBoxLayout()
        default_row.addWidget(QLabel("New worlds start at"))
        default_row.addWidget(self.default)
        default_row.addStretch()
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        note = QLabel("Each level changes how hard the game is. <b>Damage taken</b> multiplies "
                      "what <code>midgard.stats.damage</code> takes off; <b>Hunger and "
                      "thirst</b> multiplies how fast stats that drain by themselves drain; "
                      "<b>Damage dealt</b> and your own numbers are for your scripts "
                      "(<code>midgard.difficulty</code>).")
        note.setWordWrap(True)
        layout.addWidget(note)
        layout.addWidget(self.empty)
        layout.addWidget(self.table)
        layout.addLayout(buttons)
        layout.addLayout(default_row)

    def set_project(self, project: Project | None) -> None:
        self.project = project
        self.refresh()

    # ---- showing ------------------------------------------------------------------------
    def refresh(self) -> None:
        if self.project is None:
            return
        settings = menus.game_settings(self.project)
        self._levels = levels(settings)
        self._names = value_names(self._levels)
        headers = ["Name", *[label for _k, label in SCALES], *self._names]
        self.table.blockSignals(True)
        self.table.clear()
        self.table.setColumnCount(len(headers))
        self.table.setHorizontalHeaderLabels(headers)
        self.table.setRowCount(len(self._levels))
        for row, level in enumerate(self._levels):
            self.table.setItem(row, 0, QTableWidgetItem(level["name"]))
            numbers = [level[k] for k, _label in SCALES] + \
                [level["values"].get(n, 0.0) for n in self._names]
            for col, number in enumerate(numbers, start=1):
                item = QTableWidgetItem(_number_text(number))
                item.setTextAlignment(Qt.AlignmentFlag.AlignRight |
                                      Qt.AlignmentFlag.AlignVCenter)
                self.table.setItem(row, col, item)
        self.table.resizeColumnsToContents()
        self.table.blockSignals(False)
        has = bool(self._levels)
        self.table.setVisible(has)
        self.empty.setVisible(not has)
        self.standard.setVisible(not has)
        self.remove.setEnabled(has)
        self.remove_number.setEnabled(bool(self._names))
        self.default.clear()
        for level in self._levels:
            self.default.addItem(level["name"], level["id"])
        chosen = settings.get("difficulty", self._levels[0]["id"] if has else "")
        self.default.setCurrentIndex(max(0, self.default.findData(chosen)))
        self.default.setEnabled(has)

    # ---- changing -----------------------------------------------------------------------
    def _push(self, all_levels: list[dict[str, Any]], label: str,
              default: str | None = None) -> None:
        if self.project is None:
            return
        settings = menus.game_settings(self.project)
        new = with_levels(settings, all_levels, default)
        if new != settings:
            self.project.undo_stack.push(menus.SetGameSettingsCommand(self.project, new, label))
        else:
            self.refresh()

    def _edited(self, item: QTableWidgetItem) -> None:
        row, col = item.row(), item.column()
        if row >= len(self._levels):
            return
        all_levels = copy.deepcopy(self._levels)
        level = all_levels[row]
        text = item.text().strip()
        if col == 0:
            if not text:
                self.refresh()
                return
            level["name"] = text
            self._push(all_levels, f"Rename the level '{text}'")
            return
        try:
            number = float(text)
        except ValueError:
            self.refresh()  # (not a number: as it was)
            return
        if col <= len(SCALES):
            key, label = SCALES[col - 1]
            level[key] = min(max(number, 0.0), 100.0)
            self._push(all_levels, f"Set {level['name']}'s {label.rstrip(' ×').lower()}")
        else:
            name = self._names[col - 1 - len(SCALES)]
            level["values"][name] = number
            self._push(all_levels, f"Set {level['name']}'s {name}")

    def _default_chosen(self, _index: int) -> None:
        self._push(copy.deepcopy(self._levels), "Set the level new worlds start at",
                   self.default.currentData())

    def add_standard(self) -> None:
        all_levels = [{"id": i, "name": n, "damage_taken": t, "damage_dealt": d,
                       "survival_scale": s, "values": {}} for i, n, t, d, s in STANDARD_LEVELS]
        self._push(all_levels, "Add Easy, Normal and Hard", "normal")

    def add_level(self) -> None:
        all_levels = copy.deepcopy(self._levels)
        names = {level["name"] for level in all_levels}
        name, n = "New Level", 2
        while name in names:
            name, n = f"New Level {n}", n + 1
        all_levels.append({"id": new_id(name, {level["id"] for level in all_levels}),
                           "name": name, "damage_taken": 1.0, "damage_dealt": 1.0,
                           "survival_scale": 1.0,
                           "values": {v: 0.0 for v in self._names}})
        self._push(all_levels, "Add a difficulty level")

    def remove_level(self) -> None:
        row = self.table.currentRow()
        if not 0 <= row < len(self._levels):
            row = len(self._levels) - 1
        if row < 0:
            return
        all_levels = copy.deepcopy(self._levels)
        gone = all_levels.pop(row)
        self._push(all_levels, f"Remove the level '{gone['name']}'")

    def add_number(self, name: str | None = None) -> None:
        if name is None:
            name, ok = QInputDialog.getText(self, "Add Number",
                                            "Its name (scripts ask for it by this name):")
            if not ok:
                return
        name = name.strip()
        if not name or name in self._names or not self._levels:
            return
        all_levels = copy.deepcopy(self._levels)
        for level in all_levels:
            level["values"][name] = 1.0
        self._push(all_levels, f"Add the number '{name}'")

    def remove_selected_number(self) -> None:
        col = self.table.currentColumn() - 1 - len(SCALES)
        if not 0 <= col < len(self._names):
            col = len(self._names) - 1
        if col < 0:
            return
        name = self._names[col]
        all_levels = copy.deepcopy(self._levels)
        for level in all_levels:
            level["values"].pop(name, None)
        self._push(all_levels, f"Remove the number '{name}'")


def _number_text(number: float) -> str:
    return f"{number:g}"
