"""The videos panel, under the demos."""

import os
from collections import Counter

from PySide6.QtCore import Qt, QUrl, Signal
from PySide6.QtGui import QColor, QDesktopServices
from PySide6.QtWidgets import (
    QAbstractItemView, QHeaderView, QLabel, QMenu, QPushButton, QStyle, QToolButton, QTreeWidget, QTreeWidgetItem,
    QVBoxLayout, QWidget,
)

from .jobs import Job, Status
from .settings import Settings
from .text import count
from .videos import HELD, Videos
from .widgets import RED, faint, heading, icon, on_click, row


def status_text(job: Job) -> str:
    left_out = f", {count(len(job.left_out), 'clip')} left out" if job.left_out else ""
    match job.status:
        case Status.FAILED:
            return f"Failed: {job.error.splitlines()[0]}"
        case Status.DONE:
            return f"Done{left_out}" + (f", {job.error}" if job.error else "")
        case Status.PAUSED if job.done:
            return f"Paused after clip {job.done} of {len(job.clips)}"
        case Status.RECORDING:
            return "Recording…"
    return job.status.capitalize()


def status_tip(job: Job) -> str:
    return "\n".join([*([job.error] if job.error else []), *(clip.skipped for clip in job.left_out)])


class QueueView(QWidget):
    live_wanted = Signal(list)

    def __init__(self, videos: Videos, settings: Settings):
        super().__init__()
        self._videos, self._settings = videos, settings
        self._items: dict[Job, QTreeWidgetItem] = {}
        self.list = QTreeWidget(rootIsDecorated=False, alternatingRowColors=True)
        self.list.setHeaderLabels(["Video", "What", "Status"])
        self.list.header().setSectionResizeMode(QHeaderView.ResizeMode.ResizeToContents)
        self.list.setSelectionMode(QAbstractItemView.SelectionMode.ExtendedSelection)
        self.list.itemActivated.connect(lambda item: self._open(item.data(0, Qt.ItemDataRole.UserRole)))
        self.list.itemSelectionChanged.connect(self._show_hold)
        self._summary = faint(QLabel())

        pixmaps = QStyle.StandardPixmap
        self.hold = on_click(QPushButton(), self._hold)
        up = on_click(QToolButton(), lambda: videos.move(self.picked(), -1), "Records the videos selected sooner")
        up.setIcon(icon("go-up", pixmaps.SP_ArrowUp))
        down = on_click(QToolButton(), lambda: videos.move(self.picked(), 1), "Records the videos selected later")
        down.setIcon(icon("go-down", pixmaps.SP_ArrowDown))
        cancel = on_click(QPushButton(icon("dialog-cancel", pixmaps.SP_DialogCancelButton), "Cancel"),
                          lambda: videos.cancel(self.picked()),
                          "Gives up the videos selected, and deletes what's recorded of them")
        folder = on_click(QPushButton(icon("folder-open", pixmaps.SP_DirOpenIcon), "Open folder"), self._open_folder)
        more = QToolButton(text="More", popupMode=QToolButton.ToolButtonPopupMode.InstantPopup)
        menu = QMenu(more)
        menu.setToolTipsVisible(True)
        menu.addAction("Record again", lambda: videos.record_again(self.picked())).setToolTip(
            "Records those selected that are done once more, with the game as it is now, into new videos")
        menu.addAction("Play live", self._play_live).setToolTip(
            "Plays the videos selected in the game, as they would be recorded")
        menu.addAction("Remove finished", videos.remove_finished)
        more.setMenu(menu)

        box = QVBoxLayout(self)
        box.setContentsMargins(0, 6, 0, 0)
        box.addLayout(row(heading("Videos"), 6, self._summary, None, self.hold, up, down, cancel, 10, folder, more))
        box.addWidget(self.list, 1)
        videos.changed.connect(self._show)
        videos.progress.connect(lambda job, text: job in self._items and self._items[job].setText(2, text))
        self._show()

    def picked(self) -> list[Job]:
        return [job for job in self._videos.jobs if job in self._items and self._items[job].isSelected()]

    def _show(self) -> None:
        picked, jobs = self.picked(), self._videos.jobs
        progress = {job: item.text(2) for job, item in self._items.items()}
        place = self.list.verticalScrollBar().value()
        self._items = {}
        self.list.clear()
        for job in jobs:
            was = progress.get(job, "")
            text = was if job.status == Status.RECORDING and was.startswith(("Recording", "Joining")) else status_text(job)
            item = self._items[job] = QTreeWidgetItem([os.path.basename(job.video or job.output), job.label, text])
            item.setData(0, Qt.ItemDataRole.UserRole, job)
            item.setToolTip(0, job.video or job.output)
            item.setToolTip(2, status_tip(job))
            if job.status == Status.FAILED:
                item.setForeground(2, QColor(RED))
        self.list.addTopLevelItems(list(self._items.values()))
        for job in picked:
            if job in self._items:
                self._items[job].setSelected(True)
        self.list.verticalScrollBar().setValue(place)
        counts = Counter(job.status for job in jobs)
        order = (Status.RECORDING, Status.WAITING, Status.PAUSED, Status.FAILED, Status.CANCELED, Status.DONE)
        self._summary.setText(", ".join(f"{counts[status]} {status}" for status in order if counts[status]))
        self._show_hold()

    def _resumes(self) -> bool:
        """Whether the button resumes the videos selected, as none waits or records."""
        statuses = {job.status for job in self.picked()}
        return bool(statuses & set(HELD)) and not statuses & {Status.WAITING, Status.RECORDING}

    def _show_hold(self) -> None:
        resumes, pixmaps = self._resumes(), QStyle.StandardPixmap
        self.hold.setText("Resume" if resumes else "Pause")
        self.hold.setIcon(icon("media-playback-start", pixmaps.SP_MediaPlay) if resumes else
                          icon("media-playback-pause", pixmaps.SP_MediaPause))
        self.hold.setToolTip("Records the videos selected in their turn, going on with what's recorded of them"
                             if resumes else "Holds the videos selected; the one recording keeps what's recorded")
        self.hold.setEnabled(resumes or any(job.status in (Status.WAITING, Status.RECORDING) for job in self.picked()))

    def _hold(self) -> None:
        (self._videos.resume if self._resumes() else self._videos.pause)(self.picked())

    def _play_live(self) -> None:
        if self.picked():
            self.live_wanted.emit(self.picked())

    def _open(self, job: Job) -> None:
        """The video, or what it'll be, live."""
        if job.status == Status.DONE and os.path.isfile(job.video):
            QDesktopServices.openUrl(QUrl.fromLocalFile(job.video))
        else:
            self.live_wanted.emit([job])

    def _open_folder(self) -> None:
        picked = self.picked()
        QDesktopServices.openUrl(QUrl.fromLocalFile(
            os.path.dirname(picked[0].output) if picked else self._settings.record.folder))
