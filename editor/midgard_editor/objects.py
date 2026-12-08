# SPDX-License-Identifier: Apache-2.0
"""Objects: things made once and placed many times (roadmap §5.5).

An object is a template kept in the project's object table: a list of parts, each a name and a
set of components like an entity's. An entity with {"object": {"id": ...}} is an instance; the
engine fills in the template's parts as its children, so changing the template changes every
instance, and the instance moves (and falls) as one, like a group.

An object made from a model file (its source, in the project's objects/ folder) is imported by
the engine: each of the model's materials becomes a part with a mesh (content "obj:<id>/<n>")
and a material whose textures are KTX2 content ("obj:<id>/tex<n>"), and the object's collider
setting adds the collision shape. Simpler versions of the model (levels of detail, "lods") are
drawn from a distance on. The Material editor's changes to a model's materials are kept in the
object's settings ("materials": {"<material index>": a material component}) and replace the
model's own when the object is shown or cooked.
"""
import json
import math
import re
import shutil
import threading
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from . import content_cache, engine

# How an imported object collides: one box round it all (the default, cheap and stable), a
# tree's trunk (an upright cylinder as tall as the model, "trunk_width" across: the branches
# and leaves let the player through), each part's convex hull, each part's exact triangles
# (static scenery only), fitted shapes (the settings' "shapes", as Skogr fits them to its trees
# and rocks: capsules along trunks and arms, a convex hull per rock), or not at all.
COLLIDERS = {"box": "Box round it all", "trunk": "Tree trunk (upright cylinder)",
             "convex": "Convex hull of each part",
             "mesh": "Exact triangles (static only)",
             "shapes": "Fitted shapes (capsules, hulls: from Skogr)", "none": "None"}
TRUNK_WIDTH = 0.5  # metres across, unless the object says
TEXTURE_SLOTS = ("base_color", "metallic_roughness", "normal", "occlusion", "emissive")
MODEL_SUFFIXES = (".gltf", ".glb")
MIN_BOX = 0.01  # a flat model still gets a box this thick


class ObjectError(Exception):
    """An object can't be imported. The message is shown to the user."""


@dataclass
class ObjectDef:
    id: str
    name: str
    source: str | None = None  # a model file relative to objects/, or None (made in the editor)
    settings: dict[str, Any] = field(default_factory=dict)  # scale, z_up, collider, lods
    parts: list[dict[str, Any]] = field(default_factory=list)  # [{"name", "components"}]


@dataclass
class CookedObject:
    parts: list[dict[str, Any]]
    files: dict[str, tuple[str, bytes]]  # content id -> (path in game.pak, data)
    warnings: list[str] = field(default_factory=list)
    materials: list[dict[str, Any]] = field(default_factory=list)  # as the model has them
    bounds: list[float] = field(default_factory=lambda: [-0.5, -0.5, -0.5, 0.5, 0.5, 0.5])
    part_materials: list[int] = field(default_factory=list)  # each part's model material


def mesh_id(object_id: str, index: int, lod: int = 0) -> str:
    return f"obj:{object_id}/{index}" + (f"/lod{lod}" if lod else "")


def texture_id(object_id: str, index: int) -> str:
    return f"obj:{object_id}/tex{index}"


def _srgb(c: float) -> float:
    """glTF's factors are linear; a Midgard material's colours are sRGB."""
    c = min(max(c, 0.0), 1.0)
    return c * 12.92 if c <= 0.0031308 else 1.055 * c ** (1 / 2.4) - 0.055


