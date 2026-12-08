# SPDX-License-Identifier: Apache-2.0
"""The Localisation panel (milestone 6.4 step 4): every text the player reads, and its
translation into each of the project's languages.

A table of keys: the English, the translation (type in it), its status (missing; needs review,
because it was marked so or the English has changed since; done) and the note for the translator.
Languages are the project's `languages/<code>/` folders (languages.py, localisation.py). New
Language, Import (PO or CSV) and Export, a filter and a search, Mark Reviewed, and Draft with
Assistant for what is missing (drafts come marked for review). A translation that can't be read,
or uses a {name} the English doesn't, is flagged and the game shows the English for it.

Every edit is a step on the project's undo stack (typing in one cell is one step).
"""
import contextlib
import threading
from pathlib import Path

from PySide6.QtCore import QObject, Qt, QThread, Signal
from PySide6.QtGui import QBrush, QColor
from PySide6.QtWidgets import (
    QAbstractItemView,
    QComboBox,
    QFileDialog,
    QHBoxLayout,
    QInputDialog,
    QLabel,
    QLineEdit,
    QMessageBox,
    QPushButton,
    QTableWidget,
    QTableWidgetItem,
    QVBoxLayout,
    QWidget,
)

from .. import assistant, localisation
from ..project import Project

COLUMNS = ("Key", "English", "Translation", "Status", "Note")
TRANSLATION = 2
STATUS_TEXT = {"missing": "Missing", "review": "Needs review", "done": "Done"}
STATUS_COLOUR = {"missing": "#c0392b", "review": "#b9770e", "done": "#1e8449"}
FILTERS = ("All", "Missing", "Needs review", "Done", "Problems")


class DraftWorker(QObject):
    """Asks the assistant for draft translations on a worker thread."""

    done = Signal(object, str)  # {key: entry}, error

    def __init__(self, client, rows, entries, language, model):
        super().__init__()
        self.client, self.rows, self.entries = client, rows, entries
        self.language, self.model = language, model
        self.stop = threading.Event()

    def run(self) -> None:
        try:
            found = localisation.draft(self.client, self.rows, self.entries, self.language,
                                       self.model, cancelled=self.stop.is_set)
            self.done.emit(found, "")
        except Exception as e:  # noqa: BLE001 - network, key or API errors: shown in the panel
            self.done.emit({}, assistant._describe(e))


