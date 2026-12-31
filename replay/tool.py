"""The client of `mohdemo serve`, which knows the demos, the filters and the clips."""

import json
import os
import re
from collections.abc import Callable
from dataclasses import dataclass, field
from functools import partial

from PySide6.QtCore import QObject, QProcess, Signal

from . import store
from .jobs import Clip
from .runtime import configure_child_env
from .text import either

WEAPON_WORDS = {"sniper": "sniper", "rifle": "rifle", "smg": "SMG", "mg": "StG / BAR", "shotgun": "shotgun",
                "pistol": "pistol", "rocket": "bazooka", "melee": "melee", "other": "other weapons"}
SOURCE_WORDS = {"recorder": "the recorder", "followed": "specced", "unshown": "unspecced"}


@dataclass
class Filter:
    """The demos and frags chosen. The tool says what each means."""
    searches: list[str] = field(default_factory=list)
    recorders: list[str] = field(default_factory=list)
    rules: str = ""
    short: bool = False
    killers: list[str] = field(default_factory=list)
    victims: list[str] = field(default_factory=list)
    weapons: list[str] = field(default_factory=list)
    sources: list[str] = field(default_factory=list)
    great: bool = False
    objective: bool = False

    def fields(self) -> list[str]:
        """As the tool takes it."""
        several = {"search": self.searches, "recorder": self.recorders, "killer": self.killers,
                   "victim": self.victims, "weapon": self.weapons, "from": self.sources}
        pairs = [(key, value) for key, values in several.items() for value in values]
        pairs += [(key, value) for key, value in (("rules", self.rules), ("level", "obj/" if self.objective else ""),
                                                  ("great", "1" if self.great else ""),
                                                  ("short", "1" if self.short else "")) if value]
        return [f"{key}={value}" for key, value in pairs]

    @classmethod
    def from_fields(cls, fields: list[str]) -> "Filter":
        """The inverse of fields()."""
        chosen = cls()
        lists = {"search": chosen.searches, "recorder": chosen.recorders, "killer": chosen.killers,
                 "victim": chosen.victims, "weapon": chosen.weapons, "from": chosen.sources}
        for entry in fields:
            key, sep, value = entry.partition("=")
            if not sep:
                continue
            if key in lists:
                lists[key].append(value)
            elif key == "rules":
                chosen.rules = value
            elif key == "level" and value == "obj/":
                chosen.objective = True
            elif key == "great":
                chosen.great = value not in ("", "0", "false")
            elif key == "short":
                chosen.short = value not in ("", "0", "false")
        return chosen

    def words(self) -> str:
        """"frags by pstn or Phil of Bob with sniper"."""
        text = "frags"
        for word, names in (("by", self.killers), ("of", self.victims),
                            ("with", [WEAPON_WORDS[weapon] for weapon in self.weapons])):
            if names:
                text += f" {word} {either(names)}"
        text += " on obj maps" if self.objective else ""
        text += f" from {either((SOURCE_WORDS[source] for source in self.sources), 'and')}" if self.sources else ""
        return text + (", great ones" if self.great else "")


@dataclass
class Tally:
    """A player and their frags, or demos."""
    name: str
    count: int


@dataclass
class Demo:
    """A demo listed. Times are msec, but its date."""
    path: str  # in the folder opened
    date: int = 0  # seconds since 1970
    duration: int = 0
    recorder: str = ""
    levels: list[str] = field(default_factory=list)
    rules: str = ""
    server: str = ""
    frags: int = 0  # those the filter keeps
    length: int = 0  # of the clips that show them
    players: list[Tally] = field(default_factory=list)  # those the filter or the search found


@dataclass
class Listing:
    """The demos a filter keeps, and the players in them, the most frags first."""
    demos: list[Demo]
    fraggers: list[Tally]
    victims: list[Tally]
    recorders: list[Tally]


def _listing(answer: dict) -> Listing:
    def tallies(pairs) -> list[Tally]:
        return [Tally(name, count) for name, count in pairs]
    demos = [store.build(Demo, demo | {"players": [{"name": name, "count": count} for name, count in demo["players"]]})
             for demo in answer["demos"]]
    return Listing(demos, *(tallies(answer[key]) for key in ("fraggers", "victims", "recorders")))


