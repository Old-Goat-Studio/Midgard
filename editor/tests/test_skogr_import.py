# SPDX-License-Identifier: Apache-2.0
"""Importing a Skogr biome package: objects with fitted colliders, and placement rules."""
import json
import math
import struct

import pytest

from midgard_editor import engine, world_types
from midgard_editor.objects import cook_object, fitted_collider
from midgard_editor.skogr_import import SkogrError, fit_reach, import_biome

needs_import = pytest.mark.skipif(
    engine.module() is None or not hasattr(engine.module(), "import_model"),
    reason="the engine module (with import_model) isn't built here")


def glb(mask: bool = False) -> bytes:
    """A unit quad (+ a second material with alpha MASK when `mask`), as a .glb."""
    pos = [(-0.5, 0, 0), (0.5, 0, 0), (0.5, 1, 0), (-0.5, 1, 0)]
    nrm = [(0, 0, 1)] * 4
    uv = [(0, 1), (1, 1), (1, 0), (0, 0)]
    idx = [0, 1, 2, 0, 2, 3]
    data = (b"".join(struct.pack("<3f", *p) for p in pos)
            + b"".join(struct.pack("<3f", *n) for n in nrm)
            + b"".join(struct.pack("<2f", *t) for t in uv) + struct.pack("<6I", *idx))
    views = [{"buffer": 0, "byteOffset": 0, "byteLength": 48},
             {"buffer": 0, "byteOffset": 48, "byteLength": 48},
             {"buffer": 0, "byteOffset": 96, "byteLength": 32},
             {"buffer": 0, "byteOffset": 128, "byteLength": 24}]
    acc = [{"bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3", "min": [-0.5, 0, 0],
            "max": [0.5, 1, 0]},
           {"bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC3"},
           {"bufferView": 2, "componentType": 5126, "count": 4, "type": "VEC2"},
           {"bufferView": 3, "componentType": 5125, "count": 6, "type": "SCALAR"}]
    mat = {"name": "leaves", "pbrMetallicRoughness": {"baseColorFactor": [0.3, 0.6, 0.2, 1]}}
    if mask:
        mat.update(alphaMode="MASK", alphaCutoff=0.5)
    doc = {"asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}],
           "nodes": [{"mesh": 0}],
           "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                                       "indices": 3, "material": 0}]}],
           "materials": [mat], "accessors": acc, "bufferViews": views,
           "buffers": [{"byteLength": len(data)}]}
    js = json.dumps(doc).encode()
    js += b" " * (-len(js) % 4)
    return (struct.pack("<III", 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(data))
            + struct.pack("<II", len(js), 0x4E4F534A) + js
            + struct.pack("<II", len(data), 0x004E4942) + data)


def package(folder, name="Forest", oak_variants=2, oak_density=1.6):
    meshes = folder / "meshes"
    meshes.mkdir(parents=True)
    for f in ("oak_0", "oak_1", "oak_0_lod1", "oak_1_lod1", "ivy_0", "boulder_0", "boulder_0_hull0",
              "grass_patch"):
        (meshes / f"{f}.glb").write_bytes(glb(mask=f.startswith(("oak", "ivy", "grass"))))
    cap = {"shape": "capsule", "a": [0, -0.1, 0], "b": [0.2, 3.0, 0.1], "radius": 0.22}
    doc = {"format": "skogr-biome-package", "version": 1, "name": name, "type": "Forest",
           "species": [
               {"id": "oak", "name": "Oak", "trunk_type": "Single trunk", "height": 8,
                "rules": {"density": oak_density, "spacing": 4.5, "slope_min": 0, "slope_max": 30,
                          "depth_min": -20, "depth_max": 0, "patch_size": 16, "patch_cover": 0.7},
                "variants": [{"mesh": f"meshes/oak_{k}.glb", "collision": [cap],
                              "lods": [{"mesh": f"meshes/oak_{k}_lod1.glb", "distance": 40}]}
                             for k in range(oak_variants)]},
               {"id": "ivy", "name": "Ivy", "trunk_type": "Vine", "height": 5,
                "rules": {"density": 2.5, "near_support": 2.0, "depth_max": 0},
                "variants": [{"mesh": "meshes/ivy_0.glb",
                              "collision": [{"shape": "soft", "radius": 2, "height": 5}]}]}],
           "rocks": [{"id": "boulder", "name": "Boulder",
                      "rules": {"density": 0.8, "depth_min": -20, "depth_max": 20},
                      "variants": [{"mesh": "meshes/boulder_0.glb",
                                    "collision": [{"shape": "convex", "points": [[0, 0, 0]],
                                                   "mesh": "meshes/boulder_0_hull0.glb"}]}]}],
           "grass": [{"id": "grass", "name": "Undergrowth",
                      "rules": {"density": 0.7, "height_max": 0.5},
                      "patch": {"mesh": "meshes/grass_patch.glb", "side": 2.0}, "clumps": []}]}
    (folder / "biome.json").write_text(json.dumps(doc))
    return folder