def _material(object_id: str, m: dict[str, Any]) -> dict[str, Any]:
    r, g, b, a = m["color"]
    out: dict[str, Any] = {
        "color": [round(_srgb(r), 6), round(_srgb(g), 6), round(_srgb(b), 6), a],
        "metallic": m["metallic"],
        "roughness": m["roughness"],
    }
    if any(m["emissive"]):
        out["emissive"] = [round(_srgb(c), 6) for c in m["emissive"]]
        out["emissive_strength"] = m["emissive_strength"]
    if m["normal_scale"] != 1.0:
        out["normal_scale"] = m["normal_scale"]
    if m["occlusion_strength"] != 1.0:
        out["occlusion_strength"] = m["occlusion_strength"]
    if m.get("alpha_cutoff", 0.0) > 0.0:  # glTF's alpha MASK: leaves, grass
        out["alpha_cutoff"] = round(float(m["alpha_cutoff"]), 4)
    if m["textures"]:
        out["textures"] = {slot: texture_id(object_id, index)
                           for slot, index in m["textures"].items()}
    return out


def _import(module, file: Path, settings: dict[str, Any]) -> dict:
    try:
        return module.import_model(file, json.dumps(settings))
    except RuntimeError as e:
        raise ObjectError(str(e)) from None


def cook_object(objects_dir: Path, obj: ObjectDef) -> CookedObject:
    """An imported object's parts and package content, made by the engine from its source.
    Raises ObjectError when the model can't be imported."""
    module = engine.module()
    if module is None or not hasattr(module, "import_model"):
        raise ObjectError("importing models needs the engine module (_midgard), which isn't "
                          "available")
    if not obj.source:
        raise ObjectError("it has no model file")
    file = objects_dir / obj.source
    if not file.is_file():
        raise ObjectError(f"its model file '{obj.source}' is not in the objects folder")
    collider = obj.settings.get("collider", "box")
    if collider not in COLLIDERS:
        raise ObjectError(f"unknown collider '{collider}' (use one of {', '.join(COLLIDERS)})")
    settings = {k: obj.settings[k] for k in ("scale", "z_up") if k in obj.settings}
    model = _import(module, file, settings)
    warnings = list(model["warnings"])

    files: dict[str, tuple[str, bytes]] = {}
    for i, texture in enumerate(model["textures"]):
        files[texture_id(obj.id, i)] = (f"models/{obj.id}/tex{i}.ktx2", texture["ktx2"])
    # Levels of detail: the same parts (one per material, in the same order), simpler.
    lods: list[tuple[float, list[dict]]] = []
    for k, lod in enumerate(obj.settings.get("lods", []), start=1):
        lod_file = objects_dir / lod.get("source", "")
        if not lod.get("source") or not lod_file.is_file():
            warnings.append(f"level of detail {k}: '{lod.get('source')}' is not in the "
                            "objects folder; left out")
            continue
        try:
            lod_model = _import(module, lod_file, settings)
        except ObjectError as e:
            warnings.append(f"level of detail {k}: {e}; left out")
            continue
        if len(lod_model["parts"]) != len(model["parts"]):
            warnings.append(f"level of detail {k} has {len(lod_model['parts'])} parts (one per "
                            f"material) where the model has {len(model['parts'])}; left out")
            continue
        lods.append((float(lod.get("distance", 0.0)), lod_model["parts"]))
    parts: list[dict[str, Any]] = []
    part_materials: list[int] = []
    for i, part in enumerate(model["parts"]):
        part_materials.append(part["material"])
        files[mesh_id(obj.id, i)] = (f"models/{obj.id}/{i}.glb", part["glb"])
        mesh: dict[str, Any] = {"asset": mesh_id(obj.id, i)}
        for k, (distance, lod_parts) in enumerate(lods, start=1):
            files[mesh_id(obj.id, i, k)] = (f"models/{obj.id}/{i}.lod{k}.glb",
                                            lod_parts[i]["glb"])
            mesh.setdefault("lods", []).append({"asset": mesh_id(obj.id, i, k),
                                                "distance": distance})
        components: dict[str, Any] = {"mesh": mesh}
        if part["material"] >= 0:
            components["material"] = _material(obj.id, model["materials"][part["material"]])
        if collider in ("convex", "mesh"):
            components["collider"] = {"shape": collider}
        parts.append({"name": part["name"] or f"part {i}", "components": components})
    if collider == "box":
        lo, hi = model["bounds"][:3], model["bounds"][3:]
        parts.append({"name": "collider", "components": {
            "transform": {"position": [(a + b) / 2 for a, b in zip(lo, hi, strict=True)]},
            "collider": {"size": [max(b - a, MIN_BOX) for a, b in zip(lo, hi, strict=True)]}}})
        part_materials.append(-1)
    elif collider == "trunk":
        parts.append({"name": "collider", "components": trunk_collider(
            model["bounds"], float(obj.settings.get("trunk_width", TRUNK_WIDTH)))})
        part_materials.append(-1)
    elif collider == "shapes":
        scale = float(obj.settings.get("scale", 1.0))
        for k, shape in enumerate(obj.settings.get("shapes", [])):
            try:
                components = fitted_collider(shape, scale)
            except (KeyError, TypeError, ValueError) as e:
                warnings.append(f"collision shape {k + 1}: {e}; left out")
                continue
            if components is None:
                continue
            if shape.get("shape") == "convex":
                hull = objects_dir / str(shape.get("source", ""))
                if not shape.get("source") or not hull.is_file():
                    warnings.append(f"collision shape {k + 1}: its hull '{shape.get('source')}' is "
                                    "not in the objects folder; left out")
                    continue
                files[hull_id(obj.id, k)] = (f"models/{obj.id}/hull{k}.glb", hull.read_bytes())
                components["collider"]["mesh"] = hull_id(obj.id, k)
            parts.append({"name": f"collider {k + 1}", "components": components})
            part_materials.append(-1)
    return CookedObject(parts, files, warnings, list(model["materials"]), list(model["bounds"]),
                        part_materials)