class Tool(QObject):
    """The tool starts with the first request, and again after it quit."""

    indexed = Signal(int, int, list)  # how many demos of how many, [{"path", "error"}] for those that couldn't be
    failed = Signal(str)
    ended = Signal()  # once closed

    def __init__(self, parent: QObject | None = None):
        super().__init__(parent)
        self._program = self._folder = ""
        self._opened: Callable[[int], None] = lambda demos: None
        self._process = QProcess(self)
        self._process.readyReadStandardOutput.connect(self._read)
        self._process.finished.connect(self._quit)
        self._process.errorOccurred.connect(self._error)
        self._closed = False
        self._replies: dict[str, Callable[[dict], None]] = {}
        self._last_id = 0
        self._last_query = 0

    def open(self, program: str, folder: str, opened: Callable[[int], None]) -> None:
        """Lists and indexes the demos of folder. Opened again, it looks for what changed."""
        self._program, self._folder, self._opened = program, folder, opened
        if not self.running:
            self._start()
        elif self._process.program() == program:
            self._open()
        else:
            self._process.kill()  # the other starts once it's gone

    def query(self, chosen: Filter, listed: Callable[[Listing], None]) -> None:
        """Only the last query is answered."""
        self._last_query += 1
        this = self._last_query

        def reply(answer: dict) -> None:
            if this == self._last_query and "error" not in answer:
                listed(_listing(answer))
        self._request(reply, "query", *chosen.fields())

    def clips(self, demos: list[Demo], chosen: Filter, planned: Callable[[list[Clip]], None]) -> None:
        """The clips that show the frags chosen, demo after demo. One the tool can't
        plan has none, and failed says why."""
        folder = self._folder
        found: list[list[Clip]] = []

        def reply(demo: Demo, answer: dict) -> None:
            path = os.path.join(folder, demo.path)
            found.append([store.build(Clip, clip | {"demo": path}) for clip in answer.get("clips", [])])
            if len(found) == len(demos):
                planned([clip for clips in found for clip in clips])
        for demo in demos:
            self._request(partial(reply, demo), "clips", demo.path, *chosen.fields())

    def close(self) -> None:
        self._closed = True
        self._process.closeWriteChannel()  # it quits at the end of its input

    @property
    def running(self) -> bool:
        return self._process.state() != QProcess.ProcessState.NotRunning

    def _start(self) -> None:
        configure_child_env(self._process)
        self._process.start(self._program, ["serve"])
        if self.running:
            self._open()

    def _open(self) -> None:
        self._request(lambda answer: "error" in answer or self._opened(answer["demos"]), "open", self._folder)

    def _request(self, reply: Callable[[dict], None], request: str, *values: str) -> None:
        """reply gets the answer, or {"error"}, in the order of the requests."""
        if not self.running:
            self._start()
            if not self.running:
                reply({"error": f"The demo tool quit: {self._process.errorString()}"})
                return
        self._last_id += 1
        self._replies[str(self._last_id)] = reply
        line = "\t".join(re.sub(r"[\t\r\n]", " ", value) for value in (request, str(self._last_id), *values))
        # a path is the file system's bytes, whatever they are
        self._process.write(line.encode("utf-8", "surrogateescape") + b"\n")

    def _read(self) -> None:
        while self._process.canReadLine():
            answer = json.loads(bytes(self._process.readLine()).decode("utf-8", "surrogateescape"))
            if answer.get("event") == "indexed":
                self.indexed.emit(answer["done"], answer["total"], answer["failed"])
                continue
            if "error" in answer:
                self.failed.emit(answer["error"])
            self._replies.pop(str(answer["id"]))(answer)

    def _error(self, error: QProcess.ProcessError) -> None:
        if error == QProcess.ProcessError.FailedToStart:
            self._quit()

    def _quit(self) -> None:
        replies, self._replies = self._replies, {}
        if self._closed:
            self.ended.emit()
            return
        if self._process.program() != self._program:
            self._start()
            return
        said = bytes(self._process.readAllStandardError()).decode("utf-8", "replace").strip()
        error = f"The demo tool quit: {said.splitlines()[-1] if said else self._process.errorString()}"
        self.failed.emit(error)
        for reply in replies.values():
            reply({"error": error})
