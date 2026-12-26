"""What the tests share: a throwaway home, the fakes, and waiting on signals."""

import json
import os
import shutil
import tempfile
import unittest
from collections.abc import Callable

os.environ["QT_QPA_PLATFORM"] = "offscreen"

from PySide6.QtCore import QEventLoop, QTimer  # noqa: E402
from PySide6.QtWidgets import QApplication  # noqa: E402

from replay.game import Game  # noqa: E402
from replay.jobs import Clip, Job  # noqa: E402
from replay.settings import Encoding, Look, Settings, config_path  # noqa: E402

FAKES = os.path.dirname(os.path.abspath(__file__))
Game.POLL = 5

app = QApplication.instance() or QApplication(["test"])


class Case(unittest.TestCase):
    """Nothing here is the user's: their settings, cache, game and demos are all elsewhere."""

    def setUp(self):
        self.home = tempfile.mkdtemp(prefix="mohreplay-test-")
        self.addCleanup(shutil.rmtree, self.home, ignore_errors=True)
        self.log = self.path("commands.log")
        self.setenv(XDG_CONFIG_HOME=self.path("config"), XDG_CACHE_HOME=self.path("cache"), FAKE_LOG=self.log)
        tempfile.tempdir = self.path("tmp")
        self.addCleanup(setattr, tempfile, "tempdir", None)
        for folder in ("bin", "files/main", "demos", "tmp", "config", "cache"):
            os.makedirs(self.path(folder))
        for name, fake in (("mohreloaded", "fake_game.py"), ("mohdemo", "fake_tool.py"), ("ffmpeg", "fake_ffmpeg.py")):
            os.symlink(os.path.join(FAKES, fake), self.path("bin", name))
        self.settings = Settings(exe=self.path("bin", "mohreloaded"), game=self.path("files"), demos=self.path("demos"),
                                 encoding=Encoding(ffmpeg=self.path("bin", "ffmpeg")))
        self.settings.record.folder = self.path("videos")
        self.assertTrue(config_path("").startswith(self.home))

    def path(self, *parts: str) -> str:
        return os.path.join(self.home, *parts)

    def setenv(self, **values: str) -> None:
        for name, value in values.items():
            before = os.environ.get(name)
            os.environ[name] = value
            self.addCleanup(lambda name=name, before=before: os.environ.pop(name, None) if before is None else
                            os.environ.__setitem__(name, before))

    def demo(self, name: str | bytes, duration: int = 600_000, kills=(), **more) -> str:
        """Writes a demo for the fakes, returns its path. kills: (time, killer, victim, weapon, from)."""
        path = os.path.join(self.settings.demos, os.fsdecode(name) + ".dm3")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        demo = {"duration": duration, "recorder": "pstn", "levels": ["dm/mohdm2"], "rules": "default",
                "kills": [dict(zip(("time", "killer", "victim", "weapon", "from"), kill)) for kill in kills]}
        with open(path, "w", encoding="utf-8") as file:
            json.dump(demo | more, file)
        return path

    def job(self, *clips: Clip, name: str = "video") -> Job:
        return Job(name, self.path("videos", name + ".mp4"), list(clips), Look(), self.settings.encoding)

    def video(self, path: str) -> dict:
        """What the fake game put in it."""
        with open(path, encoding="utf-8") as file:
            return json.load(file)

    def commands(self) -> list[str]:
        """What the games were sent."""
        if not os.path.exists(self.log):
            return []
        with open(self.log, encoding="latin-1") as file:
            return file.read().splitlines()

    def wait(self, until: Callable[[], bool], *signals) -> None:
        """Runs the app until that's so, looking each time one of signals comes."""
        loop, late = QEventLoop(), []

        def look(*_):
            if until():
                loop.quit()
        for signal in signals:
            signal.connect(look)
        timer = QTimer(singleShot=True, interval=10_000)
        timer.timeout.connect(lambda: (late.append(True), loop.quit()))
        timer.start()
        if not until():
            loop.exec()
        timer.stop()
        for signal in signals:
            signal.disconnect(look)
        self.assertFalse(late, "waited for too long")