def test_a_skogr_biome_becomes_objects_and_rules(project, tmp_path):
    recipe = {"terrain": {"base": 8, "height_scale": 60, "sea_level": 0,
                          "biomes": [{"name": "Forest"}],
                          "placements": [{"object": "obj_mine", "salt": "mine"}]}}
    result = import_biome(project, package(tmp_path / "pkg"), recipe)
    assert result.name == "Forest" and result.rules == 4
    rules = result.recipe["terrain"]["placements"]
    assert rules[0] == {"object": "obj_mine", "salt": "mine"}  # the world type's own stay
    oak, ivy, rock, grass = rules[1:]
    assert oak["variants"] == ["obj_skogr_forest_oak_0", "obj_skogr_forest_oak_1"]
    # density 1.6 per 100 m^2 at 4.5 m cells: chance 1.6 x 4.5^2 / 100
    assert oak["spacing"] == 4.5 and oak["chance"] == pytest.approx(0.324, abs=1e-3)
    assert oak["patch"] == {"size": 16.0, "cover": 0.7}
    assert oak["height"] == [-0.0, 1e6] and oak["biomes"] == ["Forest"]
    assert ivy["near"] == {"distance": 2.0, "objects": [*oak["variants"], *rock["variants"]]}
    assert rock["height"] == [-1e6, 1e6]  # its water-depth window was open (+/-20): no limit
    assert grass["object"] == "obj_skogr_forest_grass_0" and grass["chance"] == 0.7
    assert any("height window" in n for n in result.warnings)  # grass's share of the range
    # objects: the models copied in, Skogr's collision as fitted shapes, the LOD
    oak0 = project.object("obj_skogr_forest_oak_0")
    assert oak0.source == "skogr/forest/oak_0.glb"
    assert (project.objects_dir / oak0.source).is_file()
    assert oak0.settings["collider"] == "shapes"
    assert oak0.settings["shapes"][0]["shape"] == "capsule"
    assert oak0.settings["lods"] == [{"source": "skogr/forest/oak_0_lod1.glb", "distance": 40.0}]
    assert project.object("obj_skogr_forest_ivy_0").settings == {"collider": "none"}
    assert project.object("obj_skogr_forest_boulder_0").settings["shapes"] == [
        {"shape": "convex", "source": "skogr/forest/boulder_0_hull0.glb"}]
    # every variant is packed with the game
    assert set(oak["variants"]) <= set(world_types.placement_objects(result.recipe))


def test_importing_again_replaces_the_biome(project, tmp_path):
    first = import_biome(project, package(tmp_path / "a"), {"terrain": {}})
    again = import_biome(project, package(tmp_path / "b", oak_variants=1), first.recipe)
    assert len(again.recipe["terrain"]["placements"]) == 4
    assert project.object("obj_skogr_forest_oak_1") is None  # gone with the variant
    assert project.object("obj_skogr_forest_oak_0") is not None


def test_what_cant_be_imported(project, tmp_path):
    with pytest.raises(SkogrError):
        import_biome(project, tmp_path, {"terrain": {}})  # no biome.json
    full = {"terrain": {"placements": [{"object": f"o{i}"} for i in range(14)]}}
    with pytest.raises(SkogrError, match="at most 16"):
        import_biome(project, package(tmp_path / "p"), full)


