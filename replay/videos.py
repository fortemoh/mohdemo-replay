"""The videos to record, one after the other, kept from one start to the next."""

import os
from collections.abc import Iterable
from dataclasses import replace

from PySide6.QtCore import QObject, Qt, Signal

from . import store
from .jobs import Clip, Job, Status, number
from .recorder import Recorder
from .settings import Encoding, Look, Settings, config_path

HELD = (Status.PAUSED, Status.FAILED, Status.CANCELED)


class Videos(QObject):
    changed = Signal()  # which there are, their order or their status
    progress = Signal(Job, str)
    told = Signal(str)
    ended = Signal()  # nothing records any more, once closed

    def __init__(self, settings: Settings, parent: QObject | None = None):
        super().__init__(parent)
        self.jobs: list[Job] = []
        self._settings = settings
        self._recorder: Recorder | None = None
        self._closed = False

    def load(self) -> None:
        """The videos kept: the one that was recording goes on."""
        path = config_path("queue.json")
        there = os.path.exists(path)
        self.jobs = store.read(list[Job], path, [])
        if there and not os.path.exists(path):
            self.told.emit(f"The videos kept couldn't be read: they're in {path}.bad")
        for job in self.jobs:
            if job.status == Status.RECORDING:
                job.status = Status.WAITING
        self.update()

    def add(self, jobs: Iterable[Job]) -> None:
        self.jobs += jobs
        self.update()

    def pause(self, jobs: Iterable[Job]) -> None:
        for job in jobs:
            if job.status == Status.WAITING:
                job.status = Status.PAUSED
            elif job.status == Status.RECORDING:
                self._recorder.pause()
        self.update()

    def resume(self, jobs: Iterable[Job]) -> None:
        for job in jobs:
            if job.status in HELD:
                job.status, job.error = Status.WAITING, ""
        self.update()

    def cancel(self, jobs: Iterable[Job]) -> None:
        for job in jobs:
            if job.status == Status.RECORDING:
                self._recorder.cancel()
            elif job.status != Status.DONE:
                job.discard()
                job.status, job.error = Status.CANCELED, ""
        self.update()

    def record_again(self, jobs: Iterable[Job]) -> None:
        """Those done, into a new video each."""
        for job in jobs:
            if job.status == Status.DONE:
                job.status, job.error = Status.WAITING, ""
                for clip in job.clips:
                    clip.skipped = ""
        self.update()

    def edit(self, job: Job, output: str, look: Look, encoding: Encoding, numbers: bool,
             record: bool = False, clips: list[Clip] | None = None) -> None:
        """Reloads and updates a non-recording job's clips, output, look, encoding, and clip numbering."""
        if job.status == Status.RECORDING or (clips is not None and not clips):
            return
        had_numbers = any(clip.number for clip in job.clips)
        clips_changed = False
        if clips is not None:
            def key(clip: Clip) -> tuple:
                return (clip.demo, clip.start, clip.end, clip.view, clip.client)
            clips_changed = [key(clip) for clip in clips] != [key(clip) for clip in job.clips]
        restart = (clips_changed or look != job.look or encoding != job.encoding or numbers != had_numbers
                   or job.status in (Status.DONE, Status.CANCELED, Status.FAILED))
        job.output, job.look, job.encoding = output, replace(look), replace(encoding)
        if clips_changed:
            job.clips = [replace(clip, frags=list(clip.frags), skipped="") for clip in clips]
        if numbers:
            number(job.clips)
        else:
            for clip in job.clips:
                clip.number = 0
        if restart:
            job.discard()
            job.video, job.error = "", ""
            for clip in job.clips:
                clip.skipped = ""
            if job.status in (Status.DONE, Status.CANCELED, Status.FAILED):
                job.status = Status.PAUSED
        if record:
            job.status, job.error = Status.WAITING, ""
        self.update()

    def move(self, jobs: Iterable[Job], step: int) -> None:
        """One place up (-1) or down (1)."""
        moving = set(jobs)
        places = range(len(self.jobs)) if step < 0 else range(len(self.jobs) - 1, -1, -1)
        for i in places:
            to = i + step
            if self.jobs[i] in moving and 0 <= to < len(self.jobs) and self.jobs[to] not in moving:
                self.jobs[i], self.jobs[to] = self.jobs[to], self.jobs[i]
        self.update()

    def remove_finished(self) -> None:
        """But a failed one with clips recorded, which can still be finished."""
        self.jobs = [job for job in self.jobs if job.status not in (Status.DONE, Status.CANCELED)
                     and not (job.status == Status.FAILED and not job.parts)]
        self.update()

    def close(self) -> None:
        """What's recorded is kept, to go on at the next start."""
        self._closed = True
        if self._recorder:
            self._recorder.pause()

    @property
    def running(self) -> bool:
        return self._recorder is not None

    def update(self) -> None:
        """Records the next one, if it can."""
        self._record_next()
        self._save()
        self.changed.emit()

    def _save(self) -> None:
        try:
            store.save(config_path("queue.json"), self.jobs)
        except OSError as error:
            self.told.emit(f"The videos to record can't be kept: {error}")

    def _record_next(self) -> None:
        job = next((job for job in self.jobs if job.status == Status.WAITING), None)
        if not job or self._recorder or self._closed or not self._settings.ready():
            return
        recorder = self._recorder = Recorder(job, self._settings.exe, self._settings.game, self)
        recorder.progress.connect(self._tell_progress)
        recorder.kept.connect(self._save)
        recorder.finished.connect(self._finished, Qt.ConnectionType.QueuedConnection)
        recorder.start()

    def _tell_progress(self, text: str) -> None:
        self.progress.emit(self._recorder.job, text)

    def _finished(self) -> None:
        recorder, self._recorder = self._recorder, None
        recorder.deleteLater()
        job = recorder.job
        if self._closed:
            if job.status == Status.PAUSED:
                job.status = Status.WAITING
            self._save()
            self.ended.emit()
            return
        if job.status == Status.DONE:
            self.told.emit(f"Recorded {job.video}")
        elif job.status == Status.FAILED:
            self.told.emit(f"Couldn't record {os.path.basename(job.output)}: {job.error.partition("\n")[0]}")
        self.update()
