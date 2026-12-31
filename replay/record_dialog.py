"""All about the videos of a Record: what, how it looks and where it goes."""

from collections.abc import Callable
from dataclasses import dataclass, replace

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (
    QCheckBox, QDialog, QDialogButtonBox, QFormLayout, QHeaderView, QLabel, QLineEdit, QMessageBox, QPushButton,
    QRadioButton, QSpinBox, QTreeWidget, QTreeWidgetItem, QVBoxLayout, QWidget,
)

from .gamefiles import player_skins, team_skins
from .jobs import WEAPONS, Clip, Job
from .settings import FOLLOWED_CAMERAS, RECORDER_CAMERAS, UNSHOWN_CAMERAS, VIEWMODELS, Settings
from .text import about, clock, count, demo_name, parse_clock
from .widgets import PathField, Switch, choice, faint, heading, on_click, row

VIEWMODEL_TIPS = {
    "full": "Weapon and arms (cg_drawviewmodel 2)",
    "weapon": "Weapon without arms (cg_drawviewmodel 1)",
    "none": "Hide weapon and arms (cg_drawviewmodel 0)",
}


@dataclass
class Offer:
    """What there is to record; lengths in msec."""
    demos: int
    frags: int
    frags_length: int
    whole_length: int


class RecordDialog(QDialog):
    """Changes settings when it's accepted; live tells it's to be played, not recorded.
    When job is given, edits that queued/finished video instead of creating new ones."""

    def __init__(self, settings: Settings, offer: Offer | None, change_video: Callable[[Callable[[], None]], None],
                 parent: QWidget | None = None, job: Job | None = None):
        """change_video(then) opens the Video tab of Settings, then calls then."""
        super().__init__(parent)
        self.setWindowTitle("Edit video" if job else "Record a video")
        self.setMinimumWidth(860 if job else 780)
        self._settings = settings
        self._job = job
        self.live = False
        self.record_now = False
        self.reload_filters = False
        self.span = (0, 0)  # the stretch of time chosen, when it's a range

        left = self._job_info(job) if job else self._what(offer)
        columns = row(left, 28, self._look())
        columns.setStretch(0, 3 if job else 1)
        columns.setStretch(2, 2 if job else 1)
        tip = ("The video's file name (without .mp4)" if job else
               "{demo} (the demo's file name), {start}, {player} and {date} are replaced")
        self.pattern = QLineEdit(settings.record.pattern, toolTip=tip)
        self.folder = PathField(settings.record.folder, "The folder for videos", folder=True)
        where = QFormLayout()
        where.addRow("File name", self.pattern)
        where.addRow("Folder", self.folder)
        summary = QLabel(settings.encoding.summary(), wordWrap=True)
        change = on_click(QPushButton("Change…"), lambda: change_video(
            lambda: summary.setText(settings.encoding.summary())), "The Video tab of Settings")
        video = row(heading("Video"), 6, summary, change)
        video.setStretchFactor(summary, 1)
        buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Cancel)
        self.play_live_button = on_click(QPushButton("Play live"), self._accept_live,
                                         "Plays the video in the game, as it would be recorded, without recording it")
        buttons.addButton(self.play_live_button, QDialogButtonBox.ButtonRole.ActionRole)
        if job:
            self.save_button = buttons.addButton("Save", QDialogButtonBox.ButtonRole.AcceptRole)
            self.record_button = on_click(QPushButton("Save && Record"), self._accept_record,
                                          "Saves the changes and queues this video to record")
            buttons.addButton(self.record_button, QDialogButtonBox.ButtonRole.ActionRole)
            self.save_button.setDefault(True)
            self._update_clip_count()
        else:
            record = buttons.addButton("Record", QDialogButtonBox.ButtonRole.AcceptRole)
            record.setDefault(True)
        buttons.accepted.connect(self.accept)
        buttons.rejected.connect(self.reject)

        box = QVBoxLayout(self)
        box.addLayout(columns)
        box.addSpacing(12)
        box.addWidget(heading("Where it goes"))
        box.addLayout(where)
        box.addSpacing(12)
        box.addLayout(video)
        box.addSpacing(12)
        box.addWidget(buttons)

    def _job_info(self, job: Job) -> QWidget:
        """An existing job's clips (checkable to drop any), filter reload, and clip numbering."""
        choices = self._settings.record
        page = QWidget()
        box = QVBoxLayout(page)
        box.setContentsMargins(0, 0, 0, 0)
        self.load_filters_button = on_click(
            QPushButton("Load in filters…"), self._accept_reload_filters,
            "Loads this video's filters and demos into the main window to change the frag selection and re-plan")
        self.load_filters_button.setAutoDefault(False)
        self.load_filters_button.setEnabled(bool(job.clips or job.filters or job.demos_folder))
        box.addLayout(row(heading("Video to edit"), None, self.load_filters_button))
        box.addWidget(QLabel(job.label, wordWrap=True))
        self._clip_summary = faint(QLabel(wordWrap=True))
        box.addWidget(self._clip_summary)
        if job.parts:
            box.addWidget(faint(QLabel(
                "Changing clips, cameras, video settings or clip numbers restarts from clip 1.", wordWrap=True)))

        self.clip_filter = QLineEdit(placeholderText="Filter clips (demo, player, weapon…)", clearButtonEnabled=True)
        self.clip_filter.textChanged.connect(self._filter_clips)
        self.select_all_clips = on_click(QPushButton("All"), lambda: self._set_visible_clips(True),
                                         "Check all matching clips")
        self.select_none_clips = on_click(QPushButton("None"), lambda: self._set_visible_clips(False),
                                          "Uncheck all matching clips")
        for button in (self.select_all_clips, self.select_none_clips):
            button.setAutoDefault(False)
        box.addLayout(row(self.clip_filter, 6, self.select_all_clips, self.select_none_clips))

        self.clips_list = QTreeWidget(rootIsDecorated=False, alternatingRowColors=True, uniformRowHeights=True)
        self.clips_list.setHeaderLabels(["#", "Demo", "Time", "Frags"])
        self.clips_list.setMinimumHeight(210)
        header = self.clips_list.header()
        header.setSectionResizeMode(0, QHeaderView.ResizeMode.ResizeToContents)
        header.setSectionResizeMode(1, QHeaderView.ResizeMode.Interactive)
        self.clips_list.setColumnWidth(1, 130)
        header.setSectionResizeMode(2, QHeaderView.ResizeMode.ResizeToContents)
        header.setSectionResizeMode(3, QHeaderView.ResizeMode.Stretch)
        items: list[QTreeWidgetItem] = []
        for index, clip in enumerate(job.clips, 1):
            frags_text = "; ".join(
                f"{frag.killer} → {frag.victim} ({WEAPONS.get(frag.weapon, frag.weapon)})" for frag in clip.frags)
            name = demo_name(clip.demo)
            span = f"{clock(clip.start)}–{clock(clip.end)}"
            item = QTreeWidgetItem([str(clip.number or index), name, span, frags_text])
            item.setFlags(item.flags() | Qt.ItemFlag.ItemIsUserCheckable)
            item.setCheckState(0, Qt.CheckState.Checked)
            item.setData(0, Qt.ItemDataRole.UserRole, clip)
            search_blob = (f"{index} {clip.number} {clip.demo} {span} {frags_text} "
                           f"{'unspecced' if clip.client >= 0 else ''}").lower()
            item.setData(0, Qt.ItemDataRole.UserRole + 1, search_blob)
            tip_lines = [f"{clip.demo} ({span})"]
            if clip.client >= 0:
                tip_lines.append("Unspecced player")
            tip_lines.extend(
                f"{clock(frag.time)}  {frag.killer} → {frag.victim} ({WEAPONS.get(frag.weapon, frag.weapon)})"
                for frag in clip.frags)
            tip = "\n".join(tip_lines)
            for col in range(4):
                item.setToolTip(col, tip)
            items.append(item)
        self.clips_list.addTopLevelItems(items)
        self.clips_list.itemChanged.connect(lambda: self._update_clip_count())
        box.addWidget(self.clips_list, 1)

        self.numbers = QCheckBox("Number the clips", checked=choices.numbers, toolTip=(
            "A number on each clip of the video, and next to it the list of the clips with their frags, a .csv of the "
            "same name"))
        box.addWidget(self.numbers)
        return page

    def selected_clips(self) -> list[Clip]:
        """The clips left checked in Edit video mode, in their order."""
        if not self._job:
            return []
        return [self.clips_list.topLevelItem(i).data(0, Qt.ItemDataRole.UserRole)
                for i in range(self.clips_list.topLevelItemCount())
                if self.clips_list.topLevelItem(i).checkState(0) == Qt.CheckState.Checked]

    def _filter_clips(self, text: str) -> None:
        words = text.lower().split()
        for i in range(self.clips_list.topLevelItemCount()):
            item = self.clips_list.topLevelItem(i)
            blob = item.data(0, Qt.ItemDataRole.UserRole + 1) or ""
            item.setHidden(bool(words) and not all(word in blob for word in words))

    def _set_visible_clips(self, checked: bool) -> None:
        state = Qt.CheckState.Checked if checked else Qt.CheckState.Unchecked
        self.clips_list.blockSignals(True)
        try:
            for i in range(self.clips_list.topLevelItemCount()):
                item = self.clips_list.topLevelItem(i)
                if not item.isHidden():
                    item.setCheckState(0, state)
        finally:
            self.clips_list.blockSignals(False)
        self._update_clip_count()

    def _update_clip_count(self) -> None:
        chosen, total = self.selected_clips(), len(self._job.clips)
        frags = sum(len(clip.frags) for clip in chosen)
        length = sum(clip.length for clip in chosen)
        clips_text = count(total, "clip") if len(chosen) == total else f"{len(chosen):,} of {count(total, 'clip')}"
        details = [clips_text]
        if frags:
            details.append(count(frags, "frag"))
        if chosen:
            details.append(about(length))
        self._clip_summary.setText(", ".join(details))
        has_clips = bool(chosen)
        for button in (self.save_button, self.record_button, self.play_live_button):
            button.setEnabled(has_clips)

    def _what(self, offer: Offer) -> QWidget:
        """The choices that have something to record, the last one made chosen again."""
        choices = self._settings.record
        page = QWidget()
        box = QVBoxLayout(page)
        box.setContentsMargins(0, 0, 0, 0)
        box.addWidget(heading("What to record"))
        self.what: dict[str, QRadioButton] = {}
        if offer.frags:
            listed = "The frag listed" if offer.frags == 1 else f"The {offer.frags:,} frags listed"
            across = f", in {offer.demos:,} demos" if offer.demos > 1 else ""
            self.what["frags"] = QRadioButton(f"{listed}{across}, {about(offer.frags_length)}")
            box.addWidget(self.what["frags"])
        whole = "All of the demo" if offer.demos == 1 else f"All of the {offer.demos:,} demos"
        self.what["everything"] = QRadioButton(f"{whole}, {about(offer.whole_length)}")
        box.addWidget(self.what["everything"])
        self.start, self.end = QLineEdit("0:00", maximumWidth=70), QLineEdit("0:30", maximumWidth=70)
        self.join = QCheckBox("One video for all", checked=choices.join)
        if offer.demos == 1:
            self.what["range"] = QRadioButton("From")
            box.addLayout(row(self.what["range"], self.start, QLabel("to"), self.end, None))
            for edit in (self.start, self.end):
                edit.textEdited.connect(lambda: self.what["range"].setChecked(True))
        else:
            box.addWidget(self.join)
        self.what.get(choices.what, next(iter(self.what.values()))).setChecked(True)
        box.addSpacing(12)
        self.numbers = QCheckBox("Number the clips", checked=choices.numbers, toolTip=(
            "A number on each clip of the video, and next to it the list of the clips with their frags, a .csv of the "
            "same name"))
        self.split = QCheckBox("Split into parts of", checked=choices.split, toolTip=(
            "A longer video is recorded in parts, \"<name> part 1.mp4\" and on, cut between clips; a clip longer than "
            "a part is cut in it. Less than half a part left at the end goes in the last part"))
        self.minutes = QSpinBox(minimum=1, maximum=999, suffix=" min", value=choices.split_minutes)
        self.minutes.setEnabled(choices.split)
        self.split.toggled.connect(self.minutes.setEnabled)
        box.addWidget(self.numbers)
        box.addLayout(row(self.split, self.minutes, None))
        box.addStretch(1)
        return page

    def _look(self) -> QWidget:
        look, skins = self._settings.look, player_skins(self._settings.game)

        def skin(axis: bool, chosen: str):
            """One not in the game files any more stays there, to change it."""
            names = team_skins(skins, axis)
            return choice({"": "As in the demo"} | {name: name for name in [*names, chosen] if name}, chosen)
        self.recorder_camera = choice(RECORDER_CAMERAS, look.recorder_camera)
        self.followed_camera = choice(FOLLOWED_CAMERAS, look.followed_camera)
        self.unshown_camera = choice(UNSHOWN_CAMERAS, look.unshown_camera)
        self.unshown_camera.setToolTip("For Unspecced frags. Their eyes are made from their gun and body, and when a "
                                       "sniper had the scope on, from their shots")
        self.allies_skin, self.axis_skin = skin(False, look.allies_skin), skin(True, look.axis_skin)
        self.viewmodel = Switch(VIEWMODELS, look.viewmodel, VIEWMODEL_TIPS)
        self.force_models = QCheckBox("Force models (airborne, winter German)", checked=look.force_models,
                                      toolTip="Everyone as an airborne soldier or a winter German, whatever they wore")
        page = QWidget()
        form = QFormLayout(page)
        form.setContentsMargins(0, 0, 0, 0)
        form.setFieldGrowthPolicy(QFormLayout.FieldGrowthPolicy.AllNonFixedFieldsGrow)
        form.addRow(heading("How it looks"))
        form.addRow("Recorder's camera", self.recorder_camera)
        form.addRow("Followed player's camera", self.followed_camera)
        form.addRow("Unspecced player's camera", self.unshown_camera)
        form.addRow("Their skin as Allies", self.allies_skin)
        form.addRow("Their skin as Axis", self.axis_skin)
        form.addRow("Weapon view", self.viewmodel)
        form.addRow(self.force_models)
        return page

    def _accept_live(self) -> None:
        self.live = True
        self.record_now = False
        self.accept()

    def _accept_record(self) -> None:
        self.live = False
        self.record_now = True
        self.accept()

    def _accept_reload_filters(self) -> None:
        self.live = False
        self.record_now = False
        self.reload_filters = True
        self.accept()

    def accept(self) -> None:
        if self.reload_filters:
            super().accept()
            return
        settings = self._settings
        if not self._job:
            what = next(key for key, button in self.what.items() if button.isChecked())
            if what == "range":
                start, end = parse_clock(self.start.text()), parse_clock(self.end.text())
                if start is None or end is None or end <= start:
                    self.live = False
                    QMessageBox.warning(self, "Record a video", "The start and end times aren't right.")
                    return
                self.span = (start, end)
            settings.record = replace(
                settings.record, what=what, numbers=self.numbers.isChecked(), split=self.split.isChecked(),
                split_minutes=self.minutes.value(), pattern=self.pattern.text(), folder=self.folder.path(),
                join=self.join.isChecked())
        else:
            if not self.selected_clips():
                self.live = False
                self.record_now = False
                QMessageBox.warning(self, "Edit video", "Pick at least one clip to keep.")
                return
            settings.record = replace(
                settings.record, numbers=self.numbers.isChecked(), pattern=self.pattern.text(),
                folder=self.folder.path())
        settings.look = replace(
            settings.look, recorder_camera=self.recorder_camera.currentData(),
            followed_camera=self.followed_camera.currentData(), unshown_camera=self.unshown_camera.currentData(),
            allies_skin=self.allies_skin.currentData(), axis_skin=self.axis_skin.currentData(),
            viewmodel=self.viewmodel.current(), force_models=self.force_models.isChecked())
        super().accept()
