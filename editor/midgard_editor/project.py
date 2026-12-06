# SPDX-License-Identifier: Apache-2.0
"""A Midgard project: a folder holding {name}.config (JSON) and {name}.db (SQLite), and a folder
for each kind of file the game uses (FOLDERS): objects/ for models (.glb), scripts/ for game
scripts, and audio/, images/ and textures/.

Edits are written straight away, so there is no separate Save step. Every edit goes through
the project's undo stack (see undo.py), and backups protect against mistakes (see backup.py).
"""
import itertools
import json
import logging
import os
import re
import shutil
import sqlite3
from collections.abc import Iterator
from contextlib import contextmanager
from datetime import UTC, datetime
from pathlib import Path
from typing import Any

from PySide6.QtCore import QObject, Signal
from PySide6.QtGui import QUndoStack

from . import contract, meshes
from .objects import ObjectDef
from .scene_model import (
    DEFAULT_SETTINGS,
    MAIN_SCENE,
    WORLD_FOLDER,
    Entity,
    default_entities,
    row_to_entity,
    sky_component,
)
from .version import VERSION

log = logging.getLogger(__name__)

CONFIG_FORMAT = 1
# The project's folders, made when it is created and again whenever it opens (Git doesn't keep
# empty folders, so a fresh clone may lack some).
FOLDERS = ("audio", "designs", "images", "library", "objects", "scripts", "textures")
# Layout 1: models in objects/ (they were in assets/), and scenes grouped in a World folder
# with a Sky entity. Older projects are brought up to date when they open (upgrade_layout).
LAYOUT = 1
WORLD_MODES = {"system_map": "System map", "bounded_surface_map": "Bounded surface map"}
NAME_PATTERN = re.compile(r"^[A-Za-z][A-Za-z0-9_-]{0,63}$")
GAME_TITLE_KEY = "game.title"
GAME_TAGLINE_KEY = "game.tagline"  # one line, e.g. for a store page or the title screen
GAME_DESCRIPTION_KEY = "game.description"  # a few paragraphs about the game
PHYSICS_LAYERS = 16


class ProjectError(Exception):
    """A project can't be created or opened. The message is shown to the user."""


