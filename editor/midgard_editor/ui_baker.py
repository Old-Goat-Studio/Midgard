# SPDX-License-Identifier: Apache-2.0
"""Baking an interface design's pictures for the game (Menu Designer, step 2).

The game never runs a design's script. The cook asks it for every picture the game's screens will
need and packs the results as PNG files in game.pak, beside a sidecar (`bake.json`) that says where
each element sits in its picture, where its text goes, the text's colour and how to stretch it:

    ui/designs/<design>/bake.json
    ui/designs/<design>/<element>_<state>_<w>x<h>_<scale>x.png

bake.json (format 1):

    {"format": 1, "design": "walnut", "name": "Walnut", "designer_sha256": "...",
     "scales": [1.0, 2.0],           the UI scales baked (a picture is drawn at width x scale)
     "skipped": ["progress_1: ..."], elements left out, and why
     "defaults": {"button": "buttons_1", ...},   the element each kind of element uses unless
                                                 a screen's element names its own "look"
     "pictures": [
        {"id": "buttons_1/normal/256x52@2", "element": "buttons_1", "type": "button",
         "state": "normal", "width": 256, "height": 52, "scale": 2.0,   the layout size asked for
         "file": "buttons_1_normal_256x52_2x.png", "picture": [586, 178],   the PNG's size
         "element_rect": [36, 36, 512, 104],     where the layout box is in the picture
         "text_rect": [..] or null, "text_colour": [r, g, b, a],
         "slice": [l, t, r, b] or null,         9-slice insets in picture pixels
         "content_rect", "scroll_rect", "hscroll_rect", "row_height": null if not that kind}]}

A picture is bigger than its element (shadows, raised edges): `element_rect` is the element's own
place in it. Elements that stretch as a 9-slice (a button, panel, field, list, tab, canvas) are
baked once, small, and stretched by the game; boxes that don't (a radio button, a check box) are
baked as a square box as tall as the element asks for. Sliders and progress bars hold a value
the picture can't show, so they wait for the Menu Designer to give their track, fill and thumb
separately (they are listed under "skipped").

Each picture is kept in the project's build/cache/designs/ under a hash of what made it (the
design's script, the element, state, size, scale and parameters), so cooking again only draws
what changed.
"""
from __future__ import annotations

import hashlib
import json
from collections.abc import Callable
from dataclasses import dataclass, field
from typing import Any

from . import content_cache, ui_designs
from .ui_designs import Design, DesignError, DesignInfo, Render

FORMAT = 1
CONFIG_KEY = "ui_design"           # the project's config: the design the game uses (its id)
CONFIG_SCALES = "ui_design_scales"  # ... and the UI scales to bake it at (a list of numbers)
DEFAULT_SCALES = (1.0, 2.0)
MAX_SCALES = 4
PAK_FOLDER = "ui/designs"
BAKE_FILE = "bake.json"
CONTENT_PREFIX = "design:"
# A picture that stretches is baked at about this layout size (never above the design's own
# default), grown if the 9-slice's corners wouldn't leave a middle to stretch.
STRETCH_SIZE = (256, 128)
# Elements whose picture shows a value, and so can't be baked as one picture yet.
NEEDS_LAYERS = ("slider", "progress")
CACHE_KIND = "designs"
PREVIEW_CACHE = "designs-preview"   # (the Menu editor's copy of the pictures, as files)

Progress = Callable[[int, int, str], None]   # (done, total, what); may raise to stop


@dataclass(frozen=True)
class Request:
    """One picture to draw: an element (its id) in a state at a layout size and UI scale."""
    element: str
    state: str
    width: int
    height: int
    scale: float = 1.0
    params: tuple[tuple[str, Any], ...] = ()   # sorted, so equal requests are equal

    @property
    def key(self) -> str:
        return f"{self.element}/{self.state}/{self.width}x{self.height}@{self.scale:g}"

    @property
    def file(self) -> str:
        return f"{self.element}_{self.state}_{self.width}x{self.height}_{self.scale:g}x.png"


@dataclass
class Picture:
    request: Request
    png: bytes
    meta: dict[str, Any]   # the sidecar's entry


@dataclass
class Baked:
    design: DesignInfo
    scales: tuple[float, ...]
    pictures: list[Picture] = field(default_factory=list)
    skipped: list[str] = field(default_factory=list)   # elements left out, and why
    warnings: list[str] = field(default_factory=list)  # pictures that couldn't be drawn
    drawn: int = 0                                     # how many were drawn (not from the cache)

    def sidecar(self) -> dict[str, Any]:
        return {"format": FORMAT, "design": self.design.id, "name": self.design.name,
                "designer_sha256": self.design.sha256, "scales": list(self.scales),
                "skipped": self.skipped,
                "defaults": {t: e for t, e in sorted(self.design.defaults.items())
                             if any(p.request.element == e for p in self.pictures)},
                "pictures": [p.meta for p in sorted(self.pictures, key=lambda p: p.request.key)]}


