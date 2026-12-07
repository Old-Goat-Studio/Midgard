# SPDX-License-Identifier: Apache-2.0
"""A stat's looks on the HUD, and the HUD's groups of stats (the Stats panel's lower half).

LookEditor sets one text's look ({"font", "font_size", "color", "bold", "italic"}: what
midgard/screen.h's text_style_from_json reads), each font shown in itself; preview_html draws
a stat as the HUD would, in its group's panel; GroupsDialog edits the game settings'
"hud_groups" (a name, one of nine places, a panel behind or none, the panel's colour).
"""
import copy
import html
from collections.abc import Callable
from pathlib import Path
from typing import Any

from PySide6.QtCore import Signal
from PySide6.QtGui import QColor
from PySide6.QtWidgets import (
    QCheckBox,
    QColorDialog,
    QComboBox,
    QDialog,
    QDialogButtonBox,
    QDoubleSpinBox,
    QFormLayout,
    QHBoxLayout,
    QLineEdit,
    QListWidget,
    QListWidgetItem,
    QPushButton,
    QVBoxLayout,
    QWidget,
)

from .. import menus, stats
from ..project import Project
from .fresh_combo import FreshComboBox, decorate_fonts, font_family, regular_face

# Midgard's own fonts (the engine's), for the preview when the editor runs from its sources.
ENGINE_FONTS = Path(__file__).resolve().parents[3] / "engine" / "ui" / "fonts"
BUILT_IN_FILES = {"": "Inconsolata.otf", "Inconsolata": "Inconsolata.otf",
                  "OpenDyslexic": "OpenDyslexic3-Regular.ttf"}
# The HUD's own looks (hud.rml): a bar's name and value, a number's name and value.
HUD_SIZE = {("bar", "label_style"): 16.0, ("bar", "value_style"): 16.0,
            ("number", "label_style"): 16.0, ("number", "value_style"): 20.0}
HUD_COLOR = {("bar", "label_style"): "#ffffff", ("bar", "value_style"): "#d8dee8",
             ("number", "label_style"): "#c8d0dc", ("number", "value_style"): "#ffffff"}
PANEL = (16 / 255, 20 / 255, 28 / 255, 176 / 255)


def family_of(project: Project | None, font: str) -> str:
    """The Qt family to draw a look's font in ("": the editor's own)."""
    if font.startswith("ui:"):
        face = regular_face(menus.font_files(project, font)) if project is not None else None
        return font_family(face) if face is not None else ""
    file = ENGINE_FONTS / BUILT_IN_FILES.get(font, "Inconsolata.otf")
    return font_family(file) if file.is_file() else "monospace"


def _hex(rgba: list[float] | tuple[float, ...]) -> str:
    c = [max(0, min(255, round(float(v) * 255))) for v in (list(rgba) + [1.0])[:4]]
    return f"rgba({c[0]}, {c[1]}, {c[2]}, {c[3] / 255:.2f})"


def css_of(project: Project | None, look: dict[str, Any], where: tuple[str, str]) -> str:
    """A look as Qt rich text's CSS, the HUD's own where the look sets nothing."""
    size = float(look.get("font_size", HUD_SIZE[where]))
    out = f"font-size: {size:g}px; "
    out += f"color: {_hex(look['color'])}; " if "color" in look else \
        f"color: {HUD_COLOR[where]}; "
    if look.get("bold"):
        out += "font-weight: bold; "
    if look.get("italic"):
        out += "font-style: italic; "
    family = family_of(project, str(look.get("font", "")))
    if family:
        out += f"font-family: '{html.escape(family)}'; "
    return out


