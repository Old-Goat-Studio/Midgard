# SPDX-License-Identifier: Apache-2.0
"""Interface designs from Image Transmorgrifier's Menu Designer (the "designer package").

A design is a folder, `<Name>.itdesign/` (the contract is Image Transmorgrifier's
docs/Designer_Export_Spec.md, API 1):

    designer.py     describe() and render(element, state, width, height, scale, params): the
                    picture of an interface element in a state at a size (needs numpy)
    manifest.json   {"api", "name", "requires", "generated_by", "designer", "designer_sha256",
                    "describe": {...}}
    textures/       pictures a "Texture image" material uses
    NOTICE.txt      the artist's licence text

A project keeps each design it uses in its own `designs/<id>/` folder, copied in (never linked),
where `<id>` is the design's name as an identifier. The editor runs `designer.py` (in the editor
itself: the game never does; the cook bakes the pictures it needs, milestone Menu Designer
step 2). A design's script is code, so it is only run if its SHA-256 is the one its manifest
names: that catches a damaged or edited copy, it does not prove who made it.

    info = import_design(project, folder)       copy one in (DesignError says what's wrong)
    list_designs(project)                        what the project has
    design = load_design(project, info.id)       import designer.py: design.render(...)
"""
from __future__ import annotations

import hashlib
import importlib.util
import json
import re
import shutil
import sys
import threading
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

API = 1
FOLDER = "designs"
MANIFEST = "manifest.json"
SCRIPT = "designer.py"
STATES = ("normal", "hover", "selected", "disabled")
MAX_SCALE = 8.0
MAX_FILE_BYTES = 64 * 1024 * 1024   # of any one file in a design (the script is about 100 KB)


class DesignError(Exception):
    """A design that can't be imported or used. The message is shown to the user."""


class DesignExists(DesignError):
    """The project already has a design of that name (import again with replace=True)."""


def slug(name: str) -> str:
    """The design's name as an identifier ("Walnut and gold" is "walnut_and_gold")."""
    return re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_") or "design"


@dataclass
class DesignInfo:
    """What a design's manifest says, checked."""
    id: str
    name: str
    folder: Path
    elements: dict[str, dict[str, Any]]      # describe()["elements"]: by element id
    defaults: dict[str, str]                 # describe()["defaults"]: element type -> id
    generated_by: str = ""
    sha256: str = ""
    describe: dict[str, Any] = field(default_factory=dict)

    @property
    def notice(self) -> str:
        """The licence text the artist put with the design ("" if it has none)."""
        try:
            return (self.folder / "NOTICE.txt").read_text(encoding="utf-8")
        except OSError:
            return ""

    def element_type(self, element: str) -> str:
        """An element's type ("button", "panel"...), from its id or from a type's own name."""
        return self.resolve(element)[1]["type"]

    def resolve(self, element: str) -> tuple[str, dict[str, Any]]:
        """An element's id and description, given its id or a type (the default of that type)."""
        if element in self.elements:
            return element, self.elements[element]
        chosen = self.defaults.get(element)
        if chosen in self.elements:
            return chosen, self.elements[chosen]
        raise DesignError(f"The design '{self.name}' has no element '{element}' (it has "
                          f"{', '.join(sorted(self.elements)) or 'none'}).")


@dataclass
class Render:
    """One picture from a design (the spec's render() answer, checked)."""
    width: int
    height: int
    rgba: bytes                       # width x height x 4, straight alpha, top row first
    element_rect: tuple[int, int, int, int]       # x, y, w, h of the element in the picture
    text_rect: tuple[int, int, int, int] | None   # where text may go
    text_colour: tuple[float, float, float, float]
    slice: tuple[int, int, int, int] | None       # left, top, right, bottom insets (9-slice)
    content_rect: tuple[int, int, int, int] | None = None   # panels, canvases
    scroll_rect: tuple[int, int, int, int] | None = None    # text areas, lists
    hscroll_rect: tuple[int, int, int, int] | None = None   # lists
    row_height: int | None = None                           # lists
    text_outline: tuple[float, ...] | None = None
    # Sliders: each layer (track, fill, thumb) as a picture the size of the whole one and its
    # box in it: {name: (rgba, (x, y, w, h))}, only the layers with something drawn. None unless
    # asked for with params["layers"].
    layers: dict[str, tuple[bytes, tuple[int, int, int, int]]] | None = None

    @property
    def overhang(self) -> tuple[int, int, int, int]:
        """How far the picture reaches past the element: left, top, right, bottom (shadows)."""
        x, y, w, h = self.element_rect
        return x, y, self.width - x - w, self.height - y - h


