"""Records one job: its clips, demo after demo in one game, then joins the parts."""

import os
import sys
import tempfile
import time

from PySide6.QtCore import QElapsedTimer, QObject, QProcess, QTimer, Signal

from .game import Game, State, look_cvars, video_cvars
from .jobs import Job, Part, Status, free_path, write_clip_list
from .runtime import clean_process_env, is_frozen
from .text import about, count, demo_name

PARTS_LIST = "parts.txt"
JOINED = "joined.mp4"
SNAPSHOT = 50  # msec between two: a clip ends up to one early


class Recorder(QObject):
    """A clip that fails is tried again once by itself, then left out. finished comes
    once, with the job's status set; what's recorded is only deleted once the video
    is in its place, or the job canceled."""

    progress = Signal(str)
    kept = Signal()  # there's more in the job's parts
    finished = Signal()

    STALL = 120_000  # msec without anything new before a game is taken for hung
    CUT_WAIT = 15_000  # msec given to end a part when pausing
    LEFT_OUT = 3  # clips in a row that stop the video

    def __init__(self, job: Job, exe: str, files: str, parent: QObject | None = None):
        super().__init__(parent)
        self.job = job
        self._exe, self._files = exe, files
        self._game: Game | None = None
        self._joiner: QProcess | None = None
        self._joined_seconds = 0.0
        self._ending: Status | None = None
        self._error = ""
        self._end = 0  # of the clips being recorded, from job.done
        self._clip = 0  # the one being recorded
        self._alone = {i for i, clip in enumerate(job.clips) if clip.skipped}  # clips to record by themselves
        self._failed_once = set(self._alone)
        self._left_out = 0  # clips in a row
        self._recorded_before = 0  # msec, by an earlier recorder
        self._elapsed = QElapsedTimer()
        self._watchdog = QTimer(self, singleShot=True, interval=self.STALL, timeout=self._hung)

    def start(self) -> None:
        job = self.job
        job.status, job.error = Status.RECORDING, ""
        folder = os.path.dirname(job.output)
        try:
            if not job.folder or not job.parts_kept():
                job.discard()
                os.makedirs(folder, exist_ok=True)
                # next to the video, for it to only be moved
                job.folder = tempfile.mkdtemp(prefix=".mohreplay-", dir=folder)
        except OSError as error:
            self._finish(Status.FAILED, f"Can't write in {folder}: {error.strerror}")
            return
        self._recorded_before = self._recorded()
        self._elapsed.start()
        self._next()

    def pause(self) -> None:
        """Keeps all that's recorded, up to the frame, to go on from there."""
        if self._ending:
            return
        if self._game and self._game.state.recording:
            self._ending = Status.PAUSED
            self._game.cut()
            self._watchdog.start(self.CUT_WAIT)
        else:
            self._finish(Status.PAUSED)

    def cancel(self) -> None:
        self._finish(Status.CANCELED)

    def _finish(self, status: Status, error: str = "") -> None:
        """Once the game and FFmpeg are gone."""
        self._ending, self._error = status, error
        self._watchdog.stop()
        if self._game:
            self._game.stop()
        elif self._joiner:
            self._joiner.kill()
        else:
            if status in (Status.DONE, Status.CANCELED) or not self.job.parts:
                self.job.discard()
            self.job.status, self.job.error = status, error
            self.finished.emit()

    def _next(self) -> None:
        """Records the next clips of a demo, or joins the parts after the last."""
        job = self.job
        if job.done == len(job.clips):
            if self._game:
                self._game.stop()
            else:
                self._join()
            return
        demo = job.clips[job.done].demo
        self._clip = job.done
        self._end = job.done + 1
        while (self._end < len(job.clips) and job.clips[self._end].demo == demo
               and not {self._end - 1, self._end} & self._alone):
            self._end += 1
        if not self._game:
            self._start_game()
        job.tries += 1
        self._game.play(demo, [clip.line(job.look, job.resume_at) for clip in job.clips[job.done:self._end]],
                        self._part())
        self._watchdog.start(self.STALL)

    def _start_game(self) -> None:
        cvars = look_cvars(self.job.look, self.job.encoding.blur) | video_cvars(self.job.encoding)
        self._game = Game(self._exe, self._files, cvars, self.job.folder, self)
        self._game.advanced.connect(self._advanced)
        self._game.over.connect(self._over)
        self._game.failed.connect(self._failed)
        self._game.exited.connect(self._exited)
        self._game.start()
        self.progress.emit("Starting the game…")

    def _part(self) -> str:
        return f"part{self.job.tries}"

    def _file(self) -> str:
        return os.path.join(self.job.folder, self._part() + ".mp4")

    def _advanced(self, state: State) -> None:
        if self._ending:
            return
        self._watchdog.start(self.STALL)
        self._reach(state)
        self.progress.emit(self._how_far(self._recorded() + state.frames * 1000 // self.job.encoding.fps))

    def _reach(self, state: State) -> None:
        self._clip = min(max(self._clip, self.job.done + state.clip - 1), self._end - 1)

    def _over(self, state: State) -> None:
        """A part is made: all the clips asked for, or up to where it was paused."""
        job = self.job
        if not os.path.isfile(self._file()) or not os.path.getsize(self._file()):
            self._clip_failed("FFmpeg didn't write the video")
            return
        job.parts.append(Part(os.path.basename(self._file()), state.frames))
        done, resume_at = self._end, 0
        if self._ending and not state.over:
            self._reach(state)
            clip = job.clips[self._clip]
            if state.time + SNAPSHOT < clip.end:
                done, resume_at = self._clip, max(state.time, clip.start)
            else:
                done = self._clip + 1
        for clip in job.clips[job.done:done]:
            clip.skipped = ""
        job.done, job.resume_at = done, resume_at
        self._left_out = 0
        self.kept.emit()
        if self._ending:
            self._finish(self._ending)
        else:
            self._next()

    def _failed(self, why: str) -> None:
        self._reach(self._game.state)
        self._clip_failed(why)

    def _clip_failed(self, why: str) -> None:
        job, clip = self.job, self._clip
        if os.path.isfile(self._file()):
            os.remove(self._file())
        if self._ending:
            self._finish(self._ending)
            return
        if clip not in self._failed_once or clip > job.done:
            self._failed_once.add(clip)
            self._alone.add(clip)
            self._next()
            return
        why = f"{demo_name(job.clips[clip].demo)}: {why}"
        self._left_out += not job.clips[clip].skipped  # those left out before the video was resumed don't stop it
        job.clips[clip].skipped = why
        job.done, job.resume_at = clip + 1, 0
        if self._left_out == self.LEFT_OUT:
            job.done = clip + 1 - self._left_out
            self._finish(Status.FAILED, f"{self._left_out} clips in a row weren't recorded. {why}")
        elif job.done == len(job.clips) and not job.parts:
            job.done = 0
            self._finish(Status.FAILED, why)
        else:
            self.kept.emit()
            self._next()

    def _hung(self) -> None:
        """Unless FFmpeg still writes: the game waits for it at the end of a long video."""
        self._watchdog.start()
        written = max((os.stat(file).st_mtime for file in os.scandir(self.job.folder)), default=0)
        if time.time() - written > self._watchdog.interval() / 1000:
            self._game.kill("The game stopped responding")

    def _exited(self, why: str) -> None:
        game, self._game = self._game, None
        game.deleteLater()
        self._watchdog.stop()
        if self._ending:
            self._finish(self._ending, self._error)
        elif self.job.done == len(self.job.clips):
            self._join()
        elif game.answered:
            self._clip_failed(why)
        else:
            self._finish(Status.FAILED, why)

    def _recorded(self) -> int:
        """msec of the video in the parts kept."""
        job = self.job
        whole = sum(clip.length for clip in job.clips[:job.done] if not clip.skipped)
        return whole + (job.resume_at - job.clips[job.done].start if job.resume_at else 0)

    def _how_far(self, recorded: int) -> str:
        job = self.job
        total = sum(clip.length for i, clip in enumerate(job.clips) if i >= job.done or not clip.skipped)
        share = min(0.99, recorded / max(1, total))
        now = recorded - self._recorded_before
        left = f", {about(self._elapsed.elapsed() * (total - recorded) / now)} left" if now > total / 100 else ""
        return f"Recording {int(share * 100)}%{left}"

    def _join(self) -> None:
        """One video of the parts, without encoding them again."""
        job = self.job
        try:
            with open(os.path.join(job.folder, PARTS_LIST), "w", encoding="ascii") as file:
                file.writelines(f"file '{part.file}'\n" for part in job.parts)
        except OSError as error:
            self._finish(Status.FAILED, f"Can't write in {job.folder}: {error.strerror}")
            return
        self._joiner = QProcess(self)
        if is_frozen() and sys.platform != "win32":
            self._joiner.setProcessEnvironment(clean_process_env())
        self._joiner.setWorkingDirectory(job.folder)
        self._joiner.readyReadStandardOutput.connect(self._show_joining)
        self._joiner.finished.connect(self._joined)
        self._joiner.errorOccurred.connect(self._joiner_error)
        self._joiner.start(job.encoding.ffmpeg, [
            "-nostdin", "-loglevel", "error", "-nostats", "-progress", "pipe:1", "-y", "-f", "concat",
            "-i", PARTS_LIST, "-c", "copy", "-movflags", "+faststart", JOINED])
        self._show_joining()

    def _show_joining(self) -> None:
        for line in bytes(self._joiner.readAllStandardOutput()).decode().splitlines():
            name, _, value = line.partition("=")
            if name == "out_time_us" and value.isdigit():
                self._joined_seconds = int(value) / 1e6
        share = min(0.99, self._joined_seconds / max(1, self._seconds()))
        self.progress.emit(f"Joining {count(len(self.job.parts), 'part')}: {int(share * 100)}%")

    def _seconds(self) -> float:
        """How long the parts are, together."""
        return sum(part.frames for part in self.job.parts) / self.job.encoding.fps

    def _joiner_error(self, error: QProcess.ProcessError) -> None:
        if error == QProcess.ProcessError.FailedToStart:
            why = f"couldn't start {self._joiner.program()}: {self._joiner.errorString()}"
            self._joiner = None
            self._join_failed(why)

    def _joined(self, code: int) -> None:
        self._show_joining()
        said = bytes(self._joiner.readAllStandardError()).decode("utf-8", "replace").strip()[-1500:]
        self._joiner = None
        if self._ending:
            self._finish(self._ending)
        elif code or self._joined_seconds < self._seconds() - 2:  # it calls stopping at a part it can't read a success
            self._join_failed(f"FFmpeg only joined {self._joined_seconds:.0f} of {self._seconds():.0f} seconds\n{said}")
        else:
            self._deliver()

    def _join_failed(self, why: str) -> None:
        self._finish(Status.FAILED, f"The clips are recorded, but {why}\n"
                                    f"Resume tries again. They're in {self.job.folder}")

    def _deliver(self) -> None:
        job = self.job
        try:
            video = free_path(job.output)
            os.rename(os.path.join(job.folder, JOINED), video)
        except OSError as error:
            self._join_failed(f"the video couldn't be moved to {job.output}: {error.strerror}")
            return
        job.video = video
        try:
            if job.clips[0].number:
                write_clip_list(job)
            self._finish(Status.DONE)
        except OSError as error:
            self._finish(Status.DONE, f"without the list of its clips: {error.strerror}")