def preview_html(project: Project | None, stat: dict[str, Any], group: dict[str, Any] | None,
                 example: str = "") -> str:
    """The stat as the HUD shows it: its name and value in their looks, in its group's panel."""
    kind = stat["stat"].get("kind", "stat")
    where = "bar" if kind == "stat" else "number"
    body = stat["stat"]
    if kind == "stat":
        top = stats.number(body, "max")
        value = f"{round(stats.number(body, 'start'))}/{round(top)}"
    elif kind == "counter" and stats.number(body, "max") > 0:
        value = f"{round(stats.number(body, 'start'))}/{round(stats.number(body, 'max'))}"
    elif kind in stats.DISPLAY:
        value = example or "…"
    else:
        value = f"{round(stats.number(body, 'start'))}"
    name = html.escape(stat["name"])
    label_css = css_of(project, body.get("label_style", {}), (where, "label_style"))
    value_css = css_of(project, body.get("value_style", {}), (where, "value_style"))
    label = f'<span style="{label_css}">{name}</span>'
    shown = f'<span style="{value_css}">{html.escape(value)}</span>'
    row = f"{label}&nbsp;&nbsp;{shown}"
    if kind == "stat":
        row += ('<table width="220" cellspacing="0" cellpadding="0" style="margin-top: 3px">'
                '<tr><td width="160" height="10" bgcolor="#d9534f"></td>'
                '<td width="60" bgcolor="#202020"></td></tr></table>')
    back = "#3a4a5a"
    if group is not None and group.get("panel"):
        back = _hex(group.get("background", PANEL))
    place = stats.PLACES.get(group.get("anchor", "top_left"), "") if group else ""
    under = (f'<div style="color: #8090a0; font-size: 11px">In '
             f'"{html.escape(group.get("name", group.get("id", "")))}", {place.lower()}'
             f'{", on a panel" if group.get("panel") else ""}</div>') if group else ""
    return (f'<table cellpadding="10" style="background-color: {back}"><tr><td>{row}</td></tr>'
            f"</table>{under}")


class ColourButton(QPushButton):
    """A button showing a colour; clicked, the colour dialog (with see-through)."""
    chosen = Signal(list)

    def __init__(self, title: str, parent: QWidget | None = None):
        super().__init__(parent)
        self.title = title
        self.rgba: list[float] | None = None
        self.clicked.connect(self._pick)
        self.set_rgba(None)

    def set_rgba(self, rgba: list[float] | None) -> None:
        self.rgba = list(rgba) if rgba is not None else None
        if self.rgba is None:
            self.setText("The HUD's")
            self.setStyleSheet("")
        else:
            self.setText("")
            self.setStyleSheet(f"background-color: {_hex(self.rgba)}; min-width: 60px;")

    def _pick(self) -> None:
        start = QColor.fromRgbF(*((self.rgba or [1.0, 1.0, 1.0]) + [1.0])[:4])
        c = QColorDialog.getColor(start, self, self.title,
                                  QColorDialog.ColorDialogOption.ShowAlphaChannel)
        if c.isValid():
            rgba = [round(c.redF(), 3), round(c.greenF(), 3), round(c.blueF(), 3),
                    round(c.alphaF(), 3)]
            self.set_rgba(rgba)
            self.chosen.emit(rgba)