def _rect(value: Any, what: str, optional: bool = True) -> tuple[int, int, int, int] | None:
    if value is None and optional:
        return None
    try:
        a, b, c, d = value
        return int(a), int(b), int(c), int(d)
    except (TypeError, ValueError):
        raise DesignError(f"The design gave {what} as {value!r}, not four numbers.") from None


# ---- reading a design's folder ---------------------------------------------------------------

def sha256_of(path: Path) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def read_design(folder: Path, design_id: str | None = None) -> DesignInfo:
    """A design folder's manifest, checked: its API, its script's SHA-256 and its elements.
    Raises DesignError."""
    folder = Path(folder)
    manifest_path = folder / MANIFEST
    if not manifest_path.is_file():
        raise DesignError(f"{folder.name} isn't a design: it has no {MANIFEST}. Choose the "
                          f"folder Image Transmorgrifier's Export designer package made "
                          f"(its name ends in .itdesign).")
    try:
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise DesignError(f"{folder.name}: {MANIFEST} can't be read: {e}") from None
    if not isinstance(manifest, dict):
        raise DesignError(f"{folder.name}: {MANIFEST} isn't a set of settings.")
    if manifest.get("api") != API:
        raise DesignError(f"{folder.name} is made for designer API {manifest.get('api')!r}; "
                          f"this Midgard reads API {API}. Update the older of the two programs.")
    script_name = manifest.get("designer", SCRIPT)
    if script_name != SCRIPT:  # (a name that isn't a plain file name could leave the folder)
        raise DesignError(f"{folder.name}: its script must be called {SCRIPT}, not "
                          f"{script_name!r}.")
    script = folder / SCRIPT
    if not script.is_file():
        raise DesignError(f"{folder.name} has no {SCRIPT}.")
    expected = manifest.get("designer_sha256")
    if not isinstance(expected, str) or not expected:
        raise DesignError(f"{folder.name}: {MANIFEST} doesn't give the script's SHA-256, so it "
                          f"can't be checked. Export the design again.")
    if sha256_of(script) != expected:
        raise DesignError(f"{folder.name}: {SCRIPT} isn't the one its manifest names (it was "
                          f"changed or damaged after it was exported). Export the design again.")
    describe = manifest.get("describe")
    if not isinstance(describe, dict) or describe.get("api") != API:
        raise DesignError(f"{folder.name}: {MANIFEST} has no description of the design.")
    elements, defaults = describe.get("elements"), describe.get("defaults", {})
    if not isinstance(elements, dict) or not elements:
        raise DesignError(f"{folder.name} has no interface elements.")
    for key, el in elements.items():
        if not isinstance(el, dict) or not isinstance(el.get("type"), str):
            raise DesignError(f"{folder.name}: the element '{key}' has no type.")
        if not isinstance(el.get("states"), list) or not el["states"]:
            raise DesignError(f"{folder.name}: the element '{key}' has no states.")
    name = str(manifest.get("name") or describe.get("name") or folder.stem)
    return DesignInfo(id=design_id or slug(name), name=name, folder=folder, elements=elements,
                      defaults={str(k): str(v) for k, v in defaults.items()},
                      generated_by=str(manifest.get("generated_by", "")), sha256=expected,
                      describe=describe)


def _check_files(folder: Path) -> None:
    """Nothing that isn't a plain file or folder, and nothing huge, goes into a project."""
    for path in folder.rglob("*"):
        if path.is_symlink():
            raise DesignError(f"{folder.name} holds a link ({path.relative_to(folder)}); "
                              f"designs are copied in, never linked.")
        if path.is_file() and path.stat().st_size > MAX_FILE_BYTES:
            raise DesignError(f"{folder.name}: {path.relative_to(folder)} is over "
                              f"{MAX_FILE_BYTES >> 20} MB.")


# ---- a project's designs -----------------------------------------------------------------------

def designs_dir(project) -> Path:
    return project.designs_dir