class Project(QObject):
    """An open project. Signals let docks refresh when something changes."""

    config_changed = Signal(str)  # key
    string_changed = Signal(str)  # string key
    entities_changed = Signal(str)  # entity id, or "" when entities were added or removed
    scene_settings_changed = Signal(str)  # scene id
    physics_layers_changed = Signal()
    objects_changed = Signal(str)  # object id, or "" when objects were added or removed
    calendars_changed = Signal(str)  # calendar id, or "" when calendars were added or removed
    environments_changed = Signal(str)  # environment id, or "" when added or removed
    terrain_changed = Signal(str)  # scene id: its terrain stamps (sculpting and painting)
    world_types_changed = Signal(str)  # world type id: its recipe or name
    sound_events_changed = Signal(str)  # sound event id, or "" when added or removed
    weather_changed = Signal(str)  # weather type id, or "" when added or removed
    stats_changed = Signal(str)  # stat id, or "" (the Stats panel saves them all at once)
    input_changed = Signal(str)  # input action id (the Input editor's)
    designs_changed = Signal(str)  # interface design id (ui_designs.py): imported or removed
    screens_changed = Signal(str)  # screen id, or "" (the Menu editor saves them all at once)
    game_settings_changed = Signal()  # the Project Page's splash, crosshair, pointer, menu music
    scenes_changed = Signal(str)  # scene id: added, removed, renamed or made the starting one
    scene_opened = Signal(str)  # scene id: the editor now edits this scene
    files_changed = Signal(list)  # model and image files changed on disk (paths in the project)

    def __init__(self, root: Path, name: str, config: dict[str, Any]):
        super().__init__()
        self.root = root
        self.name = name
        self.config = config
        self.undo_stack = QUndoStack(self)
        # The scene the editor is editing (scenes.py; one at a time): what the scene methods
        # below work on when not given one.
        self.scene = MAIN_SCENE

    # ---- locations ---------------------------------------------------------------------
    @property
    def config_path(self) -> Path:
        return self.root / f"{self.name}.config"

    @property
    def db_path(self) -> Path:
        return self.root / f"{self.name}.db"

    @property
    def textures_dir(self) -> Path:
        """Image files for materials (the Material editor copies chosen files here)."""
        return self.root / "textures"

    @property
    def objects_dir(self) -> Path:
        """Models (.glb) that entities can use as meshes."""
        return self.root / "objects"

    @property
    def designs_dir(self) -> Path:
        """Interface designs from Image Transmorgrifier's Menu Designer (ui_designs.py)."""
        return self.root / "designs"

    @property
    def work_dir(self) -> Path:
        """Editor-only data that is never cooked or committed (backups, caches)."""
        return self.root / ".midgard"

    # ---- create / open -----------------------------------------------------------------
    @classmethod
    def create(cls, parent_dir: Path, name: str, world_mode: str, game_title: str) -> "Project":
        if not NAME_PATTERN.match(name):
            raise ProjectError(
                "Project names start with a letter and use only letters, digits, '-' and '_' "
                "(up to 64 characters).")
        if world_mode not in WORLD_MODES:
            raise ProjectError(f"Unknown world mode: {world_mode}")
        root = Path(parent_dir) / name
        if root.exists() and any(root.iterdir()):
            raise ProjectError(f"{root} already exists and is not empty.")
        root.mkdir(parents=True, exist_ok=True)
        now = datetime.now(UTC).isoformat(timespec="seconds")
        config = {
            "format": CONFIG_FORMAT,
            "name": name,
            "game_version": "0.1.0",
            "world_mode": world_mode,    # fixed for the life of the project
            "max_players": 4,
            "created": now,
            "midgard_version": VERSION,
            "layout": LAYOUT,
        }
        project = cls(root, name, config)
        project._write_config()
        contract.migrate(project.db_path)
        with project.connect() as con:
            con.executemany("INSERT INTO meta (key, value) VALUES (?, ?)",
                            [("project", name), ("created", now)])
            con.execute("INSERT INTO string (key, english, context) VALUES (?, ?, ?)",
                        (GAME_TITLE_KEY, game_title.strip() or name,
                         "The game's title, shown to players"))
        project.ensure_main_scene()
        project.ensure_folders()
        (project.root / ".gitignore").write_text(".midgard/\nbuild/\n", encoding="utf-8")
        return project

    @classmethod
    def open(cls, config_path: Path) -> "Project":
        config_path = Path(config_path)
        try:
            config = json.loads(config_path.read_text(encoding="utf-8"))
        except OSError as e:
            raise ProjectError(f"Can't read {config_path}: {e.strerror}") from e
        except ValueError as e:
            raise ProjectError(f"{config_path.name} is not valid JSON: {e}") from e
        if not isinstance(config, dict) or config.get("format") != CONFIG_FORMAT:
            raise ProjectError(f"{config_path.name} is not a Midgard project (format "
                               f"{config.get('format') if isinstance(config, dict) else '?'}).")
        project = cls(config_path.parent, config_path.stem, config)
        if not project.db_path.is_file():
            raise ProjectError(f"{project.db_path.name} is missing from {project.root}.")
        try:
            contract.migrate(project.db_path)  # upgrades projects made by older editors
        except (ValueError, sqlite3.Error) as e:
            raise ProjectError(str(e)) from e
        project.ensure_main_scene()  # projects made before Phase 2 have no scene yet
        project.upgrade_layout()
        project.ensure_folders()
        return project

    def ensure_folders(self) -> None:
        for folder in FOLDERS:
            (self.root / folder).mkdir(exist_ok=True)

    def upgrade_layout(self) -> None:
        """Brings a project made by an older editor up to LAYOUT (not undoable: it happens
        once, when the project opens)."""
        if self.config.get("layout", 0) >= LAYOUT:
            return
        old = self.root / "assets"
        if old.is_dir():  # models: assets/ -> objects/ (their ids, "asset:<path>", stay)
            self.objects_dir.mkdir(exist_ok=True)
            for item in sorted(old.iterdir()):
                if (self.objects_dir / item.name).exists():
                    log.warning("Not moved, as objects/ has one of that name: %s", item)
                else:
                    shutil.move(str(item), str(self.objects_dir / item.name))
            if not any(old.iterdir()):
                old.rmdir()
        self.group_in_world()
        self.config["layout"] = LAYOUT
        self._write_config()

    # ---- config ------------------------------------------------------------------------
    def _write_config(self) -> None:
        tmp = self.config_path.with_suffix(".config.tmp")
        tmp.write_text(json.dumps(self.config, indent=2) + "\n", encoding="utf-8")
        os.replace(tmp, self.config_path)

    def set_config(self, key: str, value: Any) -> None:
        """Write one config value. Use undo.SetConfigCommand from the UI so it can be undone."""
        self.config[key] = value
        self._write_config()
        self.config_changed.emit(key)

    # ---- database ----------------------------------------------------------------------
    @contextmanager
    def connect(self) -> Iterator[sqlite3.Connection]:
        """A connection that commits on success, rolls back on error, and always closes
        (an open handle would stop Windows from replacing or deleting the file)."""
        con = sqlite3.connect(self.db_path)
        try:
            con.execute("PRAGMA foreign_keys = ON")
            with con:
                yield con
        finally:
            con.close()

    def schema_version(self) -> int:
        with self.connect() as con:
            return contract.schema_version(con)

    def string(self, key: str) -> str | None:
        """The English text for a localisation key."""
        with self.connect() as con:
            row = con.execute("SELECT english FROM string WHERE key = ?", (key,)).fetchone()
        return row[0] if row else None

    def set_string(self, key: str, english: str | None, context: str = "") -> None:
        """Set (or, with None, delete) a localisation string. Undo via undo.SetStringCommand."""
        with self.connect() as con:
            if english is None:
                con.execute("DELETE FROM string WHERE key = ?", (key,))
            else:
                con.execute(
                    "INSERT INTO string (key, english, context) VALUES (?, ?, ?) "
                    "ON CONFLICT(key) DO UPDATE SET english = excluded.english",
                    (key, english, context))
        self.string_changed.emit(key)

    @property
    def game_title(self) -> str:
        return self.string(GAME_TITLE_KEY) or self.name

    @property
    def game_tagline(self) -> str:
        return self.string(GAME_TAGLINE_KEY) or ""

    @property
    def game_description(self) -> str:
        return self.string(GAME_DESCRIPTION_KEY) or ""

    # ---- scenes and entities ---------------------------------------------------------------
    def ensure_main_scene(self) -> None:
        """Create the main scene with its default entities if the project has none."""
        with self.connect() as con:
            if con.execute("SELECT 1 FROM scene WHERE id = ?", (MAIN_SCENE,)).fetchone():
                return
            con.execute("INSERT OR IGNORE INTO string (key, english, context) VALUES (?, ?, ?)",
                        (f"{MAIN_SCENE}.name", "Main", "Scene name"))
            con.execute("INSERT INTO scene (id, name_key, settings) VALUES (?, ?, ?)",
                        (MAIN_SCENE, f"{MAIN_SCENE}.name", json.dumps(DEFAULT_SETTINGS)))
            for e in default_entities():
                con.execute("INSERT INTO entity (id, scene, name, parent, components) "
                            "VALUES (?, ?, ?, ?, ?)",
                            (e.id, MAIN_SCENE, e.name, e.parent, json.dumps(e.components)))

    def open_scene(self, scene: str) -> None:
        """Edit another scene: every panel shows it (they hear entities_changed,
        scene_settings_changed and terrain_changed as for any change, after scene_opened)."""
        with self.connect() as con:
            if not con.execute("SELECT 1 FROM scene WHERE id = ?", (scene,)).fetchone():
                raise ProjectError(f"There is no scene {scene}.")
        self.scene = scene
        self.scene_opened.emit(scene)
        self.entities_changed.emit("")
        self.scene_settings_changed.emit(scene)
        self.terrain_changed.emit(scene)

    def group_in_world(self, scene: str | None = None) -> None:
        """For scenes made before layout 1: a Sky entity with the scene's sky and ambient
        colours, and a World folder holding the entities that were at the top."""
        scene = scene or self.scene
        entities = self.entities(scene)
        ids = (f"e{n:06d}" for n in itertools.count(int(self.next_entity_id()[1:])))
        sky = sky_component(self.scene_settings(scene))
        with self.connect() as con:
            def add(entity_id: str, name: str, parent: str | None, components: dict) -> None:
                con.execute("INSERT INTO entity (id, scene, name, parent, components) "
                            "VALUES (?, ?, ?, ?, ?)",
                            (entity_id, scene, name, parent, json.dumps(components)))

            world = None
            if not any(e.is_folder for e in entities):
                world = next(ids)
                add(world, WORLD_FOLDER, None, {"folder": {}})
                con.execute("UPDATE entity SET parent = ? WHERE scene = ? AND parent IS NULL "
                            "AND id != ?", (world, scene, world))
            if not any("sky" in e.components for e in entities):
                add(next(ids), "Sky", world, {"sky": sky})
        self.entities_changed.emit("")

    def scene_settings(self, scene: str | None = None) -> dict[str, Any]:
        """A scene's settings (sky and ambient colours), with defaults filled in. A Sky entity
        outranks them; they are kept for scenes without one."""
        scene = scene or self.scene
        with self.connect() as con:
            row = con.execute("SELECT settings FROM scene WHERE id = ?", (scene,)).fetchone()
        stored = json.loads(row[0]) if row and row[0] else {}
        return {**DEFAULT_SETTINGS, **stored}

    def set_scene_settings(self, settings: dict[str, Any], scene: str | None = None) -> None:
        """Replace a scene's settings. Use undo.SetSceneSettingsCommand from the UI."""
        scene = scene or self.scene
        with self.connect() as con:
            con.execute("UPDATE scene SET settings = ? WHERE id = ?", (json.dumps(settings), scene))
        self.scene_settings_changed.emit(scene)

    # ---- physics layers (migration 5) --------------------------------------------------
    def physics_layers(self) -> list[str]:
        """The 16 collision layers' names ("" for a layer not in use)."""
        names = [""] * PHYSICS_LAYERS
        with self.connect() as con:
            for layer, name in con.execute("SELECT id, name FROM physics_layer"):
                names[layer] = name
        return names

    def physics_ignored(self) -> set[tuple[int, int]]:
        """Pairs of layers (a <= b) that pass through each other."""
        with self.connect() as con:
            return {(a, b) for a, b in con.execute("SELECT a, b FROM physics_ignore")}

    def set_physics_layers(self, names: list[str], ignored: set[tuple[int, int]]) -> None:
        """Replace the layers and the pairs that don't collide. Layer 0 always exists. Use
        undo.SetPhysicsLayersCommand from the UI."""
        names = [n.strip() for n in names] + [""] * (PHYSICS_LAYERS - len(names))
        names[0] = names[0] or "default"
        used = {i for i, n in enumerate(names) if n}
        if len({names[i] for i in used}) != len(used):
            raise ValueError("Each physics layer needs its own name")
        with self.connect() as con:
            con.execute("DELETE FROM physics_ignore")
            con.execute("DELETE FROM physics_layer")
            con.executemany("INSERT INTO physics_layer (id, name) VALUES (?, ?)",
                            [(i, names[i]) for i in sorted(used)])
            con.executemany("INSERT INTO physics_ignore (a, b) VALUES (?, ?)",
                            sorted((min(a, b), max(a, b)) for a, b in ignored
                                   if a in used and b in used))
        self.physics_layers_changed.emit()

    def mesh_assets(self) -> dict[str, str]:
        """Meshes an entity can use: id -> label. The editor's primitives, the world's surface,
        the .glb files in the project's objects/ folder, then the Asset Library's models."""
        found = dict(meshes.PRIMITIVES)
        found["builtin:surface"] = "World surface"  # made by the engine from the world shape
        objects = self.objects_dir
        if objects.is_dir():
            for file in sorted(objects.rglob("*.glb")):
                relative = file.relative_to(objects).as_posix()
                found[f"asset:{relative}"] = relative
        from . import asset_library  # the Asset Library's models (used where they are)
        found |= {asset_id: f"Library: {label}"
                  for asset_id, label in asset_library.models(self).items()}
        return found

    def character_assets(self) -> dict[str, str]:
        """Models a character can use (milestone 5.13): the Asset Library's models, and the
        .glb and .gltf files in the project's objects/ folder, id -> label (the cook packs a
        .gltf into a .glb)."""
        from . import asset_library
        found = {asset_id: f"Library: {label}"
                 for asset_id, label in asset_library.models(self).items()}
        objects = self.objects_dir
        if objects.is_dir():
            for file in sorted([*objects.rglob("*.glb"), *objects.rglob("*.gltf")]):
                relative = file.relative_to(objects).as_posix()
                found[f"asset:{relative}"] = relative
        return found

    def entities(self, scene: str | None = None) -> list[Entity]:
        scene = scene or self.scene
        with self.connect() as con:
            rows = con.execute("SELECT id, name, parent, components FROM entity "
                               "WHERE scene = ? ORDER BY id", (scene,)).fetchall()
        return [row_to_entity(r) for r in rows]

    def all_entities(self) -> list[Entity]:
        """Every scene's entities (what the cook gathers meshes, textures and objects for)."""
        with self.connect() as con:
            rows = con.execute("SELECT id, name, parent, components FROM entity "
                               "ORDER BY scene, id").fetchall()
        return [row_to_entity(r) for r in rows]

    def entity_scene(self, entity_id: str) -> str | None:
        """The scene an entity is in."""
        with self.connect() as con:
            row = con.execute("SELECT scene FROM entity WHERE id = ?", (entity_id,)).fetchone()
        return row[0] if row else None

    def entity(self, entity_id: str) -> Entity | None:
        with self.connect() as con:
            row = con.execute("SELECT id, name, parent, components FROM entity WHERE id = ?",
                              (entity_id,)).fetchone()
        return row_to_entity(row) if row else None

    def next_entity_id(self) -> str:
        """Ids sort in creation order ("first camera" means the oldest one)."""
        with self.connect() as con:
            ids = [r[0] for r in con.execute("SELECT id FROM entity")]
        numbers = [int(i[1:]) for i in ids if i[:1] == "e" and i[1:].isdigit()]
        return f"e{max(numbers, default=0) + 1:06d}"

    def put_entity(self, entity: Entity, scene: str | None = None) -> None:
        """Insert or replace an entity (a new one goes in `scene`, the open one if none is
        given; one already in a scene stays there). Use the commands in undo.py from the UI."""
        scene = scene or self.scene
        with self.connect() as con:
            con.execute("INSERT INTO entity (id, scene, name, parent, components) "
                        "VALUES (?, ?, ?, ?, ?) ON CONFLICT(id) DO UPDATE SET "
                        "name = excluded.name, parent = excluded.parent, "
                        "components = excluded.components",
                        (entity.id, scene, entity.name, entity.parent,
                         json.dumps(entity.components)))
        self.entities_changed.emit(entity.id)

    def delete_entity(self, entity_id: str) -> None:
        with self.connect() as con:
            con.execute("DELETE FROM entity WHERE id = ?", (entity_id,))
        self.entities_changed.emit("")

    # ---- objects (templates placed by instances; see objects.py) ----

    def objects(self) -> list[ObjectDef]:
        with self.connect() as con:
            rows = con.execute("SELECT id, name, source, settings, parts FROM object "
                               "ORDER BY id").fetchall()
        return [ObjectDef(r[0], r[1], r[2], json.loads(r[3]), json.loads(r[4])) for r in rows]

    def object(self, object_id: str) -> ObjectDef | None:
        return next((o for o in self.objects() if o.id == object_id), None)

    def put_object(self, obj: ObjectDef) -> None:
        with self.connect() as con:
            con.execute("INSERT INTO object (id, name, source, settings, parts) "
                        "VALUES (?, ?, ?, ?, ?) ON CONFLICT(id) DO UPDATE SET "
                        "name = excluded.name, source = excluded.source, "
                        "settings = excluded.settings, parts = excluded.parts",
                        (obj.id, obj.name, obj.source, json.dumps(obj.settings),
                         json.dumps(obj.parts)))
        self.objects_changed.emit(obj.id)

    def delete_object(self, object_id: str) -> None:
        with self.connect() as con:
            con.execute("DELETE FROM object WHERE id = ?", (object_id,))
        self.objects_changed.emit("")
