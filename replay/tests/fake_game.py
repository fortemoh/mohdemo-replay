#!/usr/bin/env python3
"""Stands in for the game (docs/replay-design.md), without its files: demos are JSON
files with their duration and maybe how playing them goes wrong:

    "fails": "load" (its map is missing), "crash", "hang" or "ffmpeg"
    "at":    the demo's time it goes wrong at, 0 by default
    "times": how many times it does, always by default

A video is a JSON file with the frames it would have: {"frames", "played": [[demo,
from, to, view, client, number]]}. FAKE_GAME in the environment is "deaf" for one that
ignores quit and SIGTERM, "broken" for one that quits at once, and "still" for one
that never gets past 3 s of a video. Commands go to $FAKE_LOG, if set.
"""

import json
import os
import select
import signal
import sys

STEP = 500  # msec of a demo played at a time


class Game:
    def __init__(self, arguments: list[str]):
        self.cvars = {name: value for sets, name, value in zip(arguments, arguments[1:], arguments[2:])
                      if sets == "+set"}
        self.main = os.path.join(self.cvars["fs_homepath"], "main")
        self.binds = []
        with open(os.path.join(self.main, "autoexec.cfg"), encoding="latin-1") as file:
            for line in file:
                command, _, rest = line.strip().partition(" ")
                if command == "set":
                    name, _, value = rest.partition(" ")
                    self.cvars[name.lower()] = value.strip('"')
                elif command == "bind":
                    self.binds.append(line)
        self.mode = os.environ.get("FAKE_GAME", "")
        self.demo = {}
        self.clips, self.whole = None, False
        self.video, self.played = "", []
        self.state = {"ack": 0, "demo": "", "time": 0, "duration": 0, "paused": False, "seeking": False, "clip": 0,
                      "over": False, "recording": "", "frames": 0, "error": ""}
        self.told = None

    def tell(self) -> None:
        if self.state != self.told:
            self.told = dict(self.state)
            path = os.path.join(self.main, "demostate.json")
            with open(path + ".new", "w", encoding="utf-8") as file:
                json.dump(self.state, file)
            os.replace(path + ".new", path)

    def run(self) -> None:
        pipe_path = os.path.join(self.main, self.cvars["com_pipefile"])
        os.mkfifo(pipe_path)
        pipe = os.open(pipe_path, os.O_RDWR | os.O_NONBLOCK)
        rest = b""
        while True:
            playing = self.state["demo"] and not self.state["paused"]
            if select.select([pipe], [], [], 0.001 if playing else None)[0]:
                rest += os.read(pipe, 65536)
                *lines, rest = rest.split(b"\n")
                for line in lines:
                    self.command(line)
            if self.state["demo"] and not self.state["paused"]:
                self.play()
            self.tell()

    def command(self, line: bytes) -> None:
        if os.environ.get("FAKE_LOG"):
            with open(os.environ["FAKE_LOG"], "ab") as file:
                file.write(line + b"\n")
        name, *values = line.decode("ascii").split()
        if name == "quit" and self.mode != "deaf":
            self.end_video()
            self.save_config()
            sys.exit()
        action = getattr(self, "do_" + name, None)
        if action:
            action(*values)

    def do_demoack(self, number: str) -> None:
        self.state["ack"] = int(number)

    def do_demo(self, name: str) -> None:
        self.end_video()
        self.state |= {"demo": "", "time": 0, "clip": 0, "over": False, "paused": False, "error": ""}
        self.clips = None
        path = os.path.join(self.main, "demos", name + ".dm3")
        try:
            with open(path, encoding="utf-8") as file:
                self.demo = json.load(file) | {"path": os.path.realpath(path)}
        except OSError:
            self.state["error"] = f"couldn't open demos/{name}.dm3"
            return
        if self.goes_wrong("load"):
            self.state["error"] = "Couldn't load maps/dm/custom.bsp"
            return
        self.state |= {"demo": name, "time": 1, "duration": self.demo["duration"]}

    def do_democlips(self, name: str, everything: str = "") -> None:
        with open(os.path.join(self.main, name), encoding="ascii") as file:
            self.clips = [line.split() for line in file]
        self.whole = everything == "all"
        if not self.whole:
            self.go_to_clip(1)

    def do_democlip(self, way: str) -> None:
        self.go_to_clip(self.state["clip"] + (1 if way == "next" else -1))

    def go_to_clip(self, clip: int) -> None:
        if clip <= len(self.clips):
            self.state |= {"clip": clip, "time": int(self.clips[clip - 1][0]), "paused": False}
        else:
            self.state |= {"paused": True, "over": True}
            self.end_video()

    def do_demovideo(self, name: str) -> None:
        self.video, self.played = name, []
        self.state |= {"recording": f"videos/{name}.mp4", "frames": 0, "error": ""}
        if self.goes_wrong("ffmpeg"):
            self.end_video("Couldn't write the video: No space left on device")

    def do_demopause(self) -> None:
        self.state["paused"] = not self.state["paused"]

    def do_stopvideo(self) -> None:
        self.end_video()

    def end_video(self, error: str = "") -> None:
        if self.video:
            if not error:
                with open(os.path.join(self.main, "videos", self.video + ".mp4"), "w", encoding="utf-8") as file:
                    json.dump({"frames": self.state["frames"], "played": self.played}, file)
            self.video = ""
            self.state |= {"recording": "", "error": error}

    def goes_wrong(self, how: str) -> bool:
        """Whether it does now, one time less from then on."""
        if self.demo.get("fails") != how or self.state["time"] < self.demo.get("at", 0) and how != "load":
            return False
        tries = self.demo["path"] + "." + how
        done = os.path.getsize(tries) if os.path.exists(tries) else 0
        with open(tries, "a") as file:
            file.write("x")
        return done < self.demo.get("times", 1000)

    def play(self) -> None:
        state = self.state
        if self.clips is None or self.whole:
            state["time"] = min(state["time"] + STEP, state["duration"])
            return
        start, end, view, client, number = self.clips[state["clip"] - 1]
        to = min(state["time"] + STEP, int(end))
        if self.video:
            if self.mode == "still" and state["frames"] >= 3 * int(self.cvars["cl_videofps"]):
                return
            piece = [self.demo["path"], state["time"], to, view, int(client), int(number)]
            last = self.played[-1] if self.played else None
            if last and last[2] == piece[1] and last[3:] == piece[3:]:
                last[2] = to
            else:
                self.played.append(piece)
            state["frames"] += (to - state["time"]) * int(self.cvars["cl_videofps"]) // 1000
        state["time"] = to
        if self.goes_wrong("crash"):
            self.tell()
            self.end_video()
            os.kill(os.getpid(), signal.SIGKILL)
        if self.goes_wrong("hang"):
            self.tell()
            signal.pause()
        if to == int(end):
            self.go_to_clip(state["clip"] + 1)

    def save_config(self) -> None:
        """As the game does: all its settings, and the keys."""
        with open(os.path.join(self.main, "configs", "omconfig.cfg"), "a", encoding="latin-1") as file:
            file.write('seta sensitivity "3"\n')
            file.writelines(f'seta {name} "{value}"\n' for name, value in self.cvars.items() if "fs_" not in name)
            file.writelines(['bind F5 "screenshot"\n', *self.binds])


def main() -> None:
    mode = os.environ.get("FAKE_GAME")
    if mode == "broken":
        sys.exit(3)
    if mode == "deaf":
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
    Game(sys.argv[1:]).run()


if __name__ == "__main__":
    main()