class LocalisationPanel(QWidget):
    def __init__(self, parent: QWidget | None = None, settings=None):
        super().__init__(parent)
        self.project: Project | None = None
        self.settings = settings
        self.rows: list[dict[str, str]] = []
        self.entries: dict[str, dict] = {}
        self._filling = False
        self._reloading = False
        self.thread: QThread | None = None
        self.worker: DraftWorker | None = None

        self.language = QComboBox()
        self.language.currentIndexChanged.connect(lambda _i: self.reload())
        self.new_button = QPushButton("New Language…")
        self.new_button.clicked.connect(self.new_language)
        self.delete_button = QPushButton("Delete Language")
        self.delete_button.clicked.connect(self.delete_language)
        self.import_button = QPushButton("Import…")
        self.import_button.setToolTip("Brings in translations from a PO or CSV file (the keys "
                                      "the game has; the rest are ignored)")
        self.import_button.clicked.connect(self.import_file)
        self.export_button = QPushButton("Export…")
        self.export_button.setToolTip("Writes every text with its translation as a PO or CSV "
                                      "file, for a translator or a translation tool")
        self.export_button.clicked.connect(self.export_file)
        self.draft_button = QPushButton("Draft with Assistant")
        self.draft_button.setToolTip("Asks the assistant to translate what is missing; its "
                                     "drafts are marked Needs review")
        self.draft_button.clicked.connect(self.draft_missing)
        top = QHBoxLayout()
        top.addWidget(QLabel("Language"))
        top.addWidget(self.language, 1)
        for b in (self.new_button, self.delete_button, self.import_button, self.export_button,
                  self.draft_button):
            top.addWidget(b)

        self.filter = QComboBox()
        self.filter.addItems(FILTERS)
        self.filter.currentIndexChanged.connect(lambda _i: self.fill())
        self.search = QLineEdit()
        self.search.setPlaceholderText("Search keys, English and translations")
        self.search.setClearButtonEnabled(True)
        self.search.textChanged.connect(lambda _t: self.fill())
        self.review_button = QPushButton("Mark Reviewed")
        self.review_button.setToolTip("Marks the chosen translations as checked")
        self.review_button.clicked.connect(self.mark_reviewed)
        middle = QHBoxLayout()
        middle.addWidget(QLabel("Show"))
        middle.addWidget(self.filter)
        middle.addWidget(self.search, 1)
        middle.addWidget(self.review_button)

        self.table = QTableWidget(0, len(COLUMNS))
        self.table.setHorizontalHeaderLabels(COLUMNS)
        self.table.verticalHeader().setVisible(False)
        self.table.setSelectionBehavior(QAbstractItemView.SelectionBehavior.SelectRows)
        self.table.setEditTriggers(QAbstractItemView.EditTrigger.DoubleClicked |
                                   QAbstractItemView.EditTrigger.EditKeyPressed |
                                   QAbstractItemView.EditTrigger.AnyKeyPressed)
        self.table.setWordWrap(True)
        header = self.table.horizontalHeader()
        header.setStretchLastSection(True)
        self.table.setColumnWidth(0, 200)
        self.table.setColumnWidth(1, 260)
        self.table.setColumnWidth(2, 260)
        self.table.setColumnWidth(3, 100)
        self.table.itemChanged.connect(self._edited)
        self.table.itemSelectionChanged.connect(self._show_problem)

        self.summary = QLabel()
        self.font_note = QLabel()
        self.font_note.setWordWrap(True)
        self.font_note.setStyleSheet("color: #b9770e;")
        self.problem = QLabel()
        self.problem.setWordWrap(True)
        self.problem.setStyleSheet("color: #c0392b;")

        layout = QVBoxLayout(self)
        layout.addLayout(top)
        layout.addLayout(middle)
        layout.addWidget(self.table, 1)
        layout.addWidget(self.summary)
        layout.addWidget(self.font_note)
        layout.addWidget(self.problem)
        self.setEnabled(False)

    # ---- the project -------------------------------------------------------------------------
    def set_project(self, project: Project | None) -> None:
        if self.project is not None:
            with contextlib.suppress(RuntimeError, TypeError):
                self.project.string_changed.disconnect(self._changed)
        self.project = project
        self.setEnabled(project is not None)
        if project is None:
            self.rows, self.entries = [], {}
            self.table.setRowCount(0)
            self.language.clear()
            return
        project.string_changed.connect(self._changed)
        self.refresh_languages()

    def _changed(self, _key: str) -> None:
        if not self._reloading:  # (sync() in reload() says it has changed keys too)
            self.reload()

    def code(self) -> str:
        return self.language.currentData() or ""

    def refresh_languages(self, choose: str = "") -> None:
        keep = choose or self.code()
        self.language.blockSignals(True)
        self.language.clear()
        for p in localisation.list_packs(self.project):
            self.language.addItem(f"{p['name']} ({p['code']})", p["code"])
        index = self.language.findData(keep)
        self.language.setCurrentIndex(max(0, index) if self.language.count() else -1)
        self.language.blockSignals(False)
        self.reload()

    def reload(self) -> None:
        """Reads the table and the chosen language again."""
        if self.project is None or self._reloading:
            return
        self._reloading = True
        try:
            localisation.sync(self.project)
        finally:
            self._reloading = False
        self.rows = localisation.rows(self.project)
        self.entries = localisation.read_entries(self.project, self.code()) if self.code() else {}
        has = bool(self.code())
        for b in (self.delete_button, self.import_button, self.export_button, self.review_button):
            b.setEnabled(has)
        self.draft_button.setEnabled(has and assistant.allowed(self.project))
        self.fill()

    # ---- the table ---------------------------------------------------------------------------
    def _shown(self) -> list[dict[str, str]]:
        want = self.filter.currentText()
        needle = self.search.text().strip().lower()
        out = []
        for r in self.rows:
            e = self.entries.get(r["key"])
            status = localisation.status_of(r, e)
            if want == "Missing" and status != "missing":
                continue
            if want == "Needs review" and status != "review":
                continue
            if want == "Done" and status != "done":
                continue
            if want == "Problems" and not (e and localisation.problem_of(r["english"], e["text"])):
                continue
            if needle and needle not in (r["key"] + " " + r["english"] + " " +
                                         (e["text"] if e else "")).lower():
                continue
            out.append(r)
        return out

    def fill(self) -> None:
        self._filling = True
        try:
            chosen = self.chosen_keys()
            shown = self._shown()
            self.table.setRowCount(len(shown))
            for i, r in enumerate(shown):
                e = self.entries.get(r["key"])
                status = localisation.status_of(r, e)
                cells = (r["key"], r["english"], e["text"] if e else "",
                         STATUS_TEXT[status], r.get("note", ""))
                for c, text in enumerate(cells):
                    item = QTableWidgetItem(text)
                    if c != TRANSLATION:
                        item.setFlags(item.flags() & ~Qt.ItemFlag.ItemIsEditable)
                    if c == 3:
                        item.setForeground(QBrush(QColor(STATUS_COLOUR[status])))
                    self.table.setItem(i, c, item)
                if r["key"] in chosen:
                    self.table.selectRow(i)
            self.table.resizeRowsToContents()
            counts = localisation.counts(self.rows, self.entries)
            self.summary.setText(
                f"{len(self.rows)} texts: {counts['done']} done, {counts['review']} need review, "
                f"{counts['missing']} missing." if self.code() else
                "No language yet: New Language starts one.")
            self.font_note.setText(
                localisation.font_problem(self.project, self.code(), self.entries)
                if self.code() else "")
        finally:
            self._filling = False
        self._show_problem()

    def key_at(self, row: int) -> str:
        item = self.table.item(row, 0)
        return item.text() if item else ""

    def chosen_keys(self) -> list[str]:
        return [self.key_at(i.row()) for i in self.table.selectionModel().selectedRows()]

    def row_of(self, key: str) -> dict[str, str] | None:
        return next((r for r in self.rows if r["key"] == key), None)

    def _show_problem(self) -> None:
        found = []
        for key in self.chosen_keys()[:3]:
            row, e = self.row_of(key), self.entries.get(key)
            if row and e and (why := localisation.problem_of(row["english"], e["text"])):
                found.append(f"{key}: {why}. The game shows the English.")
        self.problem.setText("\n".join(found))

    def _edited(self, item: QTableWidgetItem) -> None:
        if self._filling or item.column() != TRANSLATION or self.project is None:
            return
        key, text = self.key_at(item.row()), item.text()
        row = self.row_of(key)
        if row is None:
            return
        old = self.entries.get(key)
        new = {"text": text, "english": row["english"], "review": False} if text.strip() else None
        if old == new:
            return
        # (The table isn't rebuilt under the cell being edited: only its status is updated.)
        self._reloading = True
        try:
            self.push({key: (old, new)}, f"Translate {key}", merge_key=f"{self.code()}:{key}")
        finally:
            self._reloading = False
        self.entries = localisation.read_entries(self.project, self.code())
        status = localisation.status_of(row, self.entries.get(key))
        cell = self.table.item(item.row(), 3)
        self.font_note.setText(localisation.font_problem(self.project, self.code(), self.entries))
        self._filling = True
        cell.setText(STATUS_TEXT[status])
        cell.setForeground(QBrush(QColor(STATUS_COLOUR[status])))
        self._filling = False
        counts = localisation.counts(self.rows, self.entries)
        self.summary.setText(
            f"{len(self.rows)} texts: {counts['done']} done, {counts['review']} need review, "
            f"{counts['missing']} missing.")
        self._show_problem()

    def push(self, changes: dict, label: str, merge_key: str = "") -> None:
        self.project.undo_stack.push(localisation.SetTranslationsCommand(
            self.project, self.code(), changes, label, merge_key))

    # ---- the buttons -------------------------------------------------------------------------
    def new_language(self) -> None:
        code, ok = QInputDialog.getText(self, "New Language",
                                        "Language code (fr, de, pt-BR, ja):")
        if not ok or not code.strip():
            return
        name, ok = QInputDialog.getText(self, "New Language",
                                        "Its name, as its players read it (Français):")
        if not ok:
            return
        try:
            localisation.new_pack(self.project, code.strip(), name.strip())
        except ValueError as e:
            QMessageBox.warning(self, "New Language", str(e))
            return
        self.refresh_languages(code.strip())

    def delete_language(self) -> None:
        if not self.code():
            return
        if QMessageBox.question(self, "Delete Language",
                                f"Delete the language '{self.code()}' and all its translations? "
                                "This can't be undone.") != QMessageBox.StandardButton.Yes:
            return
        localisation.delete_pack(self.project, self.code())
        self.refresh_languages()

    def import_file(self, path: str = "") -> int:
        path = path or QFileDialog.getOpenFileName(
            self, "Import Translations", "", "Translations (*.po *.csv)")[0]
        if not path:
            return 0
        file = Path(path)
        try:
            text = file.read_text("utf-8")
            found = localisation.parse_csv(text) if file.suffix.lower() == ".csv" \
                else localisation.parse_po(text)
        except (OSError, ValueError, UnicodeDecodeError) as e:
            QMessageBox.warning(self, "Import Translations", f"Can't read {file.name}: {e}")
            return 0
        known = {r["key"]: r for r in self.rows}
        changes = {}
        for key, e in found.items():
            if key in known and self.entries.get(key) != e:
                english = e.get("english") or known[key]["english"]
                changes[key] = (self.entries.get(key), {**e, "english": english})
        if changes:
            self.push(changes, f"Import {len(changes)} translations")
        return len(changes)

    def export_file(self, path: str = "") -> None:
        path = path or QFileDialog.getSaveFileName(
            self, "Export Translations", f"{self.code()}.po",
            "Gettext PO (*.po);;CSV (*.csv)")[0]
        if not path:
            return
        text = localisation.csv_text(self.rows, self.entries) if path.lower().endswith(".csv") \
            else localisation.po_text(self.code(), self.rows, self.entries)
        Path(path).write_text(text, "utf-8", newline="")

    def mark_reviewed(self) -> None:
        changes = {}
        for key in self.chosen_keys():
            e, row = self.entries.get(key), self.row_of(key)
            if e and row and localisation.status_of(row, e) == "review":
                changes[key] = (e, {**e, "review": False, "english": row["english"]})
        if changes:
            self.push(changes, "Mark translations reviewed")

    # ---- the assistant's drafts --------------------------------------------------------------
    def draft_missing(self) -> None:
        if self.thread is not None or not self.code():
            return
        key = assistant.api_key()
        if not key:
            QMessageBox.information(self, "Draft with Assistant",
                                    "Set an API key in the Assistant panel first.")
            return
        import anthropic

        name = self.language.currentText()
        model = (self.settings.get("assistant_model") if self.settings else "") or \
            assistant.DEFAULT_MODEL
        self.worker = DraftWorker(anthropic.Anthropic(api_key=key), list(self.rows),
                                  dict(self.entries), name, model)
        self.thread = QThread(self)
        self.worker.moveToThread(self.thread)
        self.thread.started.connect(self.worker.run)
        self.worker.done.connect(self._drafted)
        self.draft_button.setEnabled(False)
        self.summary.setText("The assistant is drafting…")
        self.thread.start()

    def _drafted(self, found: dict, error: str) -> None:
        if self.thread is not None:
            self.thread.quit()
            self.thread.wait()
        self.thread, self.worker = None, None
        self.draft_button.setEnabled(True)
        if error:
            QMessageBox.warning(self, "Draft with Assistant", error)
        self.apply_draft(found)
        self.reload()

    def apply_draft(self, found: dict) -> None:
        changes = {k: (self.entries.get(k), e) for k, e in found.items()}
        if changes:
            self.push(changes, f"Draft {len(changes)} translations")