def hull_id(object_id: str, index: int) -> str:
    return f"obj:{object_id}/hull{index}"


def fitted_collider(shape: dict[str, Any], scale: float = 1.0) -> dict[str, Any] | None:
    """A fitted collision shape (Skogr's, in the model's own space) as a part's components:
    {"shape": "capsule", "a": [x, y, z], "b": [x, y, z], "radius": r} (end to end from a to b:
    an upright capsule turned to lie along a-b), or {"shape": "convex", ...} (its mesh is added
    by the caller). Soft shapes and unknown ones: None."""
    kind = shape.get("shape")
    if kind == "capsule":
        a = [float(c) * scale for c in shape["a"]]
        b = [float(c) * scale for c in shape["b"]]
        r = float(shape["radius"]) * scale
        if r <= 0.0:
            raise ValueError("a capsule's radius is above 0")
        d = [q - p for p, q in zip(a, b, strict=True)]
        length = math.sqrt(sum(c * c for c in d))
        # R = Ry(yaw) Rx(pitch) takes +Y to (sin p sin y, cos p, sin p cos y)
        cos_pitch = max(-1.0, min(1.0, d[1] / length)) if length > 1e-9 else 1.0
        pitch = math.degrees(math.acos(cos_pitch)) if length > 1e-9 else 0.0
        yaw = math.degrees(math.atan2(d[0], d[2])) if length > 1e-9 else 0.0
        return {"transform": {"position": [(p + q) / 2 for p, q in zip(a, b, strict=True)],
                              "rotation": [round(pitch, 4), round(yaw, 4), 0.0]},
                "collider": {"shape": "capsule", "radius": round(r, 4),
                             "height": round(length + 2.0 * r, 4)}}
    if kind == "convex":
        return {"collider": {"shape": "convex"}}
    return None


def trunk_collider(bounds: list[float], width: float) -> dict[str, Any]:
    """A tree's trunk: an upright cylinder from the model's foot to its top, `width` metres
    across, round the model's own middle (its origin, where a tree's trunk stands) if that is
    within it, else the middle of its bounds."""
    lo, hi = bounds[:3], bounds[3:]
    x = 0.0 if lo[0] <= 0.0 <= hi[0] else (lo[0] + hi[0]) / 2
    z = 0.0 if lo[2] <= 0.0 <= hi[2] else (lo[2] + hi[2]) / 2
    height = max(hi[1] - lo[1], MIN_BOX)
    return {"transform": {"position": [x, (lo[1] + hi[1]) / 2, z]},
            "collider": {"shape": "cylinder", "radius": max(width, MIN_BOX) / 2,
                         "height": height}}


