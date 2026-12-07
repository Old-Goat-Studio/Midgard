# SPDX-License-Identifier: Apache-2.0
"""Play-in-editor (roadmap §2, channel 2): the editor runs the game as a separate process and
talks to it over a TCP live link, so an engine crash never takes the editor down.

    editor                                   midgard_runtime --editor-link 127.0.0.1:<port>
      listens on 127.0.0.1:<port>   <-----   connects, says hello
      entity.put / entity.delete    ----->   applies the edit to the running scene
      row.changed / asset.changed   ----->   re-reads that row / mesh from the package on disk
      script.changed                ----->   re-imports that script module
      pause / resume / stop         ----->
                                    <-----   log lines, stats (about once a second),
                                             script.error (file and line)

Hot reload: entity edits (the sky's too) travel in the message itself. Meshes are rewritten
in the cooked package first (cook.recook), then named in row.changed / asset.changed. Mesh files
in the project's objects/ folder, scripts in its scripts/ folder and surface shaders in its
shaders/ folder are watched, so saving one (from a modelling tool, a text editor or the Shader
editor) shows in the game. A shader that doesn't compile isn't sent: the game keeps drawing the
last version that worked (milestone 5.17).

Each message is a 4-byte big-endian length followed by UTF-8 JSON
(schema/live_link.schema.json).
"""
import json
import logging
import sqlite3
import struct
from collections.abc import Callable
from enum import Enum
from pathlib import Path

from PySide6.QtCore import QFileSystemWatcher, QObject, QProcess, QTimer, Signal
from PySide6.QtNetwork import QHostAddress, QTcpServer, QTcpSocket

from . import environments, menus, sound_events, stats, surface_shaders, terrain_stamps, weather
from .cook import SCRIPT_PREFIX, CookError, recook, used_mesh_assets
from .objects import ObjectError, object_content
from .project import Project
from .scene_model import parents_first
from .version import VERSION

log = logging.getLogger("midgard")
PROTOCOL = 0
MAX_MESSAGE = 16 * 1024 * 1024
LOG_LEVELS = {"debug": logging.DEBUG, "info": logging.INFO, "warn": logging.WARNING,
              "error": logging.ERROR}


class LinkError(Exception):
    pass


def encode(message: dict) -> bytes:
    body = json.dumps(message, separators=(",", ":")).encode("utf-8")
    return struct.pack(">I", len(body)) + body


class FrameReader:
    """Splits a byte stream into messages."""

    def __init__(self):
        self.buffer = bytearray()

    def feed(self, data: bytes) -> list[dict]:
        self.buffer += data
        messages = []
        while len(self.buffer) >= 4:
            size = struct.unpack_from(">I", self.buffer)[0]
            if size > MAX_MESSAGE:
                raise LinkError("live-link message too large")
            if len(self.buffer) < 4 + size:
                break
            body = bytes(self.buffer[4:4 + size])
            del self.buffer[:4 + size]
            try:
                message = json.loads(body)
            except ValueError as e:
                raise LinkError(f"malformed live-link message: {e}") from e
            if not isinstance(message, dict) or "type" not in message:
                raise LinkError("malformed live-link message")
            messages.append(message)
        return messages


def entity_message(project: Project, entity_id: str) -> dict:
    """entity.put for an entity of the project, or entity.delete if it has gone."""
    entity = project.entity(entity_id)
    if entity is None:
        return {"type": "entity.delete", "entity": entity_id, "scene": project.scene}
    from . import model_materials  # (a model used as a mesh brings its own material)
    return {"type": "entity.put", "scene": project.scene,
            "entity": {"id": entity.id, "name": entity.name, "parent": entity.parent,
                       "components": model_materials.effective(project, entity.components)}}


class State(Enum):
    STOPPED = "stopped"
    STARTING = "starting"
    PLAYING = "playing"
    PAUSED = "paused"


