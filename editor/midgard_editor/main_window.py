# SPDX-License-Identifier: Apache-2.0
"""The Midgard main window: "Midgard - {project}", dockable panels across monitors, menus."""
import json
import logging
import shutil
from pathlib import Path

import PySide6QtAds as QtAds
from PySide6.QtCore import QRect, QSize, Qt, QTimer
from PySide6.QtGui import (
    QAction,
    QActionGroup,
    QCloseEvent,
    QGuiApplication,
    QIcon,
    QKeySequence,
    QUndoGroup,
)
from PySide6.QtWidgets import (
    QFileDialog,
    QInputDialog,
    QLabel,
    QListWidget,
    QListWidgetItem,
    QMainWindow,
    QMenu,
    QMessageBox,
    QPushButton,
    QStackedWidget,
    QUndoView,
    QVBoxLayout,
    QWidget,
)

from . import APP_NAME, DESCRIPTION, ICON_PATH, ICONS_DIR, scenes, vcs
from . import layouts as layout_store
from .about import AboutDialog, engine_info, runtime_candidates
from .backup import BackupScheduler
from .cook import CookError, cook
from .dialogs import CommitDialog, NewProjectDialog, PreferencesDialog, put_project_under_git
from .docks.animation_editor import AnimationPanel
from .docks.asset_window import AssetWindow
from .docks.assistant import AssistantPanel
from .docks.audio_panel import AudioPanel
from .docks.calendar_panel import CalendarPanel
from .docks.camera_editor import CameraDialog
from .docks.environment_panel import EnvironmentPanel
from .docks.input_editor import InputPanel
from .docks.inspector import Inspector
from .docks.localisation_panel import LocalisationPanel
from .docks.log import LOGGER_NAME, LogPanel
from .docks.material_editor import MaterialDialog
from .docks.menu_editor import MenuEditor
from .docks.objects_panel import ObjectsPanel
from .docks.project_browser import ProjectBrowser
from .docks.project_page import ProjectPage
from .docks.scene_panel import ScenePanel
from .docks.scenes_panel import ScenesPanel
from .docks.script_editor import ScriptEditorPanel
from .docks.shader_editor import ShaderEditorPanel
from .docks.shader_editor import requests as shader_requests
from .docks.stats_panel import StatsPanel
from .docks.terrain_panel import TerrainPanel
from .docks.viewport import ViewportPanel
from .docks.world_type_editor import WorldTypePanel
from .error_log import ErrorLog
from .export_dialog import ExportDialog
from .live_link import LinkError, PlaySession, State
from .physics_dialogs import PhysicsLayersDialog, WorldShapeDialog
from .project import Project, ProjectError
from .settings import Settings, projects_dir
from .themes import QSS_PREFIX, THEMES, ThemeApplier, qss_themes, theme_title
from .watch import ContentWatcher

log = logging.getLogger(LOGGER_NAME)

# objectName -> title. Object names are the keys in saved layouts, so never rename them.
PLAY_ICON_SIZE = 32  # the Play, Pause and Stop buttons
PANELS = {"project": "Project", "scene": "Scene", "inspector": "Inspector", "log": "Log",
          "history": "History", "viewport": "Viewport", "scripts": "Script Editor",
          "assistant": "Assistant", "project_page": "Project Page", "objects": "Objects",
          "calendar": "Calendar", "environment": "Environment", "terrain": "Terrain",
          "world_types": "World Types", "scenes": "Scenes", "animation": "Animation",
          "audio": "Audio", "shaders": "Shader Editor", "stats": "Stats",
          "menus": "Menu Editor", "input": "Input", "localisation": "Localisation"}
BUILT_IN_LAYOUTS = ("Default", "Two Monitors")


def add_action(menu: QMenu, text: str, slot, shortcut=None) -> QAction:
    action = menu.addAction(text)
    action.triggered.connect(lambda _=False: slot())
    if shortcut is not None:
        action.setShortcut(QKeySequence(shortcut))
    return action


class StartPage(QWidget):
    """The central area: a start page with no project open, a short summary with one open (the
    Project Page panel has the details)."""

    def __init__(self, window: "MainWindow"):
        super().__init__()
        self.stack = QStackedWidget()
        layout = QVBoxLayout(self)
        layout.addWidget(self.stack)

        welcome = QWidget()
        w = QVBoxLayout(welcome)
        heading = QLabel(f"<h1>{APP_NAME}</h1><p>{DESCRIPTION}</p>")
        new = QPushButton("New Project…")
        new.clicked.connect(window.new_project)
        open_ = QPushButton("Open Project…")
        open_.clicked.connect(window.open_project_dialog)
        self.recent = QListWidget()
        self.recent.itemActivated.connect(
            lambda item: window.open_project(Path(item.data(Qt.ItemDataRole.UserRole))))
        w.addWidget(heading)
        w.addWidget(new)
        w.addWidget(open_)
        w.addWidget(QLabel("Recent projects"))
        w.addWidget(self.recent)
        self.stack.addWidget(welcome)

        self.summary = QLabel()
        self.summary.setWordWrap(True)
        self.stack.addWidget(self.summary)

    def show_welcome(self, recent: list[Path]) -> None:
        self.recent.clear()
        for path in recent:
            item = QListWidgetItem(f"{path.stem}    {path.parent}")
            item.setData(Qt.ItemDataRole.UserRole, str(path))
            self.recent.addItem(item)
        self.stack.setCurrentIndex(0)

    def show_project(self, project: Project) -> None:
        tagline = f"<p><i>{project.game_tagline}</i></p>" if project.game_tagline else ""
        self.summary.setText(f"<h2>{project.game_title}</h2>{tagline}<p>Version "
                             f"{project.config.get('game_version')} · {project.root}</p>")
        self.stack.setCurrentIndex(1)


def _kept_window(profile: Path) -> str:
    """How a play's player left the window ("fullscreen", "windowed"; "" not known)."""
    try:
        found = json.loads(profile.read_text(encoding="utf-8")).get("window", "")
    except (OSError, ValueError, AttributeError):
        return ""
    return found if found in ("fullscreen", "windowed") else ""


def _read_text(path: Path) -> str:
    try:
        return path.read_text(encoding="utf-8").strip()
    except OSError:
        return ""


