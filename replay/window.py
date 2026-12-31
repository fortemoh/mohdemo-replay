"""The main window: ties the demos, the videos and the game together."""

import os
from collections.abc import Callable
from dataclasses import replace
from itertools import groupby

from PySide6.QtCore import QFileSystemWatcher, Qt, QTimer, Signal
from PySide6.QtWidgets import (
    QFileDialog, QHBoxLayout, QLabel, QMainWindow, QPushButton, QSizePolicy, QSplitter, QVBoxLayout, QWidget,
)

from .demolist import DemoList
from .filterbar import FilterBar
from .jobs import Clip, Job, Status, file_name, make_jobs, number
from .player import Player
from .queueview import QueueView
from .record_dialog import Offer, RecordDialog
from .runtime import tool_path
from .settings import Settings
from .settings_dialog import SettingsDialog
from .text import about, clock, count, demo_name, shown
from .tool import Demo, Filter, Listing, Tool
from .videos import Videos
from .widgets import faint, on_click, record_icon

class Window(QMainWindow):
    closed = Signal()  # and all it ran has ended

    def __init__(self, settings: Settings):
        super().__init__()
        self.setWindowTitle("MoH Demo Replay")
        self.resize(1200, 720)
        self.settings = settings
        self.tool = Tool(self)
        self.player = Player(settings, self)
        self.videos = Videos(settings, self)
        self._listing = Listing([], [], [], [])
        self._total = 0  # demos in the folder
        self._indexing = ""  # how far it is, "" when done
        self._failed: list[dict] = []  # demos that couldn't be indexed
        self._watched: Demo | None = None
        self._pending_select: set[str] | None = None
        self._closing = False

        self.filters = FilterBar(settings)
        self.demos = DemoList()
        self.queue = QueueView(self.videos, settings)
        self.counted = QLabel()
        self.message = faint(QLabel())
        self.message.setSizePolicy(QSizePolicy.Policy.Ignored, QSizePolicy.Policy.Preferred)
        self.record = on_click(QPushButton(record_icon(), "Record…"), self._record,
                               "The demos selected, or all those listed if none is")
        listed = QWidget()
        box = QVBoxLayout(listed)
        box.setContentsMargins(0, 0, 0, 0)
        box.addWidget(self.demos, 1)
        footer = QHBoxLayout()
        footer.addWidget(self.counted)
        footer.addSpacing(12)
        footer.addWidget(self.message, 1)
        footer.addWidget(self.record)
        box.addLayout(footer)
        splitter = QSplitter(Qt.Orientation.Vertical, childrenCollapsible=False)
        splitter.addWidget(listed)
        splitter.addWidget(self.queue)
        splitter.setStretchFactor(0, 1)
        splitter.setSizes([480, 210])
        central = QWidget()
        box = QVBoxLayout(central)
        box.addWidget(self.filters)
        box.addWidget(splitter, 1)
        self.setCentralWidget(central)

        # while indexing, the list is asked for again now and then
        self._refresher = QTimer(self, singleShot=True, interval=2000, timeout=self._query)
        self._watcher = QFileSystemWatcher(self)
        self._rescanner = QTimer(self, singleShot=True, interval=1000, timeout=self._rescan)
        self._watcher.directoryChanged.connect(lambda: self._rescanner.start())
        self.filters.changed.connect(self._filter_changed)
        self.filters.folder_wanted.connect(self.choose_folder)
        self.filters.settings_wanted.connect(self.edit_settings)
        self.demos.chosen.connect(self._watch)
        self.demos.itemSelectionChanged.connect(self._show_counts)
        self.queue.live_wanted.connect(self._play_live)
        self.queue.edit_wanted.connect(self._edit_job)
        self.queue.filters_wanted.connect(self._load_job_filters)
        self.tool.indexed.connect(self._indexed)
        for part in (self.tool.failed, self.player.told, self.videos.told):
            part.connect(self.tell)
        for part in (self.tool, self.player, self.videos):
            part.ended.connect(self._ended)
        self.filters.search.setFocus()
        self._show_counts()

    def start(self) -> None:
        """Asks for what's missing, then lists the demos and goes on with the videos."""
        if self.settings.ready():
            self._show_demos()
        else:
            self.edit_settings()
        self.videos.load()

    def tell(self, text: str) -> None:
        self.message.setText(text.partition("\n")[0])
        self.message.setToolTip(text)

    # the demos

    def _show_demos(self) -> None:
        if os.path.isdir(self.settings.demos):
            self.open_folder()
        else:
            self.choose_folder()

    def choose_folder(self) -> None:
        folder = QFileDialog.getExistingDirectory(self, "Choose the demos folder", self.settings.demos)
        if folder and folder != self.settings.demos:
            self._pending_select = None
            self.settings.demos = folder
            self._save_settings()
            self.open_folder()

    def open_folder(self) -> None:
        folder = self.settings.demos
        self.filters.folder.setText(os.path.basename(folder.rstrip("/\\")) or folder or "Choose the demos folder")
        self.filters.folder.setToolTip(folder)
        self._total, self._failed = 0, []
        self.demos.show_demos([])
        if self._watcher.directories():
            self._watcher.removePaths(self._watcher.directories())
        self._rescan()

    def _rescan(self) -> None:
        self.tool.open(tool_path(self.settings.exe), self.settings.demos, self._opened)

    def _opened(self, demos: int) -> None:
        self._total = demos
        self._query()

    def _indexed(self, done: int, total: int, failed: list[dict]) -> None:
        self._indexing = f"Indexing demos: {done:,} of {total:,}" if done < total else ""
        self._failed = failed
        self._show_counts()
        if done == total:
            self._query()
        elif not self._refresher.isActive():
            self._refresher.start()

    def _filter_changed(self) -> None:
        self._save_settings()
        self._query()
        if self._watched:
            self.tool.clips([self._watched], self._filter(), self.player.mark)

    def _filter(self) -> Filter:
        return self.filters.filter()

    def _query(self) -> None:
        self._refresher.stop()
        self.tool.query(self._filter(), self._listed)

    def _listed(self, listing: Listing) -> None:
        self._listing = listing
        self.filters.show_names(listing)
        self.demos.show_demos(listing.demos)
        if self._pending_select is not None:
            listed_paths = {demo.path for demo in listing.demos}
            if listed_paths and listed_paths <= self._pending_select:
                self.demos.clearSelection()
                matched = len(listed_paths)
            else:
                matched = self.demos.select_paths(self._pending_select)
            if not self._indexing or matched >= len(self._pending_select):
                self._pending_select = None
        folders = {os.path.normpath(self.settings.demos),
                   *(os.path.normpath(os.path.dirname(self._path(demo))) for demo in listing.demos)}
        watched = {os.path.normpath(folder) for folder in self._watcher.directories()}
        new = folders - watched
        if new:
            self._watcher.addPaths([folder for folder in new if shown(folder) == folder])

    def _path(self, demo: Demo) -> str:
        return os.path.join(self.settings.demos, demo.path)

    def _show_counts(self) -> None:
        picked, listed = self.demos.picked(), len(self._listing.demos)
        self.record.setText(f"Record {count(len(picked), 'demo')}…" if picked else "Record…")
        self.record.setEnabled(bool(picked))
        if self._indexing:
            text = self._indexing
        elif self.demos.selectedItems():
            text = f"{len(picked):,} of the {listed:,} demos selected"
        else:
            text = count(listed, "demo") if listed == self._total else f"{listed:,} of {self._total:,} demos listed"
        frags = sum(demo.frags for demo in picked)
        if frags:
            text += f", {count(frags, 'frag')}, {about(sum(demo.length for demo in picked))}"
        self.counted.setText(text)
        self.counted.setToolTip("\n".join([f"{count(len(self._failed), 'demo')} couldn't be indexed:", *(
            f"{shown(demo['path'])}: {demo['error']}" for demo in self._failed[:20])]) if self._failed else "")

    # the game

    def _watch(self, demo: Demo) -> None:
        self._watched = demo
        self.tool.clips([demo], self._filter(), lambda clips: self.player.watch(self._path(demo), clips))

    def _play_live(self, jobs: list[Job]) -> None:
        self._watched = None
        self.player.live(jobs)

    def _job_folder(self, job: Job) -> str:
        """The demos folder a job came from, falling back to the current folder or clip paths."""
        if job.demos_folder and os.path.isdir(job.demos_folder):
            return job.demos_folder
        dirs = [os.path.dirname(clip.demo) for clip in job.clips if clip.demo]
        if not dirs:
            return self.settings.demos
        current = os.path.normpath(self.settings.demos) if self.settings.demos else ""
        if current and os.path.isdir(current):
            try:
                if all(os.path.commonpath([current, os.path.normpath(path)]) == current for path in dirs):
                    return self.settings.demos
            except ValueError:
                pass
        try:
            common = os.path.commonpath(dirs)
        except ValueError:
            return self.settings.demos
        return common if os.path.isdir(common) else self.settings.demos

    def _load_job_filters(self, job: Job) -> None:
        """Restores a job's demos folder, filters and demo selection into the main window."""
        folder = self._job_folder(job)
        paths: set[str] = set()
        if folder and os.path.isdir(folder):
            for clip in job.clips:
                if not clip.demo:
                    continue
                try:
                    rel = os.path.relpath(clip.demo, folder)
                except ValueError:
                    continue
                if not rel.startswith("..") and not os.path.isabs(rel):
                    paths.add(rel.replace("\\", "/"))
        chosen = Filter.from_fields(job.filters) if job.filters else Filter(sources=list(self.settings.sources))
        folder_changed = bool(folder and os.path.isdir(folder)
                              and os.path.normpath(folder) != os.path.normpath(self.settings.demos))
        self._pending_select = paths or None
        if folder_changed:
            self.filters.set_filter(chosen, emit=False)
            self.settings.demos = folder
            self._save_settings()
            self.open_folder()
        else:
            self.filters.set_filter(chosen, emit=True)
        name = os.path.basename(job.output)
        if job.filters:
            self.tell(f"Loaded filters from {name}")
        else:
            self.tell(f"Loaded {count(len(paths), 'demo')} from {name} (no filters were saved with it)")

    def _edit_job(self, job: Job) -> None:
        if job.status == Status.RECORDING:
            return
        draft = replace(
            self.settings,
            look=replace(job.look),
            encoding=replace(job.encoding),
            record=replace(
                self.settings.record,
                numbers=any(clip.number for clip in job.clips),
                pattern=os.path.splitext(os.path.basename(job.output))[0],
                folder=os.path.dirname(job.output) or self.settings.record.folder,
            ),
        )

        def change_video(then: Callable[[], None]) -> None:
            settings_dialog = SettingsDialog(draft, self, "Video")
            settings_dialog.accepted.connect(then)
            settings_dialog.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
            settings_dialog.open()

        dialog = RecordDialog(draft, None, change_video, self, job=job)

        def accepted() -> None:
            if dialog.reload_filters:
                self._load_job_filters(job)
                return
            clips = dialog.selected_clips()
            if not clips:
                return
            name = draft.record.pattern.strip()
            if name.lower().endswith(".mp4"):
                name = name[:-4]
            output = os.path.join(draft.record.folder, file_name(name, "", 0, "") + ".mp4")
            if dialog.live:
                preview = replace(job, clips=[replace(clip, frags=list(clip.frags)) for clip in clips],
                                  look=replace(draft.look), encoding=replace(draft.encoding))
                if draft.record.numbers:
                    number(preview.clips)
                else:
                    for clip in preview.clips:
                        clip.number = 0
                self._play_live([preview])
            elif job.status == Status.RECORDING:
                self.tell("Pause the video before editing it")
            else:
                self.videos.edit(job, output, draft.look, draft.encoding, draft.record.numbers,
                                 dialog.record_now, clips=clips)
        dialog.accepted.connect(accepted)
        dialog.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        dialog.open()

    def edit_settings(self, tab: str = "Setup", then: Callable[[], None] = lambda: None) -> None:
        before = self.settings.exe, self.settings.game
        dialog = SettingsDialog(self.settings, self, tab)

        def accepted() -> None:
            self._save_settings()
            self.videos.update()
            if (self.settings.exe, self.settings.game) != before:
                self._show_demos()
            then()
        dialog.accepted.connect(accepted)
        dialog.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        dialog.open()

    def _save_settings(self) -> None:
        try:
            self.settings.save()
        except OSError as error:
            self.tell(f"The settings can't be kept: {error}")

    # recording

    def _record(self) -> None:
        demos, chosen = self.demos.picked(), self._filter()
        offer = Offer(len(demos), sum(demo.frags for demo in demos), sum(demo.length for demo in demos),
                      sum(demo.duration for demo in demos))
        dialog = RecordDialog(self.settings, offer, lambda then: self.edit_settings("Video", then), self)

        def accepted() -> None:
            self._save_settings()
            self._plan(demos, chosen, dialog.span, dialog.live)
        dialog.accepted.connect(accepted)
        dialog.setAttribute(Qt.WidgetAttribute.WA_DeleteOnClose)
        dialog.open()

    def _plan(self, demos: list[Demo], chosen: Filter, span: tuple[int, int], live: bool) -> None:
        """Queues the videos of the choice made in the Record dialog, or plays them."""
        choices, what = self.settings.record, self.settings.record.what
        which = {"frags": f", {chosen.words()}", "everything": "", "range": f", {clock(span[0])} to {clock(span[1])}"}
        player = ", ".join(chosen.killers) if what == "frags" else ""

        def planned(clips: list[Clip]) -> None:
            if not clips:
                self.tell("There's nothing to record")
                return
            videos = [(list(group), demo_name(path)) for path, group in groupby(clips, lambda clip: clip.demo)]
            if choices.join and len(videos) > 1:
                videos = [(clips, count(len(videos), "demo"))]
            jobs = [job for video, name in videos for job in make_jobs(
                name + which[what], video, choices, self.settings.look, self.settings.encoding, name, player,
                demos_folder=self.settings.demos, filters=chosen.fields())]
            if live:
                self._play_live(jobs)
            else:
                self.videos.add(jobs)
        if what == "frags":
            self.tell(f"Planning the clips of {count(len(demos), 'demo')}…")
            self.tool.clips([demo for demo in demos if demo.frags], chosen, planned)
        else:
            planned([Clip(self._path(demo), *(span if what == "range" else (0, demo.duration))) for demo in demos])

    # closing

    def closeEvent(self, event) -> None:
        """Hides at once: closed tells when the rest has ended."""
        event.accept()
        if not self._closing:
            self._closing = True
            self.tool.close()
            self.videos.close()
            self.player.stop()
            self._ended()

    def _ended(self) -> None:
        if self._closing and not (self.tool.running or self.player.running or self.videos.running):
            self.closed.emit()
