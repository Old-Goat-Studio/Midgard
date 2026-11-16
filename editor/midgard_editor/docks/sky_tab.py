# SPDX-License-Identifier: Apache-2.0
"""The World Type editor's Sky tab: a world's night sky (midgard/sky.h's "sky").

Stars at night (on or off, how bright, how many), turning with the planet's day; and up to four
moons, each a row: its name, its picture (from the Asset Library's Images or GUI, each shown as
it's chosen), how big it looks, how many days it takes to go round, how far its orbit is tilted,
where it starts (new, quarter, full), and how bright it is. A moon's lit side faces the sun, so
it goes through its phases; the brightest moon up gives a little light at night.
"""
import copy
from typing import Any

from PySide6.QtCore import Signal
from PySide6.QtWidgets import (
    QCheckBox,
    QDoubleSpinBox,
    QFormLayout,
    QHBoxLayout,
    QHeaderView,
    QLabel,
    QLineEdit,
    QPushButton,
    QTableWidget,
    QVBoxLayout,
    QWidget,
)

from .. import asset_library, menus, world_types
from ..project import Project
from .fresh_combo import FreshComboBox, decorate_pictures

# The moons' columns: (key, heading, least, most, decimals, suffix, tip).
MOON_NUMBERS = (
    ("size", "Size", 0.1, 60.0, 1, "°", "How big it looks: degrees across the sky (our Moon: "
     "0.5)"),
    ("period", "Days round", 0.1, 100000.0, 1, "", "Days to go round once, new moon to new "
     "moon (our Moon: 29.5)"),
    ("tilt", "Tilt", -90.0, 90.0, 1, "°", "How far its orbit is tilted from the equator's: "
     "how far north or south of the sun's path it wanders"),
    ("phase", "Starts", 0.0, 1.0, 2, "", "Where it is on the calendar's first day: 0 new, "
     "0.25 first quarter, 0.5 full, 0.75 last quarter"),
    ("brightness", "Brightness", 0.0, 4.0, 2, "", "How bright its lit side is, and how much "
     "light it gives at night"),
)
COLUMNS = ["Name", "Picture"] + [c[1] for c in MOON_NUMBERS]


def moon_images(project: Project) -> dict[str, str]:
    """The pictures a moon can show (the Asset Library's Images and GUI), by "ui:" id."""
    return {menus.image_ref(project, path): f"{asset.name} ({path.name})"
            for asset, path in asset_library.files_of(project, ("images", "gui"),
                                                      menus.IMAGE_SUFFIXES)}