class LookEditor(QWidget):
    """One text's look: font (each drawn in itself), size, colour, bold, italic, and a button
    back to the HUD's own. `changed` carries the whole look (a dict; {}: the HUD's own) and
    what changed ("font_size" ...; "": all of it)."""
    changed = Signal(dict, str)

    def __init__(self, title: str, parent: QWidget | None = None):
        super().__init__(parent)
        self.project: Project | None = None
        self.look: dict[str, Any] = {}
        self._filling = False
        self.font = FreshComboBox(lambda: self._fill_font(str(self.look.get("font", ""))))
        self.font.setToolTip(f"The {title.lower()}'s font: Midgard's own, or one from the Asset "
                             "Library's Fonts (rest the pointer on one to see it)")
        self.font.activated.connect(lambda _i: self._set("font", self.font.currentData() or None))
        self.size = QDoubleSpinBox()
        self.size.setRange(0.0, 200.0)
        self.size.setDecimals(0)
        self.size.setSpecialValueText("HUD's")
        self.size.setSuffix(" dp")
        self.size.setKeyboardTracking(False)
        self.size.setToolTip("How big (0: the HUD's own size)")
        self.size.valueChanged.connect(lambda v: self._set("font_size", v or None))
        self.colour = ColourButton(f"The {title.lower()}'s colour")
        self.colour.setToolTip(f"The {title.lower()}'s colour")
        self.colour.chosen.connect(lambda rgba: self._set("color", rgba))
        self.bold = QCheckBox("Bold")
        self.bold.toggled.connect(lambda on: self._set("bold", on or None))
        self.italic = QCheckBox("Italic")
        self.italic.toggled.connect(lambda on: self._set("italic", on or None))
        self.reset = QPushButton("HUD's own")
        self.reset.setToolTip(f"The {title.lower()} as the HUD draws it, no look of its own")
        self.reset.clicked.connect(lambda: self._emit({}, ""))
        top = QHBoxLayout()
        top.setContentsMargins(0, 0, 0, 0)
        top.addWidget(self.font, 1)
        top.addWidget(self.size)
        bottom = QHBoxLayout()
        bottom.setContentsMargins(0, 0, 0, 0)
        for w in (self.colour, self.bold, self.italic):
            bottom.addWidget(w)
        bottom.addStretch(1)
        bottom.addWidget(self.reset)
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(2)
        layout.addLayout(top)
        layout.addLayout(bottom)

    def set_look(self, project: Project | None, look: dict[str, Any]) -> None:
        self.project = project
        self.look = copy.deepcopy(look) if isinstance(look, dict) else {}
        self._filling = True
        try:
            self._fill_font(str(self.look.get("font", "")))
            self.size.setValue(float(self.look.get("font_size", 0) or 0))
            self.colour.set_rgba(self.look.get("color"))
            self.bold.setChecked(bool(self.look.get("bold")))
            self.italic.setChecked(bool(self.look.get("italic")))
        finally:
            self._filling = False

    def _fill_font(self, chosen: str) -> None:
        self.font.clear()
        for key, label in menus.BUILT_IN_FONTS.items():
            self.font.addItem(label, key)
        if self.project is not None:
            for ref, label in sorted(menus.gui_fonts(self.project).items(),
                                     key=lambda kv: kv[1].lower()):
                self.font.addItem(label, ref)
        if chosen and self.font.findData(chosen) < 0:
            self.font.addItem(f"(missing) {chosen[3:]}", chosen)
        self.font.setCurrentIndex(max(0, self.font.findData(chosen)))
        if self.project is not None:
            project = self.project
            decorate_fonts(self.font, lambda ref: menus.font_files(project, ref))

    def _set(self, key: str, value: Any) -> None:
        if self._filling:
            return
        look = copy.deepcopy(self.look)
        if value is None or value == "":
            look.pop(key, None)
        else:
            look[key] = value
        self._emit(look, key)

    def _emit(self, look: dict[str, Any], key: str) -> None:
        if look != self.look:
            self.look = look
            self.changed.emit(look, key)