# ---- what to bake ------------------------------------------------------------------------------

def clean_scales(scales) -> tuple[float, ...]:
    """The scales as sorted, distinct numbers from 0.5 to 4 (a few at most)."""
    try:
        values = sorted({round(float(s), 2) for s in scales})
    except (TypeError, ValueError):
        return DEFAULT_SCALES
    values = [s for s in values if 0.5 <= s <= 4.0][:MAX_SCALES]
    return tuple(values) or DEFAULT_SCALES


def default_plan(info: DesignInfo, scales=DEFAULT_SCALES) -> tuple[list[Request], list[str]]:
    """Every element of the design in each of its states at each scale, at the size it is baked
    (see the module's docstring), and the elements that can't be baked yet and why."""
    requests: list[Request] = []
    skipped: list[str] = []
    for element_id, el in sorted(info.elements.items()):
        kind = el["type"]
        if kind in NEEDS_LAYERS:
            skipped.append(f"{element_id} ({kind}): its picture shows a value, so it waits for "
                           f"the Menu Designer to give its track, fill and thumb separately")
            continue
        default = el.get("default_size", [100, 40])
        lo = el.get("min_size", [1, 1])
        hi = el.get("max_size", [4096, 4096])
        if el.get("slice"):
            w, h = min(default[0], STRETCH_SIZE[0]), min(default[1], STRETCH_SIZE[1])
        else:
            w = h = default[1]   # a box as tall as it is asked for (radio, check box)
        w, h = max(lo[0], min(w, hi[0])), max(lo[1], min(h, hi[1]))
        for scale in clean_scales(scales):
            for state in el["states"]:
                requests.append(Request(element_id, state, int(w), int(h), scale))
    return requests, skipped


# ---- drawing -----------------------------------------------------------------------------------

def _key(info: DesignInfo, request: Request) -> str:
    return hashlib.sha256(json.dumps(
        [FORMAT, info.sha256, request.element, request.state, request.width, request.height,
         request.scale, list(request.params)], sort_keys=True, default=str).encode()).hexdigest()


def png_bytes(rgba: bytes, width: int, height: int) -> bytes:
    """A straight-alpha RGBA picture as a PNG file."""
    from PySide6.QtCore import QBuffer, QByteArray, QIODevice
    from PySide6.QtGui import QImage
    image = QImage(rgba, width, height, width * 4, QImage.Format.Format_RGBA8888)
    data = QByteArray()
    buffer = QBuffer(data)
    buffer.open(QIODevice.OpenModeFlag.WriteOnly)
    if not image.save(buffer, "PNG"):
        raise DesignError("A picture couldn't be written as a PNG.")
    return bytes(data.data())


def _meta(request: Request, kind: str, pic: Render, size: tuple[int, int]) -> dict[str, Any]:
    text = pic.text_rect
    if text is not None and (text[2] <= 0 or text[3] <= 0):
        text = None   # (a box as wide as it is tall leaves no room beside it)
    return {
        "id": request.key, "element": request.element, "type": kind, "state": request.state,
        "width": size[0], "height": size[1], "scale": request.scale,
        "file": request.file, "picture": [pic.width, pic.height],
        "element_rect": list(pic.element_rect),
        "text_rect": list(text) if text else None,
        "text_colour": [round(c, 4) for c in pic.text_colour],
        "slice": list(pic.slice) if pic.slice else None,
        "content_rect": list(pic.content_rect) if pic.content_rect else None,
        "scroll_rect": list(pic.scroll_rect) if pic.scroll_rect else None,
        "hscroll_rect": list(pic.hscroll_rect) if pic.hscroll_rect else None,
        "row_height": pic.row_height,
    }


def _draw(design: Design, request: Request) -> tuple[Render, tuple[int, int]]:
    """The request drawn, and the layout size it was really drawn at: a picture that stretches
    is drawn again, bigger, if its corners wouldn't leave a middle to stretch."""
    el = design.info.elements[request.element]
    hi = el.get("max_size", [4096, 4096])
    width, height = request.width, request.height
    while True:
        pic = design.render(request.element, request.state, width, height, request.scale,
                            dict(request.params) or None)
        if pic.slice is None:
            return pic, (width, height)
        left, top, right, bottom = pic.slice
        if left + right < pic.width and top + bottom < pic.height:
            return pic, (width, height)
        if width * 2 > hi[0] and height * 2 > hi[1]:
            raise DesignError(f"{request.element}: its corners leave no middle to stretch.")
        width, height = min(width * 2, hi[0]), min(height * 2, hi[1])