def model_material(obj: ObjectDef, cooked: CookedObject, index: int) -> dict[str, Any]:
    """A model's material as a material component, before the Material editor's changes."""
    return _material(obj.id, cooked.materials[index])


def object_material(obj: ObjectDef, cooked: CookedObject, index: int) -> dict[str, Any]:
    """A model's material as shown: the Material editor's version if it has one."""
    override = obj.settings.get("materials", {}).get(str(index))
    return dict(override) if override is not None else model_material(obj, cooked, index)


# ---- a cache, so the editor imports each model once per change ----------------------------

def _stamp(file: Path) -> tuple[int, int]:
    try:
        s = file.stat()
        return s.st_mtime_ns, s.st_size
    except OSError:
        return 0, 0


def object_files(objects_dir: Path, obj: ObjectDef) -> list[Path]:
    """Every file an imported object is made from: its model and levels of detail, and the
    buffers and images a .gltf refers to."""
    from urllib.parse import unquote
    out: list[Path] = []
    sources = [obj.source or ""] + [lod.get("source", "") for lod in
                                    obj.settings.get("lods", [])]
    for source in sources:
        if not source:
            continue
        file = objects_dir / source
        out.append(file)
        out += [file.parent / unquote(uri) for uri in gltf_dependencies(file)]
    return out


def _import_settings(obj: ObjectDef) -> dict[str, Any]:
    # (Material changes don't need the model imported again: see object_content.)
    return {k: v for k, v in obj.settings.items() if k != "materials"}


class ObjectCache:
    """Imported objects, made again when the object's settings or its files change: kept in
    memory while the files keep their times and sizes, and on disk (build/cache/objects/) by
    the files' contents, so a model is imported once however often it is cooked or the
    project opened."""

    def __init__(self, size: int = 32):
        self.size = size
        self._items: dict[tuple, CookedObject] = {}
        self._lock = threading.Lock()  # (the cache is filled from a worker thread too)
        self.imports = 0  # models actually imported (for tests)

    def ready(self, objects_dir: Path, obj: ObjectDef) -> bool:
        """Whether `cooked` would answer at once, from memory (no import, no disk)."""
        with self._lock:
            return self.key(objects_dir, obj) in self._items

    def key(self, objects_dir: Path, obj: ObjectDef) -> tuple:
        return (str(objects_dir), obj.id, json.dumps(_import_settings(obj), sort_keys=True),
                tuple((str(f), _stamp(f)) for f in object_files(objects_dir, obj)))

    def content_key(self, objects_dir: Path, obj: ObjectDef) -> str:
        return content_cache.key_of(
            "object", obj.id, _import_settings(obj),
            [(f.relative_to(objects_dir).as_posix() if f.is_relative_to(objects_dir) else
              f.name, content_cache.file_hash(f)) for f in object_files(objects_dir, obj)])

    def cooked(self, objects_dir: Path, obj: ObjectDef) -> CookedObject:
        key = self.key(objects_dir, obj)
        with self._lock:
            if key in self._items:
                return self._items[key]
        result = self._from_disk(objects_dir, obj)  # (the slow parts are outside the lock)
        if result is None:
            result = cook_object(objects_dir, obj)  # raises ObjectError
            with self._lock:
                self.imports += 1
            self._to_disk(objects_dir, obj, result)
        with self._lock:
            if len(self._items) >= self.size:
                self._items.pop(next(iter(self._items)))
            self._items[key] = result
        return result

    def _disk(self, objects_dir: Path) -> content_cache.DiskCache:
        return content_cache.DiskCache(content_cache.cache_dir(objects_dir.parent, "objects"))

    def _from_disk(self, objects_dir: Path, obj: ObjectDef) -> CookedObject | None:
        found = self._disk(objects_dir).get(self.content_key(objects_dir, obj))
        if found is None:
            return None
        data, blobs = found
        try:
            files = {cid: (path, blobs[blob]) for cid, (path, blob) in data["files"].items()}
            return CookedObject(data["parts"], files, data["warnings"], data["materials"],
                                data["bounds"], data["part_materials"])
        except (KeyError, TypeError, ValueError):
            return None

    def _to_disk(self, objects_dir: Path, obj: ObjectDef, result: CookedObject) -> None:
        names = {cid: f"{i}.bin" for i, cid in enumerate(sorted(result.files))}
        data = {"parts": result.parts, "warnings": result.warnings,
                "materials": result.materials, "bounds": result.bounds,
                "part_materials": result.part_materials,
                "files": {cid: [path, names[cid]] for cid, (path, _d) in result.files.items()}}
        self._disk(objects_dir).put(self.content_key(objects_dir, obj), data,
                                    {names[cid]: d for cid, (_p, d) in result.files.items()})