def test_a_fitted_capsule_lies_along_its_ends():
    c = fitted_collider({"shape": "capsule", "a": [1, 0, 2], "b": [1 + 3, 4, 2], "radius": 0.5})
    assert c["collider"] == {"shape": "capsule", "radius": 0.5, "height": 6.0}  # 5 + 2 x 0.5
    assert c["transform"]["position"] == [2.5, 2.0, 2.0]
    pitch, yaw, roll = (math.radians(a) for a in c["transform"]["rotation"])
    # R = Ry(yaw) Rx(pitch) takes +Y to the axis
    axis = (math.sin(pitch) * math.sin(yaw), math.cos(pitch), math.sin(pitch) * math.cos(yaw))
    assert axis == pytest.approx((0.6, 0.8, 0.0), abs=1e-6)
    assert fitted_collider({"shape": "soft", "radius": 1, "height": 2}) is None


@needs_import
def test_imported_skogr_objects_cook_with_their_colliders_and_cut_out_leaves(project, tmp_path):
    import_biome(project, package(tmp_path / "pkg"), {"terrain": {}})
    oak = cook_object(project.objects_dir, project.object("obj_skogr_forest_oak_0"))
    colliders = [p["components"]["collider"] for p in oak.parts if "collider" in p["components"]]
    assert colliders and colliders[0]["shape"] == "capsule"
    leaves = [p["components"]["material"] for p in oak.parts if "material" in p["components"]]
    assert leaves[0]["alpha_cutoff"] == pytest.approx(0.5)
    rock = cook_object(project.objects_dir, project.object("obj_skogr_forest_boulder_0"))
    hull = [p["components"]["collider"] for p in rock.parts if "collider" in p["components"]]
    assert hull == [{"shape": "convex", "mesh": "obj:obj_skogr_forest_boulder_0/hull0"}]
    assert "obj:obj_skogr_forest_boulder_0/hull0" in rock.files


def ground_package(folder, **ground):
    """The package, with a 2 x 2 colour map (mid grey, opaque) and a normal map (a tilted one)."""
    from PIL import Image
    package(folder)
    (folder / "textures").mkdir()
    Image.new("RGB", (2, 2), (200, 100, 50)).save(folder / "textures" / "ground_colour.png")
    Image.new("RGB", (2, 2), (160, 100, 255)).save(folder / "textures" / "ground_normal.png")
    doc = json.loads((folder / "biome.json").read_text())
    doc["ground"] = {"colour": "textures/ground_colour.png", "normal": "textures/ground_normal.png",
                     "tint": [1.0, 1.0, 1.0], "tile": 2.5, "normal_strength": 1.0,
                     "normal_flip": False, **ground}
    (folder / "biome.json").write_text(json.dumps(doc))
    return folder


def test_a_biomes_ground_pictures_go_onto_the_grass_layers(project, tmp_path):
    from PIL import Image

    from midgard_editor import textures
    result = import_biome(project, ground_package(tmp_path / "pkg"), {"terrain": {}})
    ground = result.recipe["terrain"]["ground"]
    grass = ground["grass"]
    assert grass["tile"] == 2.5 and set(grass["textures"]) == {"base_color", "normal"}
    relative, srgb = textures.parse(grass["textures"]["base_color"])
    assert relative == "textures/skogr/forest/ground_colour.png" and srgb
    assert textures.parse(grass["textures"]["normal"])[1] is False  # (linear)
    assert (project.root / relative).is_file()
    assert ground["dry_grass"] == grass  # (it had none)
    assert Image.open(project.root / relative).getpixel((0, 0)) == (200, 100, 50)  # (as it was)
    assert any("Grass ground layer" in w for w in result.warnings)
    # The world type's ground textures include them (so they are cooked and drawn).
    assert set(world_types.ground_textures(result.recipe)) == set(grass["textures"].values())


def test_the_tint_normal_strength_and_green_flip_are_worked_into_the_pictures(project, tmp_path):
    from PIL import Image
    result = import_biome(project, ground_package(
        tmp_path / "pkg", tint=[0.5, 1.0, 0.0], normal_strength=0.5, normal_flip=True),
        {"terrain": {}})
    assert result.recipe["terrain"]["ground"]["grass"]["tile"] == 2.5
    folder = project.root / "textures" / "skogr" / "forest"
    assert Image.open(folder / "ground_colour.png").getpixel((0, 0)) == (100, 100, 0)
    # x: 128 + (160 - 128) / 2 = 144; y flipped (100 -> 155) about flat 128 at half strength:
    # 128 + (100 - 128) / 2 = 114, then 255 - 114 = 141; z untouched.
    assert Image.open(folder / "ground_normal.png").getpixel((0, 0)) == (144, 141, 255)