def list_designs(project, problems: list[str] | None = None) -> list[DesignInfo]:
    """The project's designs, by name. A folder that can't be read is left out, and (if
    `problems` is given) said there."""
    root = designs_dir(project)
    found: list[DesignInfo] = []
    if not root.is_dir():
        return found
    for folder in sorted(p for p in root.iterdir() if p.is_dir()):
        try:
            found.append(read_design(folder, design_id=folder.name))
        except DesignError as e:
            if problems is not None:
                problems.append(str(e))
    return sorted(found, key=lambda d: d.name.lower())


def design_info(project, design_id: str) -> DesignInfo | None:
    folder = designs_dir(project) / design_id
    if not folder.is_dir():
        return None
    return read_design(folder, design_id=design_id)


def import_design(project, source: Path, replace: bool = False) -> DesignInfo:
    """Copies a design folder into the project's designs/ (as its name says). Raises
    DesignExists if the project has one of that name and `replace` is False, else DesignError
    if the folder isn't a good design."""
    source = Path(source)
    info = read_design(source)  # (checks it before anything is copied)
    _check_files(source)
    root = designs_dir(project)
    target = root / info.id
    try:
        source.resolve().relative_to(root.resolve())
        raise DesignError(f"{source.name} is already in this project's designs.")
    except ValueError:
        pass
    if target.exists() and not replace:
        raise DesignExists(f"The project already has a design called '{info.name}'.")
    root.mkdir(parents=True, exist_ok=True)
    staging = root / f".{info.id}.new"
    shutil.rmtree(staging, ignore_errors=True)
    try:
        shutil.copytree(source, staging, symlinks=False)
        if read_design(staging, design_id=info.id).sha256 != info.sha256:  # (copied right?)
            raise DesignError(f"{source.name} was not copied correctly.")
        if target.exists():
            shutil.rmtree(target)
        staging.rename(target)
    except OSError as e:
        shutil.rmtree(staging, ignore_errors=True)
        raise DesignError(f"Can't copy {source.name} into the project: {e.strerror or e}") from e
    except DesignError:
        shutil.rmtree(staging, ignore_errors=True)
        raise
    result = read_design(target, design_id=info.id)
    project.designs_changed.emit(result.id)
    return result


def remove_design(project, design_id: str) -> bool:
    """Takes a design out of the project. False if it wasn't there."""
    folder = designs_dir(project) / design_id
    if not folder.is_dir() or folder.parent != designs_dir(project):
        return False
    _unload(design_id)
    shutil.rmtree(folder)
    project.designs_changed.emit(design_id)
    return True


# ---- running a design --------------------------------------------------------------------------

_loaded: dict[tuple[str, str], Design] = {}   # (folder, sha256): the script, imported once
_loaded_lock = threading.Lock()


def _unload(design_id: str) -> None:
    with _loaded_lock:
        for key in [k for k in _loaded if Path(k[0]).name == design_id]:
            del _loaded[key]


class Design:
    """A design's script, imported. `render` may be called from any one thread at a time (the
    script keeps a private renderer it makes on first use; calls are serialised)."""

    def __init__(self, info: DesignInfo, module: Any):
        self.info = info
        self._module = module
        self._lock = threading.Lock()

    def describe(self) -> dict[str, Any]:
        with self._lock:
            return self._module.describe()

    def render(self, element: str, state: str, width: int, height: int, scale: float = 1.0,
               params: dict[str, Any] | None = None) -> Render:
        """The picture of `element` (an id, or a type for its default) in `state`, `width` x
        `height` layout pixels at UI `scale`. The size and state are checked against the
        design's description first; DesignError says what's wrong."""
        element_id, el = self.info.resolve(element)
        if state not in el["states"]:
            raise DesignError(f"{element_id} has no state '{state}' (it has "
                              f"{', '.join(el['states'])}).")
        lo, hi = el.get("min_size", [1, 1]), el.get("max_size", [4096, 4096])
        if not (lo[0] <= width <= hi[0] and lo[1] <= height <= hi[1]):
            raise DesignError(f"{element_id} can be {lo[0]} x {lo[1]} to {hi[0]} x {hi[1]}, "
                              f"not {width} x {height}.")
        if not 0 < scale <= MAX_SCALE:
            raise DesignError(f"The UI scale must be above 0 and at most {MAX_SCALE:g}.")
        try:
            with self._lock:
                answer = self._module.render(element_id, state, int(width), int(height),
                                             float(scale), params)
        except ValueError as e:
            raise DesignError(str(e)) from None
        except Exception as e:  # (a script's own error: say which design and element)
            raise DesignError(f"The design '{self.info.name}' failed drawing {element_id} "
                              f"({state}): {type(e).__name__}: {e}") from e
        return _checked(answer, element_id)