CACHE = ObjectCache()


def object_content(project, obj: ObjectDef) -> CookedObject:
    """What it takes to show an object: its parts, the meshes and textures they use (content
    id -> (path, data)) and its bounds. Imported objects come from the cache (raising
    ObjectError if the model can't be imported); those made in the editor are their template,
    with the meshes of the editor's primitives and of objects/."""
    from . import textures
    if obj.source:
        base = CACHE.cooked(project.objects_dir, obj)
        overrides = obj.settings.get("materials", {})
        parts = []
        for part, index in zip(base.parts, base.part_materials, strict=True):
            if index >= 0 and str(index) in overrides:
                part = {**part, "components": {**part["components"],
                                               "material": dict(overrides[str(index)])}}
            parts.append(part)
        content = CookedObject(parts, dict(base.files), list(base.warnings), base.materials,
                               base.bounds, base.part_materials)
    else:
        from .cook import BUILTIN_PREFIX, mesh_asset_data  # (cook uses this module)
        content = CookedObject(list(obj.parts), {}, [], [], template_bounds(obj.parts))
        for part in obj.parts:
            mesh = part.get("components", {}).get("mesh", {})
            for asset in [mesh.get("asset")] + [lod.get("asset") for lod in mesh.get("lods", [])]:
                if not asset or asset.startswith(BUILTIN_PREFIX) or asset in content.files:
                    continue
                data = mesh_asset_data(project, asset)
                if data is None:
                    content.warnings.append(f"mesh '{asset}' is not in the project")
                else:
                    content.files[asset] = (asset, data)
    # Surface shaders' settings, laid out for the engine (5.17).
    from . import surface_shaders
    content.parts = [{**part, "components": surface_shaders.drawn(
        project.root, part.get("components", {}))} if part.get("components") else part
        for part in content.parts]
    # Image files the materials use (the Material editor's choices).
    for part in content.parts:
        for texture in textures.components_textures(part.get("components", {})):
            if texture in content.files or textures.parse(texture) is None:
                continue
            data = textures.texture_data(project.root, texture)
            if data is None:
                content.warnings.append(f"texture '{textures.describe(texture)}' is not in the "
                                        "project (or can't be read)")
            else:
                content.files[texture] = (textures.pak_path(texture), data)
    return content


# ---- the object library -------------------------------------------------------------------