class PlaySession(QObject):
    """One run of the game under the editor: the runtime process and its live link."""

    state_changed = Signal(object)    # State
    stats_received = Signal(dict)     # {"fps": …, "draw_calls": …, "paused": …}
    script_error = Signal(dict)       # {"module", "file", "line", "message"} from the game
    message_received = Signal(dict)   # every message from the game (tests and tools)

    def __init__(self, project: Project, parent: QObject | None = None):
        super().__init__(parent)
        self.project = project
        self.state = State.STOPPED
        self.server = QTcpServer(self)
        self.server.newConnection.connect(self._accept)
        self.socket: QTcpSocket | None = None
        self.reader = FrameReader()
        self.process: QProcess | None = None
        self.package: Path | None = None
        # The interface design the Menu editor has baked: () -> (bake.json, {content id: file}).
        # Set by the window; without it the game keeps the design it was cooked with.
        self.design_source: Callable[[], tuple[str, dict[str, str]]] | None = None
        self._known: set[str] = set()   # entity ids the running game has
        self._cooked_assets: set[str] = set()  # content ids in the package's game.pak
        self._game_objects: dict[str, str] = {}  # object id -> the parts JSON the game has
        self.watcher = QFileSystemWatcher(self)
        self.watcher.directoryChanged.connect(self._assets_touched)
        self.watcher.fileChanged.connect(self._assets_touched)
        self._asset_timer = QTimer(self, singleShot=True, interval=300)  # saves come in bursts
        self._asset_timer.timeout.connect(self._reload_assets)
        project.entities_changed.connect(self._entities_changed)
        project.objects_changed.connect(self._objects_changed)
        project.environments_changed.connect(self._environments_changed)
        project.sound_events_changed.connect(self._audio_changed)
        project.weather_changed.connect(self._weather_changed)
        project.stats_changed.connect(self._stats_changed)
        project.screens_changed.connect(self._screens_changed)
        project.game_settings_changed.connect(self._game_settings_changed)
        project.terrain_changed.connect(self._terrain_changed)
        project.files_changed.connect(self._files_changed)

    # ---- control ------------------------------------------------------------------------
    def start(self, runtime: Path | list[str], package: Path,
              extra: list[str] | None = None) -> None:
        """Starts the game on a cooked package and waits for it to connect. `runtime` is the
        executable, or a command line to put before the runtime's arguments; `extra` are more
        runtime arguments (the world and profile Play keeps, for Continue)."""
        self.stop()
        if not self.server.listen(QHostAddress.SpecialAddress.LocalHost, 0):
            raise LinkError(f"cannot open the live link: {self.server.errorString()}")
        self._known = {e.id for e in self.project.entities()}
        self.package = package
        self._cooked_assets = self._package_assets()
        self._game_objects = self._package_objects()
        self._watch_assets()
        process = QProcess(self)
        process.setProcessChannelMode(QProcess.ProcessChannelMode.MergedChannels)
        process.readyReadStandardOutput.connect(self._process_output)
        process.finished.connect(self._process_finished)
        process.errorOccurred.connect(self._process_error)
        self.process = process
        self._set_state(State.STARTING)
        command = [str(runtime)] if isinstance(runtime, Path) else list(runtime)
        process.start(command[0], [*command[1:], "--package", str(package), "--editor-link",
                                   f"127.0.0.1:{self.server.serverPort()}", *(extra or [])])

    def stop(self) -> None:
        """Asks the game to quit, and makes sure it does."""
        if self.process is not None:
            process, self.process = self.process, None
            self.send({"type": "stop"})
            # Waiting below blocks the event loop, which would keep "stop" from going out: the
            # game would only end by being killed, without saving its world and profile.
            if self.socket is not None:
                self.socket.waitForBytesWritten(1000)
            if not process.waitForFinished(3000):
                process.kill()
                process.waitForFinished(1000)
            process.deleteLater()
        self._drop_socket()
        self.server.close()
        self._unwatch_assets()
        self._set_state(State.STOPPED)

    def pause(self) -> None:
        if self.state == State.PLAYING:
            self.send({"type": "pause"})
            self._set_state(State.PAUSED)

    def resume(self) -> None:
        if self.state == State.PAUSED:
            self.send({"type": "resume"})
            self._set_state(State.PLAYING)

    def set_time(self, time: int) -> bool:
        """Puts the running game's clock at a moment (the Calendar dock's scrubber)."""
        return self.send({"type": "time.set", "time": int(time)})

    def send(self, message: dict) -> bool:
        if self.socket is None or self.socket.state() != QTcpSocket.SocketState.ConnectedState:
            return False
        self.socket.write(encode(message))
        self.socket.flush()
        return True

    @property
    def running(self) -> bool:
        return self.state != State.STOPPED

    # ---- the link -----------------------------------------------------------------------
    def _accept(self) -> None:
        socket = self.server.nextPendingConnection()
        if socket is None:
            return
        if self.socket is not None:  # one game per session
            socket.abort()
            return
        self.socket = socket
        self.reader = FrameReader()
        socket.readyRead.connect(self._read)
        socket.disconnected.connect(self._socket_closed)
        self.send({"type": "hello", "role": "editor", "version": VERSION, "protocol": PROTOCOL})

    def _read(self) -> None:
        if self.socket is None:
            return
        try:
            messages = self.reader.feed(bytes(self.socket.readAll()))
        except LinkError as e:
            log.error("Live link: %s", e)
            self._drop_socket()
            return
        for message in messages:
            self._handle(message)

    def _handle(self, message: dict) -> None:
        kind = message.get("type")
        if kind == "hello":
            if message.get("protocol") != PROTOCOL:
                log.warning("The game speaks live-link protocol %s; this editor speaks %s.",
                            message.get("protocol"), PROTOCOL)
            log.info("Game connected (engine %s).", message.get("version", "?"))
            self._set_state(State.PLAYING)
        elif kind == "log":
            log.log(LOG_LEVELS.get(message.get("level"), logging.INFO), "game: %s",
                    message.get("text", ""))
        elif kind == "state":  # paused or resumed from the game window (F6)
            if self.state in (State.PLAYING, State.PAUSED):
                self._set_state(State.PAUSED if message.get("state") == "paused"
                                else State.PLAYING)
        elif kind == "stats":
            self.stats_received.emit(message)
        elif kind == "script.error":
            self.script_error.emit(message)
        self.message_received.emit(message)

    def _drop_socket(self) -> None:
        if self.socket is not None:
            socket, self.socket = self.socket, None
            socket.readyRead.disconnect(self._read)
            socket.disconnected.disconnect(self._socket_closed)
            socket.abort()
            socket.deleteLater()

    def _socket_closed(self) -> None:
        self._drop_socket()
        # The game quits when its link closes; the process watcher finishes the session.
        QTimer.singleShot(3000, self._kill_if_still_running)

    def _kill_if_still_running(self) -> None:
        if self.process is not None and self.socket is None:
            self.stop()

    # ---- the process --------------------------------------------------------------------
    def _process_output(self) -> None:
        if self.process is None:
            return
        text = bytes(self.process.readAllStandardOutput()).decode("utf-8", errors="replace")
        for line in text.splitlines():
            if line.strip():
                log.info("game: %s", line)

    def _process_finished(self, code: int, _status) -> None:
        if self.process is None:
            return  # stopped from the editor
        self._process_output()
        log.info("The game exited (%d).", code)
        self.process.deleteLater()
        self.process = None
        self._drop_socket()
        self.server.close()
        self._unwatch_assets()
        self._set_state(State.STOPPED)

    def _process_error(self, error) -> None:
        if error == QProcess.ProcessError.FailedToStart and self.process is not None:
            log.error("The game could not start: %s", self.process.errorString())
            self.process.deleteLater()
            self.process = None
            self.server.close()
            self._set_state(State.STOPPED)

    # ---- live editing -------------------------------------------------------------------
    def _entities_changed(self, entity_id: str) -> None:
        if self.socket is None:
            return
        if entity_id and self.project.entity_scene(entity_id) not in (None, self.project.scene):
            return  # (an undo in another scene: not the one being played)
        # A mesh the game's package doesn't have yet (a new shape, a file from objects/) is
        # cooked into game.pak before the entity that uses it is sent.
        if used_mesh_assets(self.project) - self._cooked_assets:
            self._reload_assets()
        else:
            self._sync_objects()  # an object newly placed: the game gets it first
        if entity_id:
            self.send(entity_message(self.project, entity_id))
            self._known.add(entity_id)
            return
        # Entities were added or removed: bring the game's set of entities up to date.
        entities = self.project.entities()
        current = {e.id for e in entities}
        for gone in sorted(self._known - current):
            self.send({"type": "entity.delete", "entity": gone, "scene": self.project.scene})
        for added in parents_first([e for e in entities if e.id not in self._known]):
            self.send(entity_message(self.project, added.id))
        self._known = current

    def _reload_assets(self) -> None:
        """Re-cooks game.pak and the scripts, and tells the game what changed."""
        if self.socket is None or self.package is None:
            return
        try:
            result, changed = recook(self.project, self.package, assets=True, scripts=True)
        except (CookError, OSError) as e:
            log.error("Hot reload of the assets failed: %s", e)
            return
        for warning in result.warnings:
            if "surface shader" in warning and "drawn magenta" in warning:
                warning += " The running game keeps the last version that worked."
            log.warning(warning)
        self._cooked_assets = {c["id"] for c in result.manifest["content"]}
        for asset in sorted(changed & self._cooked_assets):
            log.info("Reloading %s", asset)
            self.send({"type": "asset.changed", "id": asset})
        # A surface shader changed: the materials using it go again, as their settings may now
        # sit in other slots (surface_shaders.drawn).
        shaders = {a for a in changed & self._cooked_assets
                   if a.startswith(surface_shaders.PREFIX)}
        for entity in self.project.entities() if shaders else []:
            if surface_shaders.components_shader(entity.components) in shaders:
                self.send(entity_message(self.project, entity.id))
        for item in sorted(c for c in changed if c.startswith(SCRIPT_PREFIX)):
            self.send({"type": "script.changed", "module": item[len(SCRIPT_PREFIX):]})
        self._watch_assets()
        self._sync_objects(reload=False)

    def _package_objects(self) -> dict[str, str]:
        """The objects in the package's database (the game starts with them)."""
        try:
            con = sqlite3.connect(f"file:{self.package / f'{self.project.name}.db'}?mode=ro",
                                  uri=True)
            try:
                rows = con.execute("SELECT id, parts FROM object").fetchall()
            finally:
                con.close()
        except sqlite3.Error:
            return {}
        return {object_id: json.dumps(json.loads(parts)) for object_id, parts in rows}

    def _wanted_objects(self) -> tuple[dict[str, str], set[str]]:
        """The parts the game should have for the objects the scene places (and those it
        has: "[]" once gone), and the content they use."""
        used = {e.components["object"].get("id", "") for e in self.project.entities()
                if "object" in e.components}
        wanted, content = {}, set()
        for object_id in sorted((used | self._game_objects.keys()) - {""}):
            obj = self.project.object(object_id)
            parts: list = []
            if obj is not None:
                try:
                    shown = object_content(self.project, obj)
                    parts = shown.parts
                    content |= set(shown.files)
                except ObjectError as e:
                    log.warning("Object %s: %s", obj.name, e)
            wanted[object_id] = json.dumps(parts)
        return wanted, content

    def _sync_objects(self, reload: bool = True) -> None:
        """Sends the game objects whose templates changed (object.put), once their meshes and
        textures are in its game.pak."""
        if self.socket is None:
            return
        wanted, _content = self._wanted_objects()
        changed = {i: p for i, p in wanted.items() if self._game_objects.get(i) != p}
        if not changed:
            return
        if reload:  # a re-imported model keeps its content ids but not its data: cook first
            self._reload_assets()  # (then comes back here to send them)
            return
        for object_id, parts in changed.items():
            self.send({"type": "object.put", "object": object_id, "parts": json.loads(parts)})
            self._game_objects[object_id] = parts

    def _terrain_changed(self, scene: str) -> None:
        """Sculpting and painting: the running game's ground follows at once."""
        if self.socket is None or scene != self.project.scene:
            return
        self.send({"type": "terrain.stamps", "stamps": terrain_stamps.stamps(self.project, scene)})

    def _environments_changed(self, environment_id: str) -> None:
        """An environment edited in the Environment editor: the running game follows at once.
        (One removed stays in the game until the next Play; a Sky linking to it is edited too.)"""
        if self.socket is None:
            return
        for env in environments.load_all(self.project):
            if not environment_id or env["id"] == environment_id:
                self.send({"type": "environment.put", "environment": env})

    def _audio_changed(self, _event_id: str) -> None:
        """The Audio panel's edits (sound events, playlists, ambience, buses): the running game
        follows at once, any new sound files packed in first."""
        if self.socket is None:
            return
        if used_mesh_assets(self.project) - self._cooked_assets:
            self._reload_assets()
        self.send({"type": "audio.put", "audio": sound_events.audio_message(self.project)})

    def _weather_changed(self, _type_id: str) -> None:
        """The Weather tab's edits (weather types, the scene's weather settings): the running
        game's weather follows at once."""
        if self.socket is None:
            return
        self.send({"type": "weather.put", "weather": weather.live_message(self.project)})

    def _stats_changed(self, _stat_id: str) -> None:
        """The Stats panel's edits: the running game's stats follow at once, keeping their
        values (fitted to the new ranges)."""
        if self.socket is None:
            return
        self.send({"type": "stats.put", "stats": stats.live_message(self.project),
                   "fonts": stats.font_folders(self.project)})

    def _screens_changed(self, _screen_id: str) -> None:
        """The Menu editor's edits: the running game's screens follow at once (a shown one is
        drawn again as it now is)."""
        if self.socket is None:
            return
        screens = menus.live_message(self.project)
        message = {"type": "screens.put", "screens": screens,
                   "images": menus.image_files(self.project, screens),
                   "fonts": menus.font_folders(self.project, screens)}
        if self.design_source is not None:  # (the design, with its pictures as files)
            design, pictures = self.design_source()
            message["design"] = design
            message["images"].update(pictures)
        self.send(message)

    def design_changed(self) -> None:
        """The interface design was baked again (or the project chose another): the running game's
        screens are drawn from it at once."""
        self._screens_changed("")

    def _game_settings_changed(self) -> None:
        """The Project Page's crosshair, pointer and menu music: the running game follows."""
        if self.socket is None:
            return
        settings = menus.game_settings(self.project)
        files = {i: str(f) for i in menus.settings_images(settings)
                 if (f := menus.image_file(self.project, i)) is not None}
        self.send({"type": "settings.put", "settings": settings, "images": files,
                   "fonts": menus.font_folders(self.project, [])})

    def show_screen(self, screen_id: str, shown: bool = True) -> None:
        """The Menu editor's Show in Game: the running game shows the screen (or hides it)."""
        if self.socket is None:
            return
        self.send({"type": "screen.show" if shown else "screen.hide", "screen": screen_id})

    def _objects_changed(self, _object_id: str) -> None:
        """An object edited, re-imported, added or removed: the running game follows."""
        self._sync_objects()

    def files_saved(self) -> None:
        """Something the game uses was saved by the editor itself (a surface shader): cooked
        again for the running game (as a watched file would be)."""
        if self.socket is not None:
            self._asset_timer.start()

    def _files_changed(self, _paths: list) -> None:
        """Model or image files saved on disk: cooked again for the running game."""
        if self.socket is not None:
            self._asset_timer.start()

    def _package_assets(self) -> set[str]:
        try:
            manifest = json.loads((self.package / "manifest.json").read_text("utf-8"))
        except (OSError, ValueError, TypeError):
            return set()
        return {c["id"] for c in manifest.get("content", [])}

    def _watch_assets(self) -> None:
        """Watches the project's objects/ and scripts/ folders, their subfolders and their .glb
        and .py files. Editors often replace a file when saving it, which drops it from the
        watch list, so the list is rebuilt after every reload."""
        wanted = set()
        for folder, suffix in ((self.project.objects_dir, ".glb"),
                               (self.project.root / "scripts", ".py"),
                               (self.project.root / surface_shaders.FOLDER,
                                surface_shaders.SUFFIX)):
            if folder.is_dir():
                wanted.add(str(folder))
                wanted |= {str(p) for p in folder.rglob("*")
                           if (p.is_dir() and p.name != "__pycache__") or
                           p.suffix.lower() == suffix}
        current = set(self.watcher.files()) | set(self.watcher.directories())
        if current - wanted:
            self.watcher.removePaths(sorted(current - wanted))
        if wanted - current:
            self.watcher.addPaths(sorted(wanted - current))

    def _unwatch_assets(self) -> None:
        paths = self.watcher.files() + self.watcher.directories()
        if paths:
            self.watcher.removePaths(paths)
        self._asset_timer.stop()

    def _assets_touched(self, _path: str) -> None:
        if self.socket is not None:
            self._asset_timer.start()

    def _set_state(self, state: State) -> None:
        if state != self.state:
            self.state = state
            self.state_changed.emit(state)
