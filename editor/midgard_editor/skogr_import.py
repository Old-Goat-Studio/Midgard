# SPDX-License-Identifier: Apache-2.0
"""Importing a biome made in Skogr (its "Export for game engines" package) into a world type.

A package is a folder: biome.json (format "skogr-biome-package") and meshes/*.glb. Each variant
of each tree, plant and rock type becomes an object (its model copied into the project's
objects/skogr/<biome>/ folder, its simpler LOD drawn from a distance, and Skogr's collision as
the object's "shapes" collider: capsules round trunks, a convex hull per rock; small plants,
vines and grass let the player through). Each item's population rule becomes a placement rule:

    density (per 100 m^2)  -> spacing and chance (one candidate a cell;
                              chance = density x cell / 100)
    variants               -> "variants": one picked per placement
    patch size and cover   -> "patch"
    near support (vines)   -> "near": within that distance of the biome's trees and rocks
    slope                  -> slope
    water depth window     -> height above the sea (depth d below the surface = height -d)
    height window (a share of the terrain's height range) -> height above the sea, from the world
                              type's base and height scale (approximate: a note says so)
    grass coverage         -> a 2 x 2 m patch of clumps per cell of 2 m, chance = the coverage
    ground (colour and normal map, tile size, tint, normal strength and flip)
                           -> the world type's ground texture: copied into textures/skogr/<biome>/
                              (the tint, strength and flip worked into the pictures), set on the
                              biome of the same name (lush and dry), else the Grass layer
                              (and Dry grass, if that has none)

Rules come in with salts "skogr:<biome>:<item>": importing the biome again replaces them (and
its objects), leaving the world type's other rules alone. A world-type biome of the same name, if
there is one, is the only one they grow in.
"""
from __future__ import annotations

import copy
import json
import math
import re
import shutil
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from .objects import ObjectDef

FORMAT = "skogr-biome-package"
MAX_RULES = 16          # the engine's kMaxPlacementRules
OPEN = 20.0             # Skogr's water-depth limits at +/- this are open
GRASS_SPACING = 2.0     # m: a grass patch mesh covers this square


class SkogrError(Exception):
    """A package that can't be imported. The message is shown to the user."""


@dataclass
class ImportResult:
    name: str
    recipe: dict[str, Any]
    objects: list[str] = field(default_factory=list)
    rules: int = 0
    warnings: list[str] = field(default_factory=list)


def slug(name: str) -> str:
    return re.sub(r"[^a-z0-9]+", "_", name.lower()).strip("_") or "biome"


# The game keeps about 10,000 placed objects round the player (PlacedObjects::kMaxInstances),
# nearest first; a dense biome fills that in a hundred metres or so. The import leaves some of
# it for the world type's other rules, and sets each rule's Distance to what fits.
REACH_BUDGET = 8000
MIN_REACH = 30.0


def _per_m2(rule: dict[str, Any]) -> float:
    """Objects a square metre a rule places where it grows: a chance in each cell, thinned by its
    patches (a rule that grows only near others, or in some biomes, is counted in full)."""
    cell = max(float(rule.get("spacing", 1.0)), 0.1)
    cover = float(rule.get("patch", {}).get("cover", 1.0)) if rule.get("patch") else 1.0
    return float(rule.get("chance", 0.0)) / (cell * cell) * min(max(cover, 0.0), 1.0)


def fit_reach(rules: list[dict[str, Any]], others: list[dict[str, Any]] | None = None
              ) -> tuple[float, float]:
    """Sets each of `rules`' Distance to what fits the game's budget of placed objects, given
    the `others` (a world type's other rules, whose Distances stay): the farthest reach where the
    count round the player is within it. Returns (reach, objects a square metre in all); a
    Distance already shorter is kept."""
    def total(reach: float) -> float:
        # (the rules the import may shorten, at the reach asked; the others at their own)
        mine = sum(_per_m2(r) * math.pi * min(reach, float(r.get("distance", 100.0))) ** 2
                   for r in rules)
        fixed = sum(_per_m2(r) * math.pi * float(r.get("distance", 100.0)) ** 2
                    for r in (others or []))
        return mine + fixed
    far = max([float(r.get("distance", 100.0)) for r in rules] or [MIN_REACH])
    density = sum(_per_m2(r) for r in rules)
    if total(far) <= REACH_BUDGET:
        return far, density
    lo, hi = 0.0, far
    for _ in range(40):
        mid = (lo + hi) / 2
        lo, hi = (mid, hi) if total(mid) <= REACH_BUDGET else (lo, mid)
    reach = max(lo, MIN_REACH)
    for r in rules:
        r["distance"] = round(min(float(r.get("distance", reach)), reach), 1)
    return reach, density