def new_object_id(taken: set[str], name: str) -> str:
    base = "obj_" + (re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_") or "object")
    found, n = base, 1
    while found in taken:
        n += 1
        found = f"{base}_{n}"
    return found


def model_files(objects_dir: Path) -> list[str]:
    """Model files in objects/ (relative, '/'-separated), in order."""
    if not objects_dir.is_dir():
        return []
    return sorted(f.relative_to(objects_dir).as_posix() for f in objects_dir.rglob("*")
                  if f.suffix.lower() in MODEL_SUFFIXES and f.is_file()
                  and not any(p.startswith(".") for p in f.relative_to(objects_dir).parts))


def new_models(objects_dir: Path, objects: list[ObjectDef]) -> list[str]:
    """Model files in objects/ that no object uses yet (as its model or a level of detail)."""
    used = set()
    for obj in objects:
        used.add(obj.source)
        used |= {lod.get("source") for lod in obj.settings.get("lods", [])}
    return [f for f in model_files(objects_dir) if f not in used]


def object_for_model(objects: list[ObjectDef], relative: str) -> ObjectDef:
    """A new object for a model file in objects/, named after it."""
    name = Path(relative).stem.replace("_", " ").replace("-", " ").strip().title() or "Object"
    return ObjectDef(new_object_id({o.id for o in objects}, name), name, relative, {})


def gltf_dependencies(file: Path) -> list[str]:
    """The relative files a .gltf refers to (buffers and images), as written in it."""
    if file.suffix.lower() != ".gltf":
        return []
    try:
        doc = json.loads(file.read_text("utf-8"))
    except (OSError, ValueError):
        return []
    uris = [item.get("uri", "") for key in ("buffers", "images") for item in doc.get(key, [])
            if isinstance(item, dict)]
    return [u for u in uris if u and not u.startswith("data:") and "://" not in u]


def copy_model(file: Path, objects_dir: Path) -> str:
    """Copies a model file from elsewhere into objects/<its name>/ with the files it refers to.
    Returns its path relative to objects/. A file already inside objects/ stays where it is."""
    file = file.resolve()
    objects_dir = objects_dir.resolve()
    if file.is_relative_to(objects_dir):
        return file.relative_to(objects_dir).as_posix()
    def same(existing: Path) -> bool:  # the same file imported again
        try:
            return existing.read_bytes() == file.read_bytes()
        except OSError:
            return False

    # Its own folder; never over another model of the same name.
    folder = objects_dir / file.stem
    n = 1
    while folder.exists() and not same(folder / file.name):
        n += 1
        folder = objects_dir / f"{file.stem}_{n}"
    folder.mkdir(parents=True, exist_ok=True)
    shutil.copy2(file, folder / file.name)
    from urllib.parse import unquote
    for uri in gltf_dependencies(file):
        src = (file.parent / unquote(uri)).resolve()
        if src.is_file() and src.is_relative_to(file.parent):
            dest = folder / unquote(uri)
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, dest)
    return (folder / file.name).relative_to(objects_dir).as_posix()


# ---- previews and thumbnails ------------------------------------------------------------

def template_bounds(parts: list[dict[str, Any]]) -> list[float]:
    """Roughly what a template made in the editor takes up: each part's unit box, scaled and
    placed (rotations taken as the worst case)."""
    lo, hi = [math.inf] * 3, [-math.inf] * 3
    for part in parts:
        t = part.get("components", {}).get("transform", {})
        p = t.get("position", [0, 0, 0])
        s = t.get("scale", [1, 1, 1])
        r = 0.5 * math.sqrt(sum(x * x for x in s)) if t.get("rotation") else None
        for i in range(3):
            half = r if r is not None else 0.5 * abs(s[i])
            lo[i], hi[i] = min(lo[i], p[i] - half), max(hi[i], p[i] + half)
    if lo[0] == math.inf:
        return [-0.5, -0.5, -0.5, 0.5, 0.5, 0.5]
    return lo + hi


