"""The game window: a demo to watch, or videos played live."""

from dataclasses import dataclass
from itertools import groupby

from PySide6.QtCore import QObject, Signal

from .game import Game, look_cvars, window_cvars
from .jobs import Clip, Job
from .settings import Look, Settings
from .text import count, demo_name


@dataclass
class Play:
    demo: str
    clips: list[str]
    whole: bool


class Player(QObject):
    """One game at a time, kept from one demo to the next while they look the same."""

    told = Signal(str)
    ended = Signal()  # the game is gone, and no other starts

    def __init__(self, settings: Settings, parent: QObject | None = None):
        super().__init__(parent)
        self._settings = settings
        self._game: Game | None = None
        self._cvars: dict[str, str] = {}
        self._plays: list[Play] = []  # left to play
        self._live = 0  # clips played live, 0 when a demo is watched

    @property
    def running(self) -> bool:
        return self._game is not None

    def watch(self, demo: str, clips: list[Clip]) -> None:
        """All of a demo; the keys go to clips."""
        self._live = 0
        look = self._settings.look
        self._play([Play(demo, [clip.line(look) for clip in clips], True)], look, False)
        self.told.emit(f"Playing {demo_name(demo)}")

    def mark(self, clips: list[Clip]) -> None:
        """The clips the keys go to in the demo watched, if there's still one."""
        if self._game and not self._live:
            lines = [clip.line(self._settings.look) for clip in clips]
            if self._plays:
                self._plays[0].clips = lines
            else:
                self._game.mark(lines)

    def live(self, jobs: list[Job]) -> None:
        """Their clips as they'd be recorded, looking as the first of them."""
        first = jobs[0]
        clips = [clip for job in jobs for clip in job.clips]
        self._live = len(clips)
        self._play([Play(demo, [clip.line(first.look) for clip in group], False)
                    for demo, group in groupby(clips, lambda clip: clip.demo)], first.look, first.encoding.blur)
        self.told.emit(f"Playing {count(len(clips), 'clip')} live")

    def stop(self) -> None:
        self._plays = []
        if self._game:
            self._game.stop()

    def _play(self, plays: list[Play], look: Look, blur: bool) -> None:
        self._plays = plays
        self._cvars = look_cvars(look, blur) | window_cvars()
        if not self._game:
            self._start()
        elif self._game.cvars == self._cvars and not self._game.stopping:
            self._next()
        else:
            self._game.stop()

    def _start(self) -> None:
        self._game = Game(self._settings.exe, self._settings.game, self._cvars, parent=self)
        self._game.over.connect(self._next)
        self._game.failed.connect(self._failed)
        self._game.exited.connect(self._exited)
        self._game.start()
        self._next()

    def _next(self) -> None:
        if self._plays:
            play = self._plays.pop(0)
            self._game.play(play.demo, play.clips, whole=play.whole)
        elif self._live:
            self.told.emit(f"Played {count(self._live, 'clip')} live")

    def _failed(self, why: str) -> None:
        self.told.emit(f"Couldn't play it: {why}")
        self._next()

    def _exited(self, why: str) -> None:
        self._game.deleteLater()
        self._game = None
        if why:
            self.told.emit(why)
            self._plays = []
        if self._plays:
            self._start()
        else:
            self.ended.emit()