def _spacing_chance(density_per_100m2: float, min_spacing: float) -> tuple[float, float]:
    """One candidate a cell of `spacing` metres with `chance`: density / 100 a square metre."""
    d = max(float(density_per_100m2), 0.0)
    if d <= 0.0:
        return 10.0, 0.0
    s = max(float(min_spacing), 1.0)
    c = d * s * s / 100.0
    if c > 1.0:
        s, c = 10.0 / math.sqrt(d), 1.0
    return round(min(max(s, 0.5), 1000.0), 3), round(min(c, 1.0), 4)


def _heights(rules: dict[str, Any], terrain: dict[str, Any], notes: list[str],
             who: str) -> list[float]:
    """The height-above-sea window for Skogr's water-depth and height-share windows."""
    lo, hi = -1e6, 1e6
    dmin, dmax = float(rules.get("depth_min", -OPEN)), float(rules.get("depth_max", 0.0))
    if dmax < OPEN - 1e-6:
        lo = -dmax
    if dmin > -OPEN + 1e-6:
        hi = -dmin
    hmin, hmax = float(rules.get("height_min", 0.0)), float(rules.get("height_max", 1.0))
    if hmin > 1e-6 or hmax < 1.0 - 1e-6:
        base, scale = float(terrain.get("base", 8.0)), float(terrain.get("height_scale", 60.0))
        sea = float(terrain.get("sea_level", 0.0))
        low, high = base - scale - sea, base + scale - sea
        lo = max(lo, low + hmin * (high - low))
        hi = min(hi, low + hmax * (high - low))
        notes.append(f"{who}: its height window ({hmin:g} to {hmax:g} of the terrain's range) "
                     f"became {lo:.0f} to {hi:.0f} m above the sea, from this world type's base "
                     "and height scale; adjust it to suit the ground")
    if lo > hi:
        lo, hi = hi, lo
    return [round(lo, 3), round(hi, 3)]


def _bake(src: Path, dest: Path, tint: list[float] | None = None, strength: float = 1.0,
          flip_green: bool = False) -> None:
    """A picture copied, with a colour map's tint multiplied in, or a normal map's strength and
    green flip (DirectX to OpenGL) worked in; copied as it is when nothing changes."""
    changed = (tint is not None and any(abs(c - 1.0) > 1e-3 for c in tint)
               or abs(strength - 1.0) > 1e-3 or flip_green)
    if not changed:
        shutil.copy2(src, dest)
        return
    from PIL import Image
    image = Image.open(src)
    image.load()
    bands = list(image.split())
    for i in range(min(3, len(bands))):
        if tint is not None:
            k = max(float(tint[i]), 0.0)
            bands[i] = bands[i].point([min(255, round(v * k)) for v in range(256)])
        if abs(strength - 1.0) > 1e-3 and i < 2:  # (the x and y of the normal, about flat)
            bands[i] = bands[i].point(
                [min(255, max(0, round(128 + (v - 128) * strength))) for v in range(256)])
        if flip_green and i == 1:
            bands[i] = bands[i].point([255 - v for v in range(256)])
    Image.merge(image.mode, bands).save(dest)


def _import_ground(project, folder: Path, bslug: str, name: str, ground: dict[str, Any],
                   terrain: dict[str, Any], on_biome: bool, notes: list[str]) -> None:
    """The biome's ground pictures into the project, and onto the world type's ground."""
    from . import textures
    dest = Path(project.root) / "textures" / "skogr" / bslug
    maps: dict[str, str] = {}
    for slot, key in (("base_color", "colour"), ("normal", "normal")):
        rel = ground.get(key)
        if not rel:
            continue
        src = (folder / str(rel)).resolve()
        if not src.is_file() or not src.is_relative_to(folder.resolve()):
            notes.append(f"its ground {key} picture '{rel}' isn't in the package")
            continue
        dest.mkdir(parents=True, exist_ok=True)
        out = dest / f"ground_{key}{src.suffix.lower()}"
        try:
            if slot == "base_color":
                _bake(src, out, tint=[float(c) for c in ground.get("tint", [1, 1, 1])])
            else:
                _bake(src, out, strength=float(ground.get("normal_strength", 1.0)),
                      flip_green=bool(ground.get("normal_flip", False)))
        except (OSError, ValueError) as e:
            notes.append(f"its ground {key} picture can't be read: {e}")
            continue
        maps[slot] = textures.ref(out.relative_to(project.root).as_posix(), slot)
    if not maps:
        return
    layer = {"textures": maps, "tile": max(float(ground.get("tile", 4.0)), 0.1)}
    biomes = terrain.get("biomes", [])
    if on_biome:
        for b in biomes:
            if b.get("name") == name:
                b["texture"] = dict(layer)
                b["dry_texture"] = dict(layer)
        notes.append(f"its ground pictures are on the biome '{name}' (lush and dry)")
        return
    layers = terrain.setdefault("ground", {})
    layers["grass"] = dict(layer)
    note = "its ground pictures are on the Grass ground layer"
    if not (layers.get("dry_grass") or {}).get("textures"):
        layers["dry_grass"] = dict(layer)
        note += " and Dry grass"
    notes.append(note + " (World types > Ground Textures changes that)")