class ObjectRenderer:
    """Draws one object on its own, offscreen, for the Object editor's preview and the
    thumbnails. Without the engine module or a Vulkan driver, render() returns None (and
    error says why)."""

    LIGHT = {"transform": {"rotation": [-45.0, 35.0, 0.0]},
             "light": {"type": "directional", "color": [1.0, 0.98, 0.94], "intensity": 1.0}}
    SETTINGS = {"sky": [0.16, 0.18, 0.22], "ambient": [0.42, 0.43, 0.47]}

    def __init__(self):
        module = engine.module()
        self.view = module.Viewport() if module is not None else None
        self.error = None if self.view is not None else "the engine module isn't available"
        self._size = (0, 0)
        self._sent: dict[str, int] = {}  # content id -> hash of what the view has

    def send(self, content_id: str, data: bytes) -> None:
        """A mesh (.glb) or texture (KTX2) for the view, if it doesn't have it already."""
        if self.view is None or self._sent.get(content_id) == hash(data):
            return
        if data[:4] == b"glTF":
            self.view.set_mesh(content_id, data)
        else:
            self.view.set_texture(content_id, data)
        self._sent[content_id] = hash(data)

    def render(self, object_id: str, parts: list[dict[str, Any]], bounds: list[float],
               width: int, height: int, yaw: float = 35.0, pitch: float = 22.0,
               zoom: float = 1.0, key_light: bool = False, clock: float = -1.0):
        """The object as an image (QImage), or None. Its meshes and textures must have been
        sent. key_light: the lights turn with the camera (so turning the view turns the object
        under them) and a lamp above and beside the camera shows off shine and reflections.
        clock: the seconds surface shaders see (5.17; negative: none)."""
        from PySide6.QtGui import QImage
        if self.view is None:
            return None
        try:
            if self._size != (width, height):
                self.view.attach_offscreen(width, height)
                self._size = (width, height)
            self.view.clear()
            if hasattr(self.view, "clock"):
                self.view.clock = clock
            self.view.set_settings(json.dumps(self.SETTINGS))
            self.view.set_object(object_id, json.dumps(parts))
            centre = [(bounds[i] + bounds[i + 3]) / 2 for i in range(3)]
            radius = max(0.5 * math.dist(bounds[:3], bounds[3:]), 0.05)
            fov = 40.0
            distance = zoom * radius / math.sin(math.radians(fov / 2)) * 1.05
            y, p = math.radians(yaw), math.radians(pitch)
            eye = [centre[0] + distance * math.cos(p) * math.sin(y),
                   centre[1] + distance * math.sin(p),
                   centre[2] + distance * math.cos(p) * math.cos(y)]
            light = self.LIGHT
            if key_light:
                light = {**self.LIGHT, "transform": {"rotation": [-25.0, yaw + 105.0, 0.0]}}
                for entity in self._key_lights(centre, eye, distance, y):
                    self.view.put_entity(json.dumps(entity))
            self.view.put_entity(json.dumps({"id": "light", "name": "Light",
                                             "components": light}))
            self.view.put_entity(json.dumps({"id": "preview", "name": "Preview",
                                             "components": {"object": {"id": object_id}}}))
            self.view.set_camera(eye, centre, fov)
            self.view.render()
            pixels = self.view.read_pixels()
        except RuntimeError as e:  # no Vulkan driver, or a part the engine refused
            self.error = str(e)
            self.view = None if "Vulkan" in str(e) else self.view
            return None
        self.error = None
        return QImage(pixels, width, height, QImage.Format.Format_RGBA8888).copy()


    KEY_LIGHT = {"type": "point", "color": [1.0, 0.97, 0.92]}

    def _key_lights(self, centre: list[float], eye: list[float], distance: float,
                    yaw: float) -> list[dict[str, Any]]:
        """A lamp up and to the left of the camera, as bright on the object at any zoom: its
        highlight shows how shiny each part of the material is."""
        right = [math.cos(yaw), 0.0, -math.sin(yaw)]
        to_eye = [e - c for e, c in zip(eye, centre, strict=True)]
        place = [c + 0.9 * t - 0.5 * distance * r + (0.6 * distance if i == 1 else 0.0)
                 for i, (c, t, r) in enumerate(zip(centre, to_eye, right, strict=True))]
        reach = math.dist(place, centre)
        return [{"id": "key light", "name": "Key light",
                 "components": {"transform": {"position": place},
                                "light": {**self.KEY_LIGHT, "intensity": 1.8 * reach * reach,
                                          "range": reach * 4.0}}}]


_shared: ObjectRenderer | None = None


def shared_renderer() -> ObjectRenderer:
    """The one offscreen renderer the Objects panel and the Material editor draw with (made
    when first needed)."""
    global _shared
    if _shared is None:
        _shared = ObjectRenderer()
    return _shared
