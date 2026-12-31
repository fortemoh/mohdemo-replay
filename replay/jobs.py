"""Videos to record: their clips, in parts, numbered and named."""

import csv
import os
import re
import shutil
from collections import deque
from dataclasses import dataclass, field, replace
from datetime import datetime
from enum import StrEnum

from .settings import Encoding, Look, RecordChoices
from .text import clock, demo_name

WEAPONS = {"sniper": "Sniper", "rifle": "Rifle", "smg": "SMG", "mg": "StG / BAR", "shotgun": "Shotgun",
           "pistol": "Pistol", "rocket": "Bazooka", "melee": "Melee", "other": "Other"}
CLIP_LIST = ["Clip", "Video", "Demo", "Time", "Fragger", "Victim", "Weapon"]


class Status(StrEnum):
    WAITING = "waiting"
    RECORDING = "recording"
    PAUSED = "paused"
    FAILED = "failed"
    CANCELED = "canceled"
    DONE = "done"


@dataclass
class Frag:
    time: int
    killer: str
    victim: str
    weapon: str


@dataclass
class Clip:
    """A stretch of a demo, in msec."""
    demo: str  # its path
    start: int
    end: int
    view: str = "recorded"
    client: int = -1  # the player to film when the demo doesn't show them
    frags: list[Frag] = field(default_factory=list)
    number: int = 0  # drawn on it, 0 for none
    continued: bool = False  # the rest of the last clip of the part before
    skipped: str = ""  # why it couldn't be recorded

    @property
    def length(self) -> int:
        return self.end - self.start

    def line(self, look: Look, start: int = 0) -> str:
        """Its line in the game's clip list, from start if it's past the clip's."""
        view = self.view if self.client < 0 else look.unshown_camera
        return f"{max(start, self.start)} {self.end} {view} {self.client} {self.number}"


@dataclass
class Part:
    """A file with some of the clips, made by one demovideo."""
    file: str
    frames: int


@dataclass(eq=False)
class Job:
    """A video. What's recorded of it is in parts, in folder, until it's finished."""
    label: str
    output: str
    clips: list[Clip]
    look: Look
    encoding: Encoding
    status: Status = Status.WAITING
    error: str = ""
    video: str = ""  # the file made: output, or numbered when there was one
    folder: str = ""
    parts: list[Part] = field(default_factory=list)
    tries: int = 0  # to record a part, for their names
    done: int = 0  # clips recorded, or left out
    resume_at: int = 0  # where the next clip goes on from, when it was paused in it
    demos_folder: str = ""  # the demos folder it was planned from
    filters: list[str] = field(default_factory=list)  # Filter.fields() it was planned with

    @property
    def left_out(self) -> list[Clip]:
        return [clip for clip in self.clips if clip.skipped]

    def parts_kept(self) -> bool:
        return all(os.path.isfile(os.path.join(self.folder, part.file)) for part in self.parts)

    def discard(self) -> None:
        """Deletes what's recorded in its folder, to start over."""
        if self.folder:
            shutil.rmtree(self.folder, ignore_errors=True)
        self.folder, self.parts, self.done, self.resume_at = "", [], 0, 0


def split(clips: list[Clip], most: int) -> list[list[Clip]]:
    """The clips in parts of most msec, cut between clips. One longer than a part
    is cut, and goes on in the next. Less than half a part left at the end stays in
    the part before."""
    parts, part, room = [], [], most
    todo, left = deque(clips), sum(clip.length for clip in clips)
    while todo:
        clip = todo.popleft()
        if left - room < most / 2:
            room = left
        if clip.length > room and part:
            parts.append(part)
            part, room = [], most
            todo.appendleft(clip)
            continue
        if clip.length > room:
            cut = clip.start + room
            todo.appendleft(replace(clip, start=cut, continued=True, frags=[f for f in clip.frags if f.time >= cut]))
            clip = replace(clip, end=cut, frags=[f for f in clip.frags if f.time < cut])
        part.append(clip)
        room -= clip.length
        left -= clip.length
    return parts + [part] if part else parts


def number(clips: list[Clip]) -> None:
    """Numbers clips from 1. One that goes on from the part before keeps its number."""
    last = 0
    for clip in clips:
        last += not clip.continued
        clip.number = last


def file_name(pattern: str, demo: str, start: int, player: str) -> str:
    """A video's name, without .mp4, from the pattern of the Record dialog."""
    values = {"demo": demo, "start": clock(start).replace(":", "-"), "player": player,
              "date": datetime.now().strftime("%Y-%m-%d %H-%M")}
    name = re.sub(r"\{(demo|start|player|date)\}", lambda match: values[match[1]], pattern)
    name = re.sub(r'[/\\:*?"<>|\x00-\x1f]', "", name).strip().lstrip(".").rstrip(". ")
    return name.encode()[:200].decode(errors="ignore") or "video"  # a file's name can't be over 255 bytes


def make_jobs(label: str, clips: list[Clip], choices: RecordChoices, look: Look, encoding: Encoding,
              demo: str, player: str = "", demos_folder: str = "", filters: list[str] | None = None) -> list[Job]:
    """The video of clips, or its parts. demo and player name it."""
    parts = split(clips, choices.split_minutes * 60000) if choices.split else [[replace(clip) for clip in clips]]
    if choices.numbers:
        number([clip for part in parts for clip in part])
    name = os.path.join(choices.folder, file_name(choices.pattern, demo, clips[0].start, player))
    kept_filters = list(filters or ())
    if len(parts) == 1:
        return [Job(label, name + ".mp4", parts[0], replace(look), replace(encoding),
                    demos_folder=demos_folder, filters=list(kept_filters))]
    return [Job(f"{label} (part {i} of {len(parts)})", f"{name} part {i}.mp4", part, replace(look), replace(encoding),
                demos_folder=demos_folder, filters=list(kept_filters))
            for i, part in enumerate(parts, 1)]


def free_path(path: str) -> str:
    """path, or "<name> (2).mp4" and on when there's a file there."""
    base, extension = os.path.splitext(path)
    taken, free = 1, path
    while os.path.exists(free):
        taken += 1
        free = f"{base} ({taken}){extension}"
    return free


def clip_rows(job: Job) -> list[list]:
    """A row for each frag of a video's clips, or for a clip without any."""
    clips = [clip for clip in job.clips if not clip.skipped]
    # a clip plays a little less than its length, up to its last snapshot
    pace = sum(part.frames for part in job.parts) * 1000 / job.encoding.fps / sum(clip.length for clip in clips)
    rows, at = [], 0
    for clip in clips:
        for frag in clip.frags or [Frag(clip.start, "", "", "")]:
            rows.append([clip.number, clock(at), demo_name(clip.demo), clock(frag.time), frag.killer, frag.victim,
                         WEAPONS.get(frag.weapon, "")])
        at += int(clip.length * pace)
    return rows


def write_clip_list(job: Job) -> None:
    """The numbered clips, in a .csv next to the video."""
    with open(os.path.splitext(job.video)[0] + ".csv", "w", newline="", encoding="utf-8") as file:
        writer = csv.writer(file)
        writer.writerow(CLIP_LIST)
        writer.writerows(clip_rows(job))