def _checked(answer: Any, element: str) -> Render:
    if not isinstance(answer, dict):
        raise DesignError(f"The design answered {element} with {type(answer).__name__}, not a "
                          f"picture.")
    try:
        w, h, rgba = int(answer["width"]), int(answer["height"]), bytes(answer["rgba"])
    except (KeyError, TypeError, ValueError):
        raise DesignError(f"The design's picture of {element} has no size or pixels.") from None
    if w < 1 or h < 1 or len(rgba) != w * h * 4:
        raise DesignError(f"The design's picture of {element} is {w} x {h} but has "
                          f"{len(rgba)} bytes (not {w * h * 4}).")
    colour = answer.get("text_colour") or (1.0, 1.0, 1.0, 1.0)
    outline = answer.get("text_outline")
    row = answer.get("row_height")
    layers = None
    if isinstance(answer.get("layers"), dict):
        layers = {}
        for name, layer in answer["layers"].items():
            rect = _rect(layer.get("rect"), f"the {name} layer's rect")
            if rect is None:
                continue
            data = bytes(layer.get("rgba") or b"")
            if len(data) != w * h * 4:
                raise DesignError(f"The design's {name} layer of {element} has {len(data)} bytes "
                                  f"(not {w * h * 4}).")
            layers[str(name)] = (data, rect)
    return Render(
        width=w, height=h, rgba=rgba,
        element_rect=_rect(answer.get("element_rect"), "element_rect", optional=False),
        text_rect=_rect(answer.get("text_rect"), "text_rect"),
        text_colour=tuple(float(c) for c in colour),
        slice=_rect(answer.get("slice"), "slice"),
        content_rect=_rect(answer.get("content_rect"), "content_rect"),
        scroll_rect=_rect(answer.get("scroll_rect"), "scroll_rect"),
        hscroll_rect=_rect(answer.get("hscroll_rect"), "hscroll_rect"),
        row_height=int(row) if row is not None else None, layers=layers,
        text_outline=tuple(float(c) for c in outline) if outline else None)


def load_design(project, design_id: str) -> Design:
    """The project's design `design_id`, its script imported (once; again if the script
    changed). Raises DesignError if it isn't there, is damaged, or numpy is missing."""
    info = design_info(project, design_id)
    if info is None:
        raise DesignError(f"The project has no design '{design_id}'.")
    return load_folder(info)


def load_folder(info: DesignInfo) -> Design:
    key = (str(info.folder), info.sha256)
    with _loaded_lock:
        cached = _loaded.get(key)
        if cached is not None:
            return cached
        try:
            import numpy  # noqa: F401  (designs need it: say so plainly if it isn't there)
        except ImportError:
            raise DesignError("Interface designs need numpy, and this copy of Midgard doesn't "
                              "have it.") from None
        module_name = f"_midgard_design_{info.sha256[:12]}"
        spec = importlib.util.spec_from_file_location(module_name, info.folder / SCRIPT)
        if spec is None or spec.loader is None:
            raise DesignError(f"{info.name}: {SCRIPT} can't be loaded.")
        module = importlib.util.module_from_spec(spec)
        sys.modules[module_name] = module
        try:
            spec.loader.exec_module(module)
        except Exception as e:
            sys.modules.pop(module_name, None)
            raise DesignError(f"{info.name}: {SCRIPT} failed to start ({type(e).__name__}: "
                              f"{e}).") from e
        if getattr(module, "API_VERSION", None) != API:
            sys.modules.pop(module_name, None)
            raise DesignError(f"{info.name}: {SCRIPT} is for designer API "
                              f"{getattr(module, 'API_VERSION', None)!r}, not {API}.")
        design = Design(info, module)
        try:
            same = json.dumps(design.describe(), sort_keys=True) == json.dumps(
                info.describe, sort_keys=True)
            if not same:
                raise DesignError(f"{info.name}: its manifest doesn't match its script. Export "
                                  f"the design again.")
        except DesignError:
            sys.modules.pop(module_name, None)
            raise
        except Exception as e:
            sys.modules.pop(module_name, None)
            raise DesignError(f"{info.name}: describe() failed ({type(e).__name__}: {e}).") from e
        _loaded[key] = design
        return design