class GroupsDialog(QDialog):
    """The HUD's groups of stats: each a name, a place, a panel behind it or none."""

    def __init__(self, groups: list[dict[str, Any]], counts: Callable[[str], int],
                 parent: QWidget | None = None):
        super().__init__(parent)
        self.setWindowTitle("HUD Groups")
        self.groups = copy.deepcopy(groups)
        self.counts = counts
        self._filling = False
        self.list = QListWidget()
        self.list.currentRowChanged.connect(lambda _r: self._show())
        self.new_button = QPushButton("New")
        self.new_button.clicked.connect(self.new_group)
        self.delete_button = QPushButton("Delete")
        self.delete_button.setToolTip("Its stats go back to their kind's group (bars or "
                                      "numbers)")
        self.delete_button.clicked.connect(self.delete_group)
        self.name = QLineEdit()
        self.name.textEdited.connect(lambda t: self._set("name", t.strip() or None))
        self.place = QComboBox()
        for key, label in stats.PLACES.items():
            self.place.addItem(label, key)
        self.place.activated.connect(lambda _i: self._set("anchor", self.place.currentData()))
        self.panel = QCheckBox("A panel behind it")
        self.panel.toggled.connect(lambda on: self._set("panel", on))
        self.colour = ColourButton("The panel's colour")
        self.colour.chosen.connect(lambda rgba: self._set("background", rgba))
        form = QFormLayout()
        form.addRow("Name", self.name)
        form.addRow("Where", self.place)
        form.addRow("", self.panel)
        form.addRow("Panel colour", self.colour)
        self.form_box = QWidget()
        self.form_box.setLayout(form)
        buttons = QHBoxLayout()
        buttons.addWidget(self.new_button)
        buttons.addWidget(self.delete_button)
        left = QVBoxLayout()
        left.addWidget(self.list, 1)
        left.addLayout(buttons)
        body = QHBoxLayout()
        body.addLayout(left, 1)
        body.addWidget(self.form_box, 2)
        ok = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok |
                              QDialogButtonBox.StandardButton.Cancel)
        ok.accepted.connect(self.accept)
        ok.rejected.connect(self.reject)
        layout = QVBoxLayout(self)
        layout.addLayout(body, 1)
        layout.addWidget(ok)
        self._refill(0)

    def _refill(self, row: int) -> None:
        self.list.blockSignals(True)
        self.list.clear()
        for g in self.groups:
            n = self.counts(g["id"])
            self.list.addItem(QListWidgetItem(
                f"{g.get('name', g['id'])}  ({stats.PLACES.get(g.get('anchor', 'top_left'))}, "
                f"{n} stat{'s' if n != 1 else ''})"))
        self.list.blockSignals(False)
        self.list.setCurrentRow(min(max(row, 0), len(self.groups) - 1))
        self._show()

    def _show(self) -> None:
        row = self.list.currentRow()
        g = self.groups[row] if 0 <= row < len(self.groups) else None
        self.form_box.setEnabled(g is not None)
        self.delete_button.setEnabled(g is not None and len(self.groups) > 1)
        if g is None:
            return
        self._filling = True
        try:
            self.name.setText(g.get("name", g["id"]))
            self.place.setCurrentIndex(max(0, self.place.findData(g.get("anchor", "top_left"))))
            self.panel.setChecked(bool(g.get("panel")))
            self.colour.set_rgba(g.get("background"))
            self.colour.setEnabled(bool(g.get("panel")))
        finally:
            self._filling = False

    def _set(self, key: str, value: Any) -> None:
        row = self.list.currentRow()
        if self._filling or not 0 <= row < len(self.groups):
            return
        if value is None:
            self.groups[row].pop(key, None)
        else:
            self.groups[row][key] = value
        item = self.list.item(row)
        g = self.groups[row]
        n = self.counts(g["id"])
        item.setText(f"{g.get('name', g['id'])}  ({stats.PLACES.get(g.get('anchor'))}, "
                     f"{n} stat{'s' if n != 1 else ''})")
        self.colour.setEnabled(bool(g.get("panel")))

    def new_group(self) -> None:
        taken = {g["id"] for g in self.groups}
        n = 1
        while f"group_{n}" in taken:
            n += 1
        self.groups.append({"id": f"group_{n}", "name": f"Group {n}", "anchor": "bottom_left",
                            "panel": True})
        self._refill(len(self.groups) - 1)
        self.name.setFocus()
        self.name.selectAll()

    def delete_group(self) -> None:
        row = self.list.currentRow()
        if 0 <= row < len(self.groups) and len(self.groups) > 1:
            del self.groups[row]
            self._refill(row)