class SkyTab(QWidget):
    """`changed` carries the whole sky ({}: the plain night sky, stars and no moons)."""
    changed = Signal(dict, str)  # the sky, what was done (for Undo's menu)

    def __init__(self, parent: QWidget | None = None):
        super().__init__(parent)
        self.project: Project | None = None
        self.sky: dict[str, Any] = {}
        self._filling = False
        self._images: dict[str, str] = {}
        layout = QVBoxLayout(self)
        intro = QLabel("The night sky over worlds of this type: stars that turn with the day, "
                       "and up to four moons going round, each lit by the sun (so it has "
                       "phases). Not inside a hollow world or a cylinder: there the sky is "
                       "the world.")
        intro.setWordWrap(True)
        layout.addWidget(intro)
        form = QFormLayout()
        self.stars = QCheckBox("Stars at night")
        self.stars.toggled.connect(lambda on: self._set("stars", None if on else False,
                                                        "Show the stars" if on else
                                                        "Hide the stars"))
        form.addRow("", self.stars)
        self.star_brightness = self._spin(0.0, 4.0, 2, "", "How bright the stars are")
        self.star_brightness.valueChanged.connect(
            lambda v: self._set("star_brightness", v, "Set the stars' brightness"))
        form.addRow("Star brightness", self.star_brightness)
        self.star_density = self._spin(0.0, 1.0, 2, "", "How many stars there are")
        self.star_density.valueChanged.connect(
            lambda v: self._set("star_density", v, "Set how many stars there are"))
        form.addRow("How many stars", self.star_density)
        layout.addLayout(form)
        layout.addWidget(QLabel("Moons"))
        self.moons = QTableWidget(0, len(COLUMNS))
        self.moons.setHorizontalHeaderLabels(COLUMNS)
        self.moons.horizontalHeader().setSectionResizeMode(1, QHeaderView.ResizeMode.Stretch)
        self.moons.verticalHeader().setVisible(False)
        layout.addWidget(self.moons, 1)
        buttons = QHBoxLayout()
        self.add_button = QPushButton("Add Moon")
        self.add_button.setToolTip("Another moon (four at most)")
        self.add_button.clicked.connect(lambda _=False: self.add_moon())
        self.remove_button = QPushButton("Remove Moon")
        self.remove_button.clicked.connect(lambda _=False: self.remove_moon())
        buttons.addWidget(self.add_button)
        buttons.addWidget(self.remove_button)
        buttons.addStretch(1)
        layout.addLayout(buttons)

    @staticmethod
    def _spin(low: float, high: float, decimals: int, suffix: str, tip: str) -> QDoubleSpinBox:
        box = QDoubleSpinBox()
        box.setRange(low, high)
        box.setDecimals(decimals)
        box.setSingleStep(0.1 if decimals else 1.0)
        box.setSuffix(suffix)
        box.setKeyboardTracking(False)
        box.setToolTip(tip)
        return box

    # ---- showing ------------------------------------------------------------------------------
    def set_sky(self, project: Project | None, sky: dict[str, Any]) -> None:
        self.project = project
        self.sky = copy.deepcopy(sky) if isinstance(sky, dict) else {}
        self._images = moon_images(project) if project is not None else {}
        self._filling = True
        try:
            self.stars.setChecked(self.sky.get("stars", True) is not False)
            self.star_brightness.setValue(float(self.sky.get("star_brightness", 1.0)))
            self.star_density.setValue(float(self.sky.get("star_density", 0.3)))
            self.moons.setRowCount(0)
            for moon in self.sky.get("moons", []) or []:
                self._moon_row(moon if isinstance(moon, dict) else {})
        finally:
            self._filling = False
        self._buttons()

    def _moon_row(self, moon: dict[str, Any]) -> None:
        row = self.moons.rowCount()
        self.moons.insertRow(row)
        name = QLineEdit(str(moon.get("name", "")))
        name.editingFinished.connect(lambda: self._moons_changed("Rename a moon"))
        self.moons.setCellWidget(row, 0, name)
        picture = FreshComboBox()
        picture.fill = lambda box=picture: self._refill_picture(box)
        self._fill_picture(picture, str(moon.get("image", "")))
        picture.setToolTip("Its picture: round, facing you (a square picture with a round moon "
                           "in it, the rest see-through or black). None: a plain grey disc.")
        picture.activated.connect(lambda _i: self._moons_changed("Choose a moon's picture"))
        self.moons.setCellWidget(row, 1, picture)
        for col, (key, _head, low, high, decimals, suffix, tip) in enumerate(MOON_NUMBERS, 2):
            box = self._spin(low, high, decimals, suffix, tip)
            box.setValue(float(moon.get(key, world_types.NEW_MOON[key])))
            box.valueChanged.connect(lambda _v, h=_head: self._moons_changed(
                f"Set a moon's {h.lower()}"))
            self.moons.setCellWidget(row, col, box)

    def _refill_picture(self, box) -> None:
        """A picture list about to open: the library as it is now, the choice kept."""
        if self.project is not None:
            self._images = moon_images(self.project)
        self._fill_picture(box, box.currentData() or "")

    def _fill_picture(self, box, chosen: str) -> None:
        box.clear()
        box.addItem("None (grey)", "")
        for ref, label in sorted(self._images.items(), key=lambda kv: kv[1].lower()):
            box.addItem(label, ref)
        if chosen and box.findData(chosen) < 0:
            box.addItem(f"(missing) {chosen[3:]}", chosen)
        box.setCurrentIndex(max(0, box.findData(chosen)))
        if self.project is not None:  # (each with its thumbnail, shown when pointed at)
            project = self.project
            decorate_pictures(box, lambda ref: menus.image_file(project, ref))

    def _buttons(self) -> None:
        self.add_button.setEnabled(self.moons.rowCount() < world_types.MAX_MOONS)
        self.remove_button.setEnabled(self.moons.rowCount() > 0)
        on = self.stars.isChecked()
        self.star_brightness.setEnabled(on)
        self.star_density.setEnabled(on)

    # ---- changes ------------------------------------------------------------------------------
    def moon_values(self) -> list[dict[str, Any]]:
        out = []
        for row in range(self.moons.rowCount()):
            moon: dict[str, Any] = {"name": self.moons.cellWidget(row, 0).text().strip()}
            image = self.moons.cellWidget(row, 1).currentData() or ""
            if image:
                moon["image"] = image
            for col, (key, *_rest) in enumerate(MOON_NUMBERS, 2):
                moon[key] = round(self.moons.cellWidget(row, col).value(), 4)
            out.append(moon)
        return out

    def _set(self, key: str, value: Any, label: str) -> None:
        if self._filling:
            return
        sky = copy.deepcopy(self.sky)
        if value is None:
            sky.pop(key, None)
        else:
            sky[key] = value
        self._emit(sky, label)

    def _moons_changed(self, label: str) -> None:
        if self._filling:
            return
        sky = copy.deepcopy(self.sky)
        moons = self.moon_values()
        if moons:
            sky["moons"] = moons
        else:
            sky.pop("moons", None)
        self._emit(sky, label)

    def _emit(self, sky: dict[str, Any], label: str) -> None:
        self._buttons()
        if sky != self.sky:
            self.sky = sky
            self.changed.emit(sky, label)

    def add_moon(self) -> None:
        if self.moons.rowCount() >= world_types.MAX_MOONS:
            return
        moon = copy.deepcopy(world_types.NEW_MOON)
        names = {m["name"] for m in self.moon_values()}
        n = 2
        while moon["name"] in names:
            moon["name"], n = f"Moon {n}", n + 1
        self._filling = True
        try:
            self._moon_row(moon)
        finally:
            self._filling = False
        self._moons_changed(f"Add the moon '{moon['name']}'")

    def remove_moon(self) -> None:
        row = self.moons.currentRow()
        if row < 0:
            row = self.moons.rowCount() - 1
        if row < 0:
            return
        self.moons.removeRow(row)
        self._moons_changed("Remove a moon")