def _forget_window(profile: Path) -> None:
    """A play's profile without the player's window (the game's Starts decides again)."""
    try:
        kept = json.loads(profile.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return
    if isinstance(kept, dict) and kept.pop("window", None) is not None:
        profile.write_text(json.dumps(kept), encoding="utf-8")


class MainWindow(QMainWindow):
    def __init__(self, settings: Settings):
        super().__init__()
        self.settings = settings
        self.project: Project | None = None
        self.backups: BackupScheduler | None = None
        self.setWindowIcon(QIcon(str(ICON_PATH)))
        self.resize(1400, 900)

        QtAds.CDockManager.setConfigFlag(QtAds.CDockManager.eConfigFlag.OpaqueSplitterResize, True)
        QtAds.CDockManager.setConfigFlag(QtAds.CDockManager.eConfigFlag.FocusHighlighting, True)
        QtAds.CDockManager.setConfigFlag(
            QtAds.CDockManager.eConfigFlag.FloatingContainerHasWidgetTitle, True)
        self.dock_manager = QtAds.CDockManager(self)
        self.dock_manager.setFloatingContainersTitle(APP_NAME)
        self.themes = ThemeApplier(settings.dir, self.dock_manager)

        self.start = StartPage(self)
        central = QtAds.CDockWidget(self.dock_manager, "Start")
        central.setObjectName("central")
        central.setWidget(self.start)
        central.setFeature(QtAds.CDockWidget.DockWidgetFeature.NoTab, True)
        self.dock_manager.setCentralWidget(central)

        self.undo_group = QUndoGroup(self)
        self.browser = ProjectBrowser()
        self.scene_panel = ScenePanel()
        self.session: PlaySession | None = None
        self.content_watcher: ContentWatcher | None = None
        self.inspector = Inspector()
        self.log_panel = LogPanel()
        self.viewport = ViewportPanel()
        self.script_editor = ScriptEditorPanel(settings)
        self.shader_editor = ShaderEditorPanel()  # surface shaders (5.17)
        self.shader_editor.shader_saved.connect(self._shader_saved)
        shader_requests().open.connect(self.edit_shader)
        self.project_page = ProjectPage()
        self.objects_panel = ObjectsPanel()
        self.calendar_panel = CalendarPanel()
        self.environment_panel = EnvironmentPanel()
        self.environment_panel.phase_previewed.connect(self.viewport.set_solar_phase)
        self.environment_panel.season_previewed.connect(self.viewport.set_season)
        self.terrain_panel = TerrainPanel()
        self.world_type_panel = WorldTypePanel()
        self.animation_panel = AnimationPanel()
        self.audio_panel = AudioPanel()  # sounds, music, ambience, the mixer (5.14)
        self.stats_panel = StatsPanel()  # the player's stats, scores and counters (6.0)
        self.input_panel = InputPanel()  # the game's actions and their controls (6.1)
        self.localisation_panel = LocalisationPanel(settings=settings)  # languages (6.4)
        self.menu_editor = MenuEditor()  # the game's screens: menus, title, pause (6.0)
        self.menu_editor.show_in_game = self._show_screen_in_game
        self.asset_window: AssetWindow | None = None  # (Assets ▸ Asset Library, when opened)
        self.error_log = ErrorLog(settings.dir, self)  # error.log (on unless turned off)
        self.scenes_panel = ScenesPanel()
        self.scenes_panel.set_can_open(True)
        self.scenes_panel.open_requested.connect(self.open_scene)
        self.viewport.brush = self.terrain_panel.brush  # Sculpt on: the viewport's left button
        self.terrain_panel.open_ground_textures.connect(self.edit_ground_textures)
        self.calendar_panel.season_scrubbed.connect(self.viewport.set_season)
        self.calendar_panel.time_scrubbed.connect(self._time_scrubbed)
        self.objects_panel.place_requested.connect(self.place_object)
        self.scene_panel.show_objects.connect(lambda: self.edit_object(""))
        self.assistant = AssistantPanel(settings)
        self.script_editor.ask_assistant.connect(self.ask_assistant)
        self.script_editor.commit_requested.connect(self.commit)
        self.history = QUndoView(self.undo_group)
        self.history.setEmptyLabel("<project opened>")
        self.browser.file_selected.connect(self.inspector.show_selection)
        self.scene_panel.entity_selected.connect(self.inspector.show_entity)
        self.scene_panel.entity_selected.connect(self.viewport.set_selected)
        self.scene_panel.entity_selected.connect(self.animation_panel.show_entity)
        self.inspector.open_animation.connect(self.edit_animation)
        self.inspector.setMinimumWidth(340)
        self.inspector.open_script.connect(self.edit_script)
        self.inspector.open_object.connect(self.edit_object)
        self.browser.setMinimumWidth(220)
        widgets = {"project": self.browser, "scene": self.scene_panel, "inspector": self.inspector,
                   "log": self.log_panel, "history": self.history, "viewport": self.viewport,
                   "scripts": self.script_editor, "assistant": self.assistant,
                   "project_page": self.project_page, "objects": self.objects_panel,
                   "calendar": self.calendar_panel, "environment": self.environment_panel,
                   "terrain": self.terrain_panel, "world_types": self.world_type_panel,
                   "scenes": self.scenes_panel, "animation": self.animation_panel,
                   "audio": self.audio_panel, "shaders": self.shader_editor,
                   "stats": self.stats_panel, "menus": self.menu_editor,
                   "input": self.input_panel, "localisation": self.localisation_panel}
        self.panels: dict[str, QtAds.CDockWidget] = {}
        for key, title in PANELS.items():
            dock = QtAds.CDockWidget(self.dock_manager, title)
            dock.setObjectName(key)
            # Panels scroll themselves; without ADS's extra scroll area their minimum sizes count.
            dock.setWidget(widgets[key], QtAds.CDockWidget.eInsertMode.ForceNoScrollArea)
            dock.setMinimumSizeHintMode(
                QtAds.CDockWidget.eMinimumSizeHintMode.MinimumSizeHintFromContentMinimumSize)
            self.panels[key] = dock
        self._arrange_default()
        self._default_state = self.dock_manager.saveState()

        self._build_menus()
        self._build_play_toolbar()
        self._restore_session()
        # The layout (panels, tab order, floating windows) is kept as it changes, not only on a
        # tidy exit, so a crash or a killed editor doesn't lose it.
        self._layout_saver = QTimer(self)
        self._layout_saver.setInterval(3000)
        self._layout_saver.timeout.connect(self.save_session_layout)
        self._layout_saver.start()
        self.themes.apply(settings.get("theme"))
        self.set_project(None)

    # ---- layouts -----------------------------------------------------------------------
    def _arrange_default(self) -> None:
        area = QtAds.DockWidgetArea
        left = self.dock_manager.addDockWidget(area.LeftDockWidgetArea, self.panels["project"])
        self.dock_manager.addDockWidgetTabToArea(self.panels["scene"], left)
        self._tab_beside_scene("scenes")
        self.panels["scene"].setAsCurrentTab()
        self.dock_manager.addDockWidget(area.RightDockWidgetArea, self.panels["inspector"])
        bottom = self.dock_manager.addDockWidget(area.BottomDockWidgetArea, self.panels["log"])
        self.dock_manager.addDockWidgetTabToArea(self.panels["history"], bottom)
        self.panels["log"].setAsCurrentTab()
        self._place_viewport()
        self._place_script_editor()
        self._tab_behind_viewport("project_page")
        self._tab_behind_viewport("objects")
        self._tab_behind_viewport("world_types")
        self._tab_behind_viewport("animation")
        self._tab_behind_viewport("audio")
        self._tab_behind_viewport("shaders")
        self._tab_behind_viewport("stats")
        self._tab_behind_viewport("menus")
        self._tab_behind_viewport("input")
        self._tab_behind_viewport("localisation")
        self._place_assistant()
        self._tab_behind_inspector("calendar")
        self._tab_behind_inspector("environment")
        self._tab_behind_inspector("terrain")

    def _place_assistant(self) -> None:
        """The Assistant is a tab behind the Inspector."""
        self._tab_behind_inspector("assistant")

    def _tab_behind_inspector(self, key: str) -> None:
        """A tab in the Inspector's area (beside the Viewport, so both show at once)."""
        area = self.panels["inspector"].dockAreaWidget()
        if area is not None:
            self.dock_manager.addDockWidgetTabToArea(self.panels[key], area)
            self.panels["inspector"].setAsCurrentTab()
        else:
            self.dock_manager.addDockWidget(QtAds.DockWidgetArea.RightDockWidgetArea,
                                            self.panels[key])

    def _time_scrubbed(self, time: int, solar_phase: float) -> None:
        """The Calendar dock's scrubber: the viewport's sun follows, and the running game's
        clock."""
        self.viewport.set_solar_phase(solar_phase)
        if self.session is not None and self.session.running:
            self.session.set_time(time)

    def ask_assistant(self, code: str, file: str) -> None:
        self.panels["assistant"].toggleView(True)
        self.panels["assistant"].setAsCurrentTab()
        self.assistant.ask_about(code, file)

    def _place_script_editor(self) -> None:
        """The Script editor shares the Viewport's area, as a tab behind it."""
        self._tab_behind_viewport("scripts")

    def _tab_beside_scene(self, key: str) -> None:
        """A tab in the Scene panel's area (the left)."""
        area = self.panels["scene"].dockAreaWidget()
        if area is not None:
            self.dock_manager.addDockWidgetTabToArea(self.panels[key], area)
            self.panels["scene"].setAsCurrentTab()
        else:
            self.dock_manager.addDockWidget(QtAds.DockWidgetArea.LeftDockWidgetArea,
                                            self.panels[key])

    def _tab_behind_viewport(self, key: str) -> None:
        area = self.panels["viewport"].dockAreaWidget()
        if area is not None:
            self.dock_manager.addDockWidgetTabToArea(self.panels[key], area)
            self.panels["viewport"].setAsCurrentTab()
        else:
            self.dock_manager.addDockWidget(QtAds.DockWidgetArea.RightDockWidgetArea,
                                            self.panels[key])

    def _place_viewport(self) -> None:
        """The Viewport goes above the central start page and takes most of its height."""
        central = self.dock_manager.centralWidget().dockAreaWidget()
        self.dock_manager.addDockWidget(QtAds.DockWidgetArea.TopDockWidgetArea,
                                        self.panels["viewport"], central)
        splitter = central.parentSplitter()
        if splitter is not None and splitter.count() == 2:
            total = max(sum(splitter.sizes()), 400)
            splitter.setSizes([total * 4 // 5, total - total * 4 // 5])

    def _layout_record(self) -> dict:
        return {"state": layout_store.pack(self.dock_manager.saveState()),
                "geometry": layout_store.pack(self.saveGeometry()),
                "panels": list(PANELS)}

    def apply_layout(self, record: dict, geometry: bool = True) -> bool:
        if geometry and record.get("geometry"):
            self.restoreGeometry(layout_store.unpack(record["geometry"]))
        ok = self.dock_manager.restoreState(layout_store.unpack(record["state"]))
        self._rescue_windows()
        return ok

    def _rescue_windows(self) -> None:
        """Move the window and any floating panels back if their monitor has gone."""
        moved = layout_store.keep_on_screen(self)
        for floating in self.dock_manager.floatingWidgets():
            moved |= layout_store.keep_on_screen(floating)
        if moved:
            log.info("Moved windows from a monitor that is no longer connected.")

    def save_session_layout(self) -> None:
        """Keeps the current layout for next time (if it has changed)."""
        record = self._layout_record()
        if record != self.settings.get("layout_last"):
            self.settings.set("layout_last", record)

    def _restore_session(self) -> None:
        last = self.settings.get("layout_last")
        if last:
            try:
                self.apply_layout(last)
            except (KeyError, ValueError):
                log.warning("The saved layout could not be restored; using the default.")
                return
            # Panels added since the layout was saved go where the default layout puts them.
            saved = last.get("panels", [])
            if "viewport" not in saved:
                self._place_viewport()
            if "scripts" not in saved:
                self._place_script_editor()
            if "assistant" not in saved:
                self._place_assistant()
            if "project_page" not in saved:
                self._tab_behind_viewport("project_page")
            if "objects" not in saved:
                self._tab_behind_viewport("objects")
            if "world_types" not in saved:
                self._tab_behind_viewport("world_types")
            if "animation" not in saved:
                self._tab_behind_viewport("animation")
            if "scenes" not in saved:
                self._tab_beside_scene("scenes")
            if "shaders" not in saved:
                self._tab_behind_viewport("shaders")
            if "stats" not in saved:
                self._tab_behind_viewport("stats")
            if "menus" not in saved:
                self._tab_behind_viewport("menus")
            if "input" not in saved:
                self._tab_behind_viewport("input")
            if "localisation" not in saved:
                self._tab_behind_viewport("localisation")
            if "calendar" not in saved:
                self._tab_behind_inspector("calendar")
            if "environment" not in saved:
                self._tab_behind_inspector("environment")
            if "terrain" not in saved:
                self._tab_behind_inspector("terrain")

    def reset_layout(self) -> None:
        self.dock_manager.restoreState(self._default_state)
        for dock in self.panels.values():
            if dock.isClosed():
                dock.toggleView(True)

    def two_monitor_layout(self) -> bool:
        """Default layout, with the Inspector, History and Log tabbed in one floating window on a
        second monitor. Returns False (and keeps Default) when there is only one monitor."""
        self.reset_layout()
        screens = QGuiApplication.screens()
        here = self.screen()
        others = [s for s in screens if s is not here]
        if not others:
            log.info("Only one monitor found, so the Two Monitors layout is the same as Default.")
            return False
        container = self.dock_manager.addDockWidgetFloating(self.panels["inspector"])
        area = self.panels["inspector"].dockAreaWidget()
        for key in ("history", "log"):
            self.dock_manager.addDockWidgetTabToArea(self.panels[key], area)
        target: QRect = others[0].availableGeometry()
        container.setGeometry(target.adjusted(60, 60, -60, -60))
        return True

    def save_layout_as(self) -> None:
        name, ok = QInputDialog.getText(self, "Save Layout", "Layout name:")
        name = name.strip()
        if not ok or not name:
            return
        if name in BUILT_IN_LAYOUTS:
            QMessageBox.warning(self, "Save Layout", f"'{name}' is a built-in layout name.")
            return
        saved = self.settings.get("layouts")
        saved[name] = self._layout_record()
        self.settings.set("layouts", saved)
        log.info("Saved layout '%s'.", name)

    def delete_layout(self, name: str) -> None:
        saved = self.settings.get("layouts")
        saved.pop(name, None)
        self.settings.set("layouts", saved)

    # ---- menus -------------------------------------------------------------------------
    def _build_menus(self) -> None:
        bar = self.menuBar()
        file = bar.addMenu("&File")
        add_action(file, "&New Project…", self.new_project, QKeySequence.StandardKey.New)
        sample_menu = file.addMenu("New &Sample Project")
        from . import samples as sample_projects
        for label, folder, _make in sample_projects.samples():
            add_action(sample_menu, label, lambda f=folder: self.new_sample(f))
        add_action(file, "&Open Project…", self.open_project_dialog, QKeySequence.StandardKey.Open)
        self.recent_menu = file.addMenu("Open &Recent")
        self.recent_menu.aboutToShow.connect(self._fill_recent_menu)
        self.close_action = add_action(file, "&Close Project", self.close_project)
        file.addSeparator()
        self.git_action = add_action(file, "Put Project Under &Git…", self.put_under_git)
        self.commit_action = add_action(file, "Co&mmit…", self.commit, "Ctrl+K")
        file.aboutToShow.connect(self._update_git_action)
        file.addSeparator()
        add_action(file, "&Quit", self.close, QKeySequence.StandardKey.Quit)

        edit = bar.addMenu("&Edit")
        undo = self.undo_group.createUndoAction(self, "&Undo")
        undo.setShortcut(QKeySequence.StandardKey.Undo)
        redo = self.undo_group.createRedoAction(self, "&Redo")
        redo.setShortcut(QKeySequence.StandardKey.Redo)
        edit.addAction(undo)
        edit.addAction(redo)
        edit.addSeparator()
        add_action(edit, "&Preferences…", self.show_preferences,
                   QKeySequence.StandardKey.Preferences)

        build = bar.addMenu("&Build")
        self.cook_action = add_action(build, "&Cook", self.cook_project, "Ctrl+B")
        build.addSeparator()
        self.play_action = add_action(build, "&Play", self.play, "F5")
        self.continue_action = add_action(build, "&Continue", self.continue_play, "Ctrl+F5")
        self.pause_action = add_action(build, "P&ause", self.toggle_pause, "F6")
        self.pause_action.setCheckable(True)
        self.stop_action = add_action(build, "&Stop", self.stop_game, "Shift+F5")
        # The phone's on-screen controls, tried with the mouse (6.0): the next Play shows them.
        self.touch_action = add_action(build, "Play with &Touch Controls",
                                       self._set_touch_controls)
        self.touch_action.setCheckable(True)
        self.touch_action.setChecked(bool(self.settings.get("play_touch_controls", False)))
        self.touch_action.setToolTip("Play shows a phone's on-screen stick and buttons, with the "
                                     "mouse as a finger")
        build.addSeparator()
        self.export_action = add_action(build, "&Export…", self.export_game, "Ctrl+E")

        world = bar.addMenu("W&orld")
        self.world_shape_action = add_action(world, "World &Shape…", self.edit_world_shape)
        self.physics_layers_action = add_action(world, "&Physics Layers…",
                                                self.edit_physics_layers)
        self.ground_textures_action = add_action(world, "&Ground Textures…",
                                                 self.edit_ground_textures)

        assets = bar.addMenu("&Assets")
        self.library_action = add_action(assets, "Asset &Library…", self.show_asset_library,
                                         "Ctrl+Shift+L")
        self.import_asset_action = add_action(assets, "&Import Into Library…",
                                              self.import_into_library)
        self.from_master_action = add_action(assets, "Add from &Master…",
                                             self.add_from_master)
        self.samples_action = add_action(assets, "Add &Sample Assets",
                                         self.add_sample_assets)
        self.import_design_action = add_action(assets, "Import Interface &Design…",
                                               self.import_interface_design)
        assets.addSeparator()
        self.texture_generator_action = add_action(assets, "&Texture Generator…",
                                                   self.show_texture_generator)

        view = bar.addMenu("&View")
        # The viewport toolbar's switch, in the menu too.
        colliders = self.viewport.colliders_action
        colliders.setChecked(bool(self.settings.get("show_colliders")))
        colliders.toggled.connect(lambda on: self.settings.set("show_colliders", on))
        view.addAction(colliders)
        gizmos = self.viewport.gizmos_action
        gizmos.setChecked(self.settings.get("show_gizmos", True) is not False)
        gizmos.toggled.connect(lambda on: self.settings.set("show_gizmos", on))
        view.addAction(gizmos)
        self.themes_menu = view.addMenu("&Themes")
        # Rebuilt each time it opens, so a .qss file added to a Themes folder appears at once.
        self.themes_menu.aboutToShow.connect(self._fill_themes_menu)

        window = bar.addMenu("&Window")
        for dock in self.panels.values():
            window.addAction(dock.toggleViewAction())
        window.addSeparator()
        self.layouts_menu = window.addMenu("&Layouts")
        self.layouts_menu.aboutToShow.connect(self._fill_layouts_menu)

        help_ = bar.addMenu("&Help")
        self.help_action = add_action(help_, f"{APP_NAME} &Help", self.show_help,
                                      QKeySequence.StandardKey.HelpContents)
        help_.addSeparator()
        add_action(help_, f"&About {APP_NAME}", self.show_about)

    def _build_play_toolbar(self) -> None:
        bar = self.addToolBar("Play")
        bar.setObjectName("play_toolbar")
        bar.setMovable(False)
        # Pictures only; the name and shortcut show when the pointer rests on a button.
        bar.setToolButtonStyle(Qt.ToolButtonStyle.ToolButtonIconOnly)
        bar.setIconSize(QSize(PLAY_ICON_SIZE, PLAY_ICON_SIZE))
        for action, name, picture in ((self.play_action, "Play from the start", "play.png"),
                                      (self.continue_action, "Continue where you left off",
                                       "continue.png"),
                                      (self.pause_action, "Pause / Resume", "pause.png"),
                                      (self.stop_action, "Stop", "stop.png")):
            icon = QIcon(str(ICONS_DIR / picture))
            if not icon.isNull():
                action.setIcon(icon)
            keys = action.shortcut().toString(QKeySequence.SequenceFormat.NativeText)
            action.setToolTip(f"{name} ({keys})" if keys else name)
            bar.addAction(action)
        self.play_status = QLabel()
        self.statusBar().addPermanentWidget(self.play_status)
        self._play_state_changed(State.STOPPED)

    def show_preferences(self) -> None:
        PreferencesDialog(self.settings, self).exec()
        self.assistant.refresh_state()
        self.apply_error_log()

    def _fill_recent_menu(self) -> None:
        self.recent_menu.clear()
        recent = self.settings.recent_projects()
        for path in recent:
            add_action(self.recent_menu, f"{path.stem}  ({path.parent})",
                       lambda p=path: self.open_project(p))
        if not recent:
            self.recent_menu.addAction("No recent projects").setEnabled(False)
        self.recent_menu.addSeparator()
        add_action(self.recent_menu, "Clear Recent Projects", self.settings.clear_recent)

    def _fill_themes_menu(self) -> None:
        menu = self.themes_menu
        menu.clear()
        group = QActionGroup(menu)
        current = self.settings.get("theme")

        def add(key: str, label: str) -> None:
            action = QAction(label, menu, checkable=True)
            action.setChecked(key == current)
            action.triggered.connect(lambda _=False, k=key: self.set_theme(k))
            group.addAction(action)
            menu.addAction(action)

        for key, (label, _scheme) in THEMES.items():
            add(key, label)
        stylesheets = qss_themes(self.settings.dir)
        if stylesheets:
            menu.addSeparator()
        for name in stylesheets:
            add(QSS_PREFIX + name, theme_title(name))

    def _fill_layouts_menu(self) -> None:
        menu = self.layouts_menu
        menu.clear()
        add_action(menu, "Default", self.reset_layout)
        add_action(menu, "Two Monitors", self.two_monitor_layout)
        saved = self.settings.get("layouts")
        if saved:
            menu.addSeparator()
            for name, record in sorted(saved.items()):
                add_action(menu, name, lambda r=record: self.apply_layout(r, geometry=False))
        menu.addSeparator()
        add_action(menu, "Save Current Layout As…", self.save_layout_as)
        if saved:
            delete = menu.addMenu("Delete Layout")
            for name in sorted(saved):
                add_action(delete, name, lambda n=name: self.delete_layout(n))
        add_action(menu, "Reset Layout", self.reset_layout)

    # ---- themes and about ----------------------------------------------------------------
    def set_theme(self, key: str) -> None:
        if self.themes.apply(key):
            self.settings.set("theme", key)
            log.info("Theme: %s", key)

    def show_help(self) -> None:
        """The guide (docs/help/Midgard_Help.md) in its window: navigation, search, PDF."""
        from .help import show_help
        show_help(self.settings.dir, self)

    def show_about(self) -> None:
        AboutDialog(self, engine_info()).exec()

    # ---- projects ----------------------------------------------------------------------
    def new_sample(self, folder: str) -> Project | None:
        """A sample project (the World Tour, the Scene Tour) made in the projects folder, under
        a name not taken there, and opened."""
        from . import samples as sample_projects
        if not self.unsaved_scripts_handled():
            return None
        label, _folder, make = next(s for s in sample_projects.samples() if s[1] == folder)
        parent = projects_dir(self.settings)
        parent.mkdir(parents=True, exist_ok=True)
        try:
            project = make(parent, sample_projects.free_name(parent, folder))
        except (ProjectError, RuntimeError, OSError) as e:
            QMessageBox.warning(self, "New Sample Project", f"The {label} couldn't be made: {e}")
            return None
        project_root = project.config_path
        project.deleteLater()
        if self.open_project(project_root):
            log.info("Made the %s sample in %s", label, project_root.parent)
        return self.project

    def new_project(self) -> None:
        dialog = NewProjectDialog(self.settings, self)
        if dialog.exec() and dialog.project:
            self.set_project(dialog.project)
            log.info("Created project %s in %s", dialog.project.name, dialog.project.root)

    def open_project_dialog(self) -> None:
        path, _ = QFileDialog.getOpenFileName(
            self, "Open Project", str(projects_dir(self.settings)),
            "Midgard projects (*.config)")
        if path:
            self.open_project(Path(path))

    def open_project(self, config: Path) -> bool:
        if not self.unsaved_scripts_handled():
            return False
        try:
            project = Project.open(config)
        except ProjectError as e:
            QMessageBox.warning(self, "Open Project", str(e))
            log.error("Could not open %s: %s", config, e)
            return False
        self.set_project(project)
        log.info("Opened project %s", project.name)
        return True

    def close_project(self) -> None:
        if self.unsaved_scripts_handled():
            self.set_project(None)

    def unsaved_scripts_handled(self, can_cancel: bool = True) -> bool:
        """Asks about scripts (and shaders) with unsaved changes. False if the user
        cancelled."""
        modified = [e for e in self.script_editor.editors() + self.shader_editor.editors()
                    if e.document().isModified()]
        if not modified:
            return True
        buttons = QMessageBox.StandardButton.Save | QMessageBox.StandardButton.Discard
        if can_cancel:
            buttons |= QMessageBox.StandardButton.Cancel
        names = ", ".join(e.path.name for e in modified)
        answer = QMessageBox.question(self, "Unsaved Scripts",
                                      f"Save the changes to {names}?", buttons)
        if answer == QMessageBox.StandardButton.Cancel:
            return False
        if answer == QMessageBox.StandardButton.Save:
            self.script_editor.save_all()
            self.shader_editor.save_all()
        return True

    def _update_git_action(self) -> None:
        enabled, text = vcs.status_text(self.project)
        self.git_action.setEnabled(enabled)
        self.git_action.setText(text)
        in_git = self.project is not None and vcs.repository_root(self.project.root) is not None
        self.commit_action.setEnabled(in_git)
        self.script_editor.commit_button.setEnabled(in_git)
        self.script_editor.commit_button.setToolTip(
            "Commit the project's changes to Git, with a message" if in_git else
            "The project isn't in Git yet: File ▸ Put Project Under Git…")

    def commit(self) -> None:
        """File ▸ Commit… and the Script editor's Commit… button."""
        if self.project is None:
            return
        if vcs.repository_root(self.project.root) is None:
            QMessageBox.information(self, "Commit", "The project isn't in Git yet. Choose "
                                    "File ▸ Put Project Under Git… first.")
            return
        self.script_editor.save_all()  # commit what is in the editor
        if not vcs.changed_files(self.project):
            QMessageBox.information(self, "Commit", "Nothing has changed since the last commit.")
            return
        if CommitDialog(self.project, self).exec():
            self._refresh_git_views()

    def _refresh_git_views(self) -> None:
        for editor in self.script_editor.editors():
            editor.refresh_git()
        self.script_editor._update_titles()
        self._update_git_action()

    def put_under_git(self) -> None:
        if self.project is not None and put_project_under_git(self.project, self):
            self._refresh_git_views()

    def edit_object(self, object_id: str) -> None:
        """Shows the Objects panel, with an object selected (from the Inspector's Edit)."""
        self.panels["objects"].toggleView(True)
        self.panels["objects"].setAsCurrentTab()
        if object_id:
            self.objects_panel.select_object(object_id)

    def place_object(self, object_id: str) -> None:
        """Objects panel ▸ Place in Scene: an instance in the scene, selected, in view."""
        if self.scene_panel.add_object(object_id) is not None:
            self.panels["viewport"].toggleView(True)
            self.panels["viewport"].setAsCurrentTab()

    def apply_error_log(self) -> None:
        """error.log on when Preferences and the open project (if any) both say so."""
        on = bool(self.settings.get("error_log", True))
        if self.project is not None:
            on = on and bool(self.project.config.get("error_log", True))
        self.error_log.set_enabled(on)

    def library_window(self) -> AssetWindow:
        """The Asset Library's own window (made when first wanted)."""
        if self.asset_window is None:
            self.asset_window = AssetWindow(self)
            self.asset_window.set_project(self.project)
        return self.asset_window

    def add_from_master(self) -> None:
        """Assets ▸ Add from Master…: copies from the Master Asset Library (milestone 5.13b)."""
        self.show_asset_library()
        self.asset_window.add_from_master()

    def show_asset_library(self) -> None:
        window = self.library_window()
        window.show()
        window.raise_()
        window.activateWindow()

    def show_texture_generator(self) -> None:
        """The Texture Generator (5.17), one window per project."""
        from .docks.texture_generator import TextureGenerator
        if self.project is None:
            return
        window = getattr(self, "_texture_generator", None)
        if window is None or window.project is not self.project:
            window = TextureGenerator(self.project, self.settings, self)
            self._texture_generator = window
        window.show()
        window.raise_()
        window.activateWindow()

    def add_sample_assets(self) -> tuple[list, list]:
        """Midgard's CC0 samples (the Superhero, its animations, the Avocado) into the
        project's library."""
        from . import asset_library
        added, left = asset_library.add_samples(self.project)
        for asset in added:
            log.info("Added the sample '%s' to the library (%s)", asset.name, asset.id)
        for why in left:
            log.info("Sample not added: %s", why)
        self.show_asset_library()
        self.asset_window.refresh()
        return added, left

    def import_interface_design(self, folder: str | None = None):
        """Assets ▸ Import Interface Design…: a design made in Image Transmorgrifier's Menu
        Designer (its .itdesign folder) copied into the project's designs/ folder. Returns the
        design's DesignInfo, or None if nothing was imported."""
        from . import ui_designs
        if self.project is None:
            return None
        if folder is None:
            folder = QFileDialog.getExistingDirectory(
                self, "Import an interface design (its .itdesign folder)")
            if not folder:
                return None
        try:
            try:
                info = ui_designs.import_design(self.project, Path(folder))
            except ui_designs.DesignExists as e:
                answer = QMessageBox.question(self, "Import Interface Design",
                                              f"{e}\n\nReplace it with this one?")
                if answer != QMessageBox.StandardButton.Yes:
                    return None
                info = ui_designs.import_design(self.project, Path(folder), replace=True)
            try:
                ui_designs.load_design(self.project, info.id)  # (it must run, here, now)
            except ui_designs.DesignError:
                ui_designs.remove_design(self.project, info.id)  # (none left that doesn't)
                raise
        except ui_designs.DesignError as e:
            QMessageBox.warning(self, "Import Interface Design", str(e))
            return None
        log.info("Imported the interface design '%s' (%s)", info.name, info.id)
        self.statusBar().showMessage(
            f"Imported the interface design '{info.name}' ({len(info.elements)} elements).", 8000)
        return info

    def import_into_library(self) -> None:
        self.show_asset_library()
        self.asset_window.import_dialog()

    def edit_animation(self, entity_id: str) -> None:
        """Shows a character's animation graph in the Animation editor (the Inspector's)."""
        self.panels["animation"].toggleView(True)
        self.panels["animation"].setAsCurrentTab()
        self.animation_panel.show_entity(entity_id)

    def edit_ground_textures(self) -> None:
        """The World Types panel on its Ground Textures tab, the scene's world type chosen
        (World ▸ Ground Textures, and the Terrain panel's button)."""
        self.panels["world_types"].toggleView(True)
        self.panels["world_types"].setAsCurrentTab()
        world = None
        if self.project is not None:
            from . import world_types
            world = world_types.scene_world(self.project)
        self.world_type_panel.show_ground_textures(world["world_type"] if world else None)

    def edit_shader(self, shader: str) -> None:
        """Shows a surface shader in the Shader editor (the Material editor's Edit button)."""
        self.panels["shaders"].toggleView(True)
        self.panels["shaders"].setAsCurrentTab()
        if shader:
            self.shader_editor.open_shader(shader)

    def _shader_saved(self, shader: str) -> None:
        """A shader saved: the Viewport and open Material editors draw it as it is now."""
        self.viewport.shader_changed(shader)
        MaterialDialog.refresh_all()
        if self.session is not None and self.session.running:
            self.session.files_saved()  # (the running game changes at once, 5.17)

    def edit_script(self, module: str) -> None:
        """Shows a script in the Script editor (from the Inspector's Edit button)."""
        if not module:
            return
        self.panels["scripts"].toggleView(True)
        self.panels["scripts"].setAsCurrentTab()
        self.script_editor.open_module(module)

    def _script_error(self, error: dict) -> None:
        """A script failed in the running game: show the line in the Script editor."""
        self.panels["scripts"].toggleView(True)
        self.panels["scripts"].setAsCurrentTab()
        self.script_editor.show_error(error.get("file", ""), int(error.get("line", 0)),
                                      error.get("message", ""))

    def _show_title(self) -> None:
        if self.project is None:
            self.setWindowTitle(APP_NAME)
            return
        scene = scenes.name(self.project, self.project.scene)
        self.setWindowTitle(f"{APP_NAME} - {self.project.name} - {scene}")

    def open_scene(self, scene: str) -> None:
        """Edit another of the game's scenes (the Scenes panel's Open). A game that is running
        is stopped first: it was playing the scene being left."""
        if self.project is None or scene == self.project.scene:
            return
        self.stop_game()
        self.project.open_scene(scene)
        self._play_state_changed(self.session.state if self.session else State.STOPPED)
        log.info("Editing scene %s", scenes.name(self.project, scene))

    def edit_world_shape(self) -> None:
        if self.project is not None:
            WorldShapeDialog(self.project, self).exec()

    def edit_physics_layers(self) -> None:
        if self.project is not None:
            PhysicsLayersDialog(self.project, self).exec()

    def set_project(self, project: Project | None) -> None:
        if self.session is not None:
            self.session.stop()
            self.session.deleteLater()
            self.session = None
        if self.project is not None:
            if self.backups is not None:
                self.backups.backup_if_needed()
                self.backups.deleteLater()
                self.backups = None
            self.undo_group.removeStack(self.project.undo_stack)
            self.project.deleteLater()
        self.project = project
        if project is not None:
            project.scene = scenes.start_scene(project)  # (before the panels look)
            project.scene_opened.connect(lambda _s: self._show_title())
            project.scenes_changed.connect(lambda _s: self._show_title())
        self.browser.set_project(project)
        self.inspector.set_project(project)
        self.scene_panel.set_project(project)
        self.viewport.set_project(project)
        self.script_editor.set_project(project)
        self.shader_editor.set_project(project)
        self.assistant.set_project(project)
        self.project_page.set_project(project)
        self.objects_panel.set_project(project)
        self.calendar_panel.set_project(project)
        self.environment_panel.set_project(project)
        self.terrain_panel.set_project(project)
        self.world_type_panel.set_project(project)
        self.animation_panel.set_project(project)
        self.audio_panel.set_project(project)
        self.stats_panel.set_project(project)
        self.input_panel.set_project(project)
        self.menu_editor.set_project(project)
        self.localisation_panel.set_project(project)
        self.scenes_panel.set_project(project)
        MaterialDialog.close_all()
        CameraDialog.close_all()
        if self.content_watcher is not None:
            self.content_watcher.stop()
            self.content_watcher.deleteLater()
            self.content_watcher = None
        if project is not None:  # models and images saved again are picked up
            self.content_watcher = ContentWatcher(project, parent=self)
            self.content_watcher.start()
        self._update_git_action()
        for action in (self.close_action, self.cook_action, self.export_action,
                       self.world_shape_action, self.physics_layers_action,
                       self.library_action, self.import_asset_action, self.samples_action,
                       self.from_master_action, self.import_design_action,
                       self.texture_generator_action):
            action.setEnabled(project is not None)
        if self.asset_window is not None:
            self.asset_window.set_project(project)
        self.error_log.set_folder(project.root if project is not None else None)
        if project is not None:
            project.config_changed.connect(lambda key: key == "error_log" and
                                           self.apply_error_log())
        self.apply_error_log()
        if project is not None:
            self.session = PlaySession(project, self)
            self.session.design_source = self.menu_editor.design_message
            self.menu_editor.design_changed = self.session.design_changed
            self.session.state_changed.connect(self._play_state_changed)
            self.session.stats_received.connect(self._play_stats)
            self.session.script_error.connect(self._script_error)
        self._play_state_changed(State.STOPPED)
        if project is None:
            self.setWindowTitle(APP_NAME)
            self.start.show_welcome(self.settings.recent_projects())
            return
        self._show_title()
        self.undo_group.addStack(project.undo_stack)
        self.undo_group.setActiveStack(project.undo_stack)
        self.settings.add_recent(project.config_path)
        self.settings.set("last_project_dir", str(project.root.parent))
        self.backups = BackupScheduler(project, int(self.settings.get("backup_keep")),
                                       int(self.settings.get("backup_minutes")), self)
        self.start.show_project(project)
        project.string_changed.connect(lambda *_: self.start.show_project(project))
        project.config_changed.connect(lambda *_: self.start.show_project(project))

    # ---- build -------------------------------------------------------------------------
    def cook_project(self, entry_scene: str | None = None) -> Path | None:
        """Cook the open project for this machine, starting in entry_scene (none: the starting
        scene). Returns the package folder."""
        if self.project is None:
            return None
        try:
            result = cook(self.project, entry_scene=entry_scene)
        except (CookError, OSError) as e:
            QMessageBox.warning(self, "Cook", str(e))
            log.error("Cook failed: %s", e)
            return None
        for warning in result.warnings:
            log.warning(warning)
        log.info("Cooked %s to %s (%d asset(s))", self.project.name, result.out_dir,
                 len(result.manifest["content"]))
        return result.out_dir

    def export_game(self) -> None:
        if self.project is not None:
            ExportDialog(self.project, self.settings, self).exec()

    # ---- play-in-editor ----------------------------------------------------------------
    def play_folder(self) -> Path | None:
        """Where Play keeps the game's world (clock, the player's place) and the player's
        profile (camera view) between runs, for Continue: .midgard/play/<scene>/ in the project
        (each scene played has its own)."""
        if self.project is None:
            return None
        return self.project.work_dir / "play" / self.project.scene

    def can_continue(self) -> bool:
        folder = self.play_folder()
        return folder is not None and (folder / "world" / "world.db").is_file()

    def continue_play(self) -> None:
        """Like Play, but picking up where the last Play ended: the player's place and facing,
        the clock and the camera view."""
        self.play(fresh=False)

    def play(self, fresh: bool = True) -> None:
        """Cooks the project and runs it, linked to the editor: edits reach the running game.
        Play starts from the scene as designed; Continue (fresh=False) where the last one
        ended. Either way the game keeps where it got to, for the next Continue."""
        if self.session is None or self.session.running:
            return
        self.script_editor.save_all()  # the game runs what is in the editor
        runtimes = runtime_candidates()
        if not runtimes:
            QMessageBox.warning(self, "Play",
                                "The engine runtime was not found. Build the engine first "
                                "(see the README), or use a packaged editor.")
            return
        package = self.cook_project(entry_scene=self.project.scene)  # Play: the open scene
        if package is None:
            return
        folder = self.play_folder()
        profile = folder / "profile" / "profile.json"
        # The window as the player left it (full screen or not: a player's preference, as in an
        # exported game), unless the Project Page's Starts changed since: then as it says.
        from . import menus
        starts = menus.game_settings(self.project).get("window", "windowed")
        changed = _read_text(folder / "starts") not in ("", starts)
        window = "" if changed else _kept_window(profile)
        if fresh or not self.can_continue():
            shutil.rmtree(folder, ignore_errors=True)  # the scene's start, the calendar's start
        elif changed:
            _forget_window(profile)
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "starts").write_text(starts, encoding="utf-8")
        if window and not profile.exists():
            profile.parent.mkdir(parents=True, exist_ok=True)
            profile.write_text(json.dumps({"window": window}), encoding="utf-8")
        extra = ["--world", str(folder / "world"), "--player-profile", str(folder / "profile")]
        if self.touch_action.isChecked():
            extra.append("--touch-controls")
        try:
            self.session.start(runtimes[0], package, extra)
        except LinkError as e:
            QMessageBox.warning(self, "Play", str(e))
            return
        log.info("%s %s", "Playing" if fresh else "Continuing", package)

    def _show_screen_in_game(self, screen_id: str) -> None:
        """The Menu editor's Show in Game: the running game shows the screen."""
        if self.session is None or not self.session.running:
            self.statusBar().showMessage("Press Play first: Show in Game shows the screen in "
                                         "the game playing now.", 6000)
            return
        self.session.show_screen(screen_id)

    def _set_touch_controls(self, on: bool | None = None) -> None:
        self.settings.set("play_touch_controls", bool(self.touch_action.isChecked()))

    def toggle_pause(self) -> None:
        if self.session is None:
            return
        if self.session.state == State.PAUSED:
            self.session.resume()
        else:
            self.session.pause()

    def stop_game(self) -> None:
        if self.session is not None and self.session.running:
            self.session.stop()

    def _play_state_changed(self, state: State) -> None:
        has_project = self.session is not None
        self.play_action.setEnabled(has_project and state == State.STOPPED)
        self.continue_action.setEnabled(has_project and state == State.STOPPED and
                                        self.can_continue())
        self.pause_action.setEnabled(state in (State.PLAYING, State.PAUSED))
        self.pause_action.setChecked(state == State.PAUSED)
        self.stop_action.setEnabled(state != State.STOPPED)
        self.play_status.setText({State.STOPPED: "", State.STARTING: "Starting the game…",
                                  State.PLAYING: "Playing", State.PAUSED: "Paused"}[state])

    def _play_stats(self, stats: dict) -> None:
        state = "Paused" if stats.get("paused") else "Playing"
        self.play_status.setText(f"{state} · {stats.get('fps', 0)} fps · "
                                 f"{stats.get('draw_calls', 0)} draws")
    # ---- shutdown ----------------------------------------------------------------------
    def closeEvent(self, event: QCloseEvent) -> None:
        if not self.unsaved_scripts_handled():
            event.ignore()
            return
        self.assistant.cancel()
        if self.session is not None:
            self.session.stop()
        self.save_session_layout()
        if self.backups is not None:
            self.backups.backup_if_needed()
        self.error_log.set_enabled(False)  # (its hooks go with the window)
        super().closeEvent(event)