def bake(design: Design, requests: list[Request], cache: content_cache.DiskCache | None = None,
         progress: Progress | None = None, skipped: list[str] | None = None,
         scales: tuple[float, ...] | None = None) -> Baked:
    """Draws `requests` (from the cache where it has them). A picture the design can't draw is
    left out and said in `warnings`; DesignError is only raised for a broken design."""
    info = design.info
    result = Baked(info, scales or clean_scales({r.scale for r in requests}),
                   skipped=list(skipped or []))
    for done, request in enumerate(requests):
        if progress:
            progress(done, len(requests), request.key)
        key = _key(info, request)
        hit = cache.get(key) if cache else None
        if hit is not None and "picture.png" in hit[1]:
            result.pictures.append(Picture(request, hit[1]["picture.png"], hit[0]))
            continue
        try:
            pic, size = _draw(design, request)
            png = png_bytes(pic.rgba, pic.width, pic.height)
        except DesignError as e:
            result.warnings.append(f"Design '{info.name}': {request.key}: {e}")
            continue
        kind = info.elements[request.element]["type"]
        meta = _meta(request, kind, pic, size)
        result.pictures.append(Picture(request, png, meta))
        result.drawn += 1
        if cache:
            cache.put(key, meta, {"picture.png": png})
    if progress:
        progress(len(requests), len(requests), "")
    return result


# ---- into the game -----------------------------------------------------------------------------

def configured_design(project) -> str:
    """The id of the design the game uses ("" for none)."""
    value = project.config.get(CONFIG_KEY, "")
    return value if isinstance(value, str) else ""


def configured_scales(project) -> tuple[float, ...]:
    value = project.config.get(CONFIG_SCALES)
    return clean_scales(value) if isinstance(value, list) and value else DEFAULT_SCALES


def pak_files(project, warnings: list[str],
              progress: Progress | None = None) -> dict[str, tuple[str, bytes]]:
    """The cook's contribution to game.pak: {content id: (path in the pak, bytes)} for the
    project's design (none if the project names none). Problems go to `warnings`."""
    design_id = configured_design(project)
    if not design_id:
        return {}
    try:
        info = ui_designs.design_info(project, design_id)
        if info is None:
            warnings.append(f"The project's interface design '{design_id}' isn't in its "
                            f"designs/ folder; the game uses its own look.")
            return {}
        design = ui_designs.load_folder(info)
        requests, skipped = default_plan(info, configured_scales(project))
        cache = content_cache.DiskCache(content_cache.cache_dir(project.root, CACHE_KIND))
        baked = bake(design, requests, cache, progress, skipped, configured_scales(project))
    except DesignError as e:
        warnings.append(f"Interface design '{design_id}': {e} The game uses its own look.")
        return {}
    warnings.extend(baked.warnings)
    warnings.extend(f"Interface design '{info.name}': {s}." for s in baked.skipped)
    files: dict[str, tuple[str, bytes]] = {}
    for picture in baked.pictures:
        name = picture.request.file
        files[f"{CONTENT_PREFIX}{info.id}/{name}"] = (f"{PAK_FOLDER}/{info.id}/{name}",
                                                      picture.png)
    sidecar = (json.dumps(baked.sidecar(), indent=1, sort_keys=True) + "\n").encode("utf-8")
    files[f"{CONTENT_PREFIX}{info.id}/{BAKE_FILE}"] = (f"{PAK_FOLDER}/{info.id}/{BAKE_FILE}",
                                                       sidecar)
    return files


def preview_files(project, warnings: list[str],
                  progress: Progress | None = None) -> tuple[str, dict[str, str]]:
    """The design as the Menu editor's canvas (and the live link) shows it: (its bake.json text,
    {content id: picture file}), the pictures written under the project's cache; ("", {}) when
    the project uses no design. The bake is cached, so a design that hasn't changed is quick."""
    files = pak_files(project, warnings, progress)
    if not files:
        return "", {}
    root = content_cache.cache_dir(project.root, PREVIEW_CACHE)
    text = ""
    pictures: dict[str, str] = {}
    for content, (path, data) in files.items():
        if path.endswith("/" + BAKE_FILE):
            text = data.decode("utf-8")
            continue
        target = root / path[len(PAK_FOLDER) + 1:]
        target.parent.mkdir(parents=True, exist_ok=True)
        if not target.is_file() or target.stat().st_size != len(data) or \
                target.read_bytes() != data:
            target.write_bytes(data)
        pictures[content] = str(target)
    return text, pictures


def design_choices(project) -> list[tuple[str, str]]:
    """[(id, name)] of the designs imported into the project, by name."""
    return [(i.id, i.name) for i in ui_designs.list_designs(project)]


def credit_lines(project) -> list[str]:
    """The design's own licence text (the artist's), for CREDITS.txt: [] when the game uses
    none."""
    design_id = configured_design(project)
    info = None
    if design_id:
        try:
            info = ui_designs.design_info(project, design_id)
        except DesignError:
            info = None
    if info is None or not info.notice.strip():
        return []
    return [line.rstrip() for line in info.notice.strip().splitlines()]