def import_biome(project, folder, recipe: dict[str, Any]) -> ImportResult:
    """Objects in the project (made now) and a new recipe (the caller saves it, one undoable
    step) with the biome's placement rules."""
    folder = Path(folder)
    try:
        doc = json.loads((folder / "biome.json").read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise SkogrError(f"{folder} has no Skogr biome (biome.json): {e}") from None
    if doc.get("format") != FORMAT:
        raise SkogrError("biome.json isn't a Skogr biome package (Skogr: File > Export for game "
                         "engines)")
    if int(doc.get("version", 0)) > 1:
        raise SkogrError(f"this package is version {doc['version']}, newer than this editor "
                         "reads (1)")
    name = str(doc.get("name") or folder.name)
    bslug = slug(name)
    prefix = f"skogr:{bslug}:"
    new_recipe = copy.deepcopy(recipe)
    terrain = new_recipe.setdefault("terrain", {})
    kept = [r for r in terrain.get("placements", [])
            if not str(r.get("salt", "")).startswith(prefix)]
    notes: list[str] = []
    biome_names = [b.get("name") for b in terrain.get("biomes", [])]
    in_biome = [name] if name in biome_names else []

    # the models, into objects/skogr/<biome>/ (a biome imported again replaces its objects)
    for old in project.objects():
        if old.id.startswith(f"obj_skogr_{bslug}_"):
            project.delete_object(old.id)
    dest = Path(project.objects_dir) / "skogr" / bslug
    if dest.exists():
        shutil.rmtree(dest)
    dest.mkdir(parents=True)
    for f in (folder / "meshes").glob("*.glb"):
        shutil.copy2(f, dest / f.name)

    def source(rel: str) -> str:
        return f"skogr/{bslug}/{Path(rel).name}"

    objects: list[str] = []
    rules: list[dict[str, Any]] = []
    supports: list[str] = []          # trees and rocks: what vines need near them

    def make(item_id: str, k: int, title: str, mesh: str, shapes: list, lods: list) -> str:
        oid = f"obj_skogr_{bslug}_{item_id}_{k}"
        fitted = []
        for s in shapes:
            if s.get("shape") == "capsule":
                fitted.append({k2: s[k2] for k2 in ("shape", "a", "b", "radius")})
            elif s.get("shape") == "convex" and s.get("mesh"):
                fitted.append({"shape": "convex", "source": source(s["mesh"])})
        settings: dict[str, Any] = {"collider": "shapes" if fitted else "none"}
        if fitted:
            settings["shapes"] = fitted
        if lods:
            settings["lods"] = [{"source": source(lod["mesh"]), "distance": float(lod["distance"])}
                                for lod in lods]
        project.put_object(ObjectDef(oid, title, source(mesh), settings))
        objects.append(oid)
        return oid

    for sp in doc.get("species", []):
        ids = [make(sp["id"], k, f"{sp['name']} {k + 1}", v["mesh"], v.get("collision", []),
                    v.get("lods", []))
               for k, v in enumerate(sp.get("variants", []))]
        if not ids:
            continue
        r = sp.get("rules", {})
        spacing, chance = _spacing_chance(r.get("density", 0.0), r.get("spacing", 0.0))
        soft = all(s.get("shape") != "capsule"
                   for v in sp["variants"] for s in v.get("collision", []))
        tall = float(sp.get("height", 5.0))
        rule = {"variants": ids, "spacing": spacing, "chance": chance,
                "slope": [float(r.get("slope_min", 0.0)), float(r.get("slope_max", 35.0))],
                "height": _heights(r, terrain, notes, sp["name"]), "scale": [0.9, 1.1],
                "align": 0.0,
                "distance": 80.0 if soft else round(min(400.0, max(150.0, tall * 25.0)), 1),
                "salt": prefix + sp["id"]}
        if float(r.get("patch_cover", 1.0)) < 1.0:
            rule["patch"] = {"size": max(float(r.get("patch_size", 12.0)), 1.0),
                             "cover": float(r["patch_cover"])}
        if float(r.get("near_support", 0.0)) > 0.0:
            rule["near"] = {"distance": min(float(r["near_support"]), 100.0)}
        elif sp.get("trunk_type") != "Vine":
            supports += ids
        if in_biome:
            rule["biomes"] = in_biome
        rules.append(rule)
    for rk in doc.get("rocks", []):
        ids = [make(rk["id"], k, f"{rk['name']} {k + 1}", v["mesh"], v.get("collision", []), [])
               for k, v in enumerate(rk.get("variants", []))]
        if not ids:
            continue
        supports += ids
        r = rk.get("rules", {})
        spacing, chance = _spacing_chance(r.get("density", 0.0), r.get("spacing", 0.0))
        rule = {"variants": ids, "spacing": spacing, "chance": chance,
                "slope": [float(r.get("slope_min", 0.0)), float(r.get("slope_max", 90.0))],
                "height": _heights(r, terrain, notes, rk["name"]), "scale": [0.8, 1.2],
                "align": 0.5,
                "distance": 150.0, "salt": prefix + rk["id"]}
        if float(r.get("patch_cover", 1.0)) < 1.0:
            rule["patch"] = {"size": max(float(r.get("patch_size", 12.0)), 1.0),
                             "cover": float(r["patch_cover"])}
        if in_biome:
            rule["biomes"] = in_biome
        rules.append(rule)
    for gr in doc.get("grass", []):
        patch = gr.get("patch")
        if not patch:
            continue
        oid = make(gr["id"], 0, gr["name"], patch["mesh"], [], [])
        r = gr.get("rules", {})
        rule = {"object": oid, "spacing": float(patch.get("side", GRASS_SPACING)),
                "chance": round(min(max(float(r.get("density", 0.85)), 0.0), 1.0), 4),
                "slope": [float(r.get("slope_min", 0.0)), float(r.get("slope_max", 35.0))],
                "height": _heights(r, terrain, notes, gr["name"]), "scale": [0.85, 1.15],
                "align": 1.0,
                "distance": 60.0, "salt": prefix + gr["id"]}
        if float(r.get("patch_cover", 1.0)) < 1.0:
            rule["patch"] = {"size": max(float(r.get("patch_size", 10.0)), 1.0),
                             "cover": float(r["patch_cover"])}
        if in_biome:
            rule["biomes"] = in_biome
        rules.append(rule)
    for rule in rules:                      # vines: near the biome's trees and rocks
        if "near" in rule:
            if supports:
                rule["near"]["objects"] = supports
            else:
                del rule["near"]
                notes.append(f"{rule['salt'][len(prefix):]}: nothing in the biome to climb, so it "
                             "grows anywhere")
    if isinstance(doc.get("ground"), dict):
        _import_ground(project, folder, bslug, name, doc["ground"], terrain, bool(in_biome),
                       notes)
    if len(kept) + len(rules) > MAX_RULES:
        raise SkogrError(f"'{name}' has {len(rules)} rules and this world type {len(kept)} others: "
                         f"at most {MAX_RULES} in all. Remove some rules first.")
    nominal = max([float(r.get("distance", 0.0)) for r in rules] or [0.0])
    reach, density = fit_reach(rules, kept)
    if reach < nominal - 0.5:
        notes.append(f"'{name}' is dense (about {density:.2f} objects a square metre where it "
                     "grows). The game keeps about 10,000 placed objects round the player, so "
                     f"its rules show to about {reach:.0f} m, not the {nominal:.0f} m they would "
                     "reach if there were room. A larger Spacing, a lower Chance or a smaller "
                     "patch Cover in a rule reaches farther")
    terrain["placements"] = kept + rules
    if not in_biome and biome_names:
        notes.append(f"No biome here is called '{name}', so its rules grow in every biome: choose "
                     "theirs in the Biomes column")
    return ImportResult(name, new_recipe, objects, len(rules), notes)
