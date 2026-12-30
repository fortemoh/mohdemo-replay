"""All about the videos of a Record: what, how it looks and where it goes."""

from collections.abc import Callable
from dataclasses import dataclass, replace

from PySide6.QtWidgets import (
    QCheckBox, QDialog, QDialogButtonBox, QFormLayout, QLabel, QLineEdit, QMessageBox, QPushButton, QRadioButton,
    QSpinBox, QVBoxLayout, QWidget,
)

from .gamefiles import player_skins, team_skins
from .jobs import Job
from .settings import FOLLOWED_CAMERAS, RECORDER_CAMERAS, UNSHOWN_CAMERAS, VIEWMODELS, Settings
from .text import about, count, parse_clock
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
        self.setMinimumWidth(780)
        self._settings = settings
        self._job = job
        self.live = False
        self.record_now = False
        self.span = (0, 0)  # the stretch of time chosen, when it's a range

        left = self._job_info(job) if job else self._what(offer)
        columns = row(left, 28, self._look())
        columns.setStretch(0, 1)
        columns.setStretch(2, 1)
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
        buttons.addButton(on_click(QPushButton("Play live"), self._accept_live,
                                   "Plays the video in the game, as it would be recorded, without recording it"),
                          QDialogButtonBox.ButtonRole.ActionRole)
        if job:
            self.save_button = buttons.addButton("Save", QDialogButtonBox.ButtonRole.AcceptRole)
            self.record_button = on_click(QPushButton("Save && Record"), self._accept_record,
                                          "Saves the changes and queues this video to record")
            buttons.addButton(self.record_button, QDialogButtonBox.ButtonRole.ActionRole)
            self.save_button.setDefault(True)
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
        """Read-only summary of an existing job's clips, plus clip numbering."""
        choices = self._settings.record
        page = QWidget()
        box = QVBoxLayout(page)
        box.setContentsMargins(0, 0, 0, 0)
        box.addWidget(heading("Video to edit"))
        box.addWidget(QLabel(job.label, wordWrap=True))
        frags = sum(len(clip.frags) for clip in job.clips)
        length = sum(clip.length for clip in job.clips)
        details = [count(len(job.clips), "clip")]
        if frags:
            details.append(count(frags, "frag"))
        details.append(about(length))
        box.addWidget(faint(QLabel(", ".join(details), wordWrap=True)))
        if job.parts:
            box.addWidget(faint(QLabel(
                "Changing cameras, video settings or clip numbers restarts from clip 1.", wordWrap=True)))
        box.addSpacing(12)
        self.numbers = QCheckBox("Number the clips", checked=choices.numbers, toolTip=(
            "A number on each clip of the video, and next to it the list of the clips with their frags, a .csv of the "
            "same name"))
        box.addWidget(self.numbers)
        box.addStretch(1)
        return page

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

    def accept(self) -> None:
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
            settings.record = replace(
                settings.record, numbers=self.numbers.isChecked(), pattern=self.pattern.text(),
                folder=self.folder.path())
        settings.look = replace(
            settings.look, recorder_camera=self.recorder_camera.currentData(),
            followed_camera=self.followed_camera.currentData(), unshown_camera=self.unshown_camera.currentData(),
            allies_skin=self.allies_skin.currentData(), axis_skin=self.axis_skin.currentData(),
            viewmodel=self.viewmodel.current(), force_models=self.force_models.isChecked())
        super().accept()