def test_ground_pictures_go_on_the_biome_of_the_same_name_and_keep_other_layers(project, tmp_path):
    recipe = {"terrain": {"biomes": [{"name": "Forest"}, {"name": "Desert"}],
                          "ground": {"grass": {"textures": {"base_color": "tex:mine.png"}}}}}
    result = import_biome(project, ground_package(tmp_path / "pkg"), recipe)
    terrain = result.recipe["terrain"]
    assert terrain["biomes"][0]["texture"]["tile"] == 2.5
    assert terrain["biomes"][0]["dry_texture"] == terrain["biomes"][0]["texture"]
    assert "texture" not in terrain["biomes"][1]
    assert terrain["ground"]["grass"]["textures"] == {"base_color": "tex:mine.png"}  # (untouched)
    assert any("biome 'Forest'" in w for w in result.warnings)


def test_a_missing_or_outside_ground_picture_is_said_and_skipped(project, tmp_path):
    result = import_biome(project, ground_package(
        tmp_path / "pkg", colour="textures/nope.png", normal="../outside.png"), {"terrain": {}})
    assert "ground" not in result.recipe["terrain"]
    assert sum("isn't in the package" in w for w in result.warnings) == 2
    assert not (project.root / "textures" / "skogr").exists()


def test_a_rules_reach_is_what_the_games_budget_of_placed_objects_allows():
    # Spruce as Skogr had it: a tree every 1.58 m in patches 70 % covered, shown to 300 m.
    spruce = {"spacing": 1.581, "chance": 1.0, "patch": {"size": 16.0, "cover": 0.7},
              "distance": 300.0}
    undergrowth = {"spacing": 2.0, "chance": 0.5, "distance": 80.0}
    rules = [dict(spruce), dict(undergrowth)]
    reach, density = fit_reach(rules)
    assert 60.0 < reach < 100.0  # (not 300: 8,000 objects fill a circle that size)
    assert density == pytest.approx(0.28 + 0.125, abs=0.01)
    assert rules[0]["distance"] == pytest.approx(reach, abs=0.1)
    assert rules[1]["distance"] == pytest.approx(reach, abs=0.1)  # (80 m, trimmed with it)
    near = [{"spacing": 12.0, "chance": 0.2, "distance": 20.0}, dict(spruce)]
    fit_reach(near)
    assert near[0]["distance"] == 20.0  # (a rule shorter than the reach keeps its own)
    # What the reach holds is the budget, as a count of objects in the circle.
    count = sum(math.pi * min(reach, r["distance"]) ** 2 * r["chance"] / r["spacing"] ** 2
                * (r["patch"]["cover"] if "patch" in r else 1.0) for r in (spruce, undergrowth))
    assert count == pytest.approx(8000, rel=0.15)
    # A thin biome keeps its distances; the world type's other rules use up some of the budget.
    thin = [{"spacing": 12.0, "chance": 0.2, "distance": 300.0}]
    assert fit_reach(thin)[0] == 300.0 and thin[0]["distance"] == 300.0
    crowded = [dict(spruce)]
    fit_reach(crowded, [{"spacing": 1.0, "chance": 1.0, "distance": 60.0}])
    alone = [dict(spruce)]
    fit_reach(alone)
    assert crowded[0]["distance"] < alone[0]["distance"]


def test_a_dense_biome_imports_with_a_reach_that_fits_and_says_so(project, tmp_path):
    recipe = {"terrain": {"base": 8, "height_scale": 60, "sea_level": 0,
                          "biomes": [{"name": "Forest"}], "placements": []}}
    result = import_biome(project, package(tmp_path / "dense", oak_density=40.0), recipe)
    oak = result.recipe["terrain"]["placements"][0]
    assert oak["spacing"] == pytest.approx(1.581, abs=1e-3) and oak["chance"] == 1.0
    assert oak["distance"] < 150.0  # (it would have been 200 m: eight times its height)
    assert any("is dense" in n and "show to" in n for n in result.warnings)
    # The thin one of the other tests keeps the distances it was given, and has no such note.
    thin = import_biome(project, package(tmp_path / "thin", name="Thin"), recipe)
    assert not any("is dense" in n for n in thin.warnings)
    assert thin.recipe["terrain"]["placements"][0]["distance"] == 200.0
