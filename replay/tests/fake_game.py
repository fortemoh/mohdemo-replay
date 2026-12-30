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
import signal
import sys
import time

if sys.platform == "win32":
    import ctypes
    import threading
    from ctypes import wintypes

    _k32 = ctypes.WinDLL("kernel32", use_last_error=True)

    class _OVERLAPPED(ctypes.Structure):
        _fields_ = [
            ("Internal", ctypes.c_void_p),
            ("InternalHigh", ctypes.c_void_p),
            ("Offset", wintypes.DWORD),
            ("OffsetHigh", wintypes.DWORD),
            ("hEvent", wintypes.HANDLE),
        ]

    _k32.CreateEventW.argtypes = [ctypes.c_void_p, wintypes.BOOL, wintypes.BOOL, wintypes.LPCWSTR]
    _k32.CreateEventW.restype = wintypes.HANDLE
    _k32.ResetEvent.argtypes = [wintypes.HANDLE]
    _k32.ResetEvent.restype = wintypes.BOOL
    _k32.CreateNamedPipeW.argtypes = [
        wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD,
        wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p,
    ]
    _k32.CreateNamedPipeW.restype = wintypes.HANDLE
    _k32.ConnectNamedPipe.argtypes = [wintypes.HANDLE, ctypes.POINTER(_OVERLAPPED)]
    _k32.ConnectNamedPipe.restype = wintypes.BOOL
    _k32.GetOverlappedResult.argtypes = [wintypes.HANDLE, ctypes.POINTER(_OVERLAPPED),
                                         ctypes.POINTER(wintypes.DWORD), wintypes.BOOL]
    _k32.GetOverlappedResult.restype = wintypes.BOOL
    _k32.PeekNamedPipe.argtypes = [
        wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD,
        ctypes.POINTER(wintypes.DWORD), ctypes.POINTER(wintypes.DWORD), ctypes.POINTER(wintypes.DWORD),
    ]
    _k32.PeekNamedPipe.restype = wintypes.BOOL
    _k32.ReadFile.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD,
                              ctypes.POINTER(wintypes.DWORD), ctypes.POINTER(_OVERLAPPED)]
    _k32.ReadFile.restype = wintypes.BOOL
    _k32.DisconnectNamedPipe.argtypes = [wintypes.HANDLE]
    _k32.DisconnectNamedPipe.restype = wintypes.BOOL
    _k32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    _k32.WaitForSingleObject.restype = wintypes.DWORD
    _k32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    _k32.OpenProcess.restype = wintypes.HANDLE
    _k32.GetCurrentProcess.argtypes = []
    _k32.GetCurrentProcess.restype = wintypes.HANDLE
    _k32.TerminateProcess.argtypes = [wintypes.HANDLE, wintypes.UINT]
    _k32.TerminateProcess.restype = wintypes.BOOL
    _k32.CloseHandle.argtypes = [wintypes.HANDLE]
    _k32.CloseHandle.restype = wintypes.BOOL

    _INVALID_HANDLE = ctypes.c_void_p(-1).value
    _PIPE_ACCESS_INBOUND = 0x00000001
    _FILE_FLAG_OVERLAPPED = 0x40000000
    _ERROR_IO_PENDING = 997
    _ERROR_PIPE_CONNECTED = 535
    _ERROR_NO_DATA = 232
    _WAIT_OBJECT_0 = 0
    _INFINITE = 0xFFFFFFFF
    _SYNCHRONIZE = 0x00100000

    def _watch_parent() -> None:
        """Exits immediately if the wrapper cmd.exe is killed by QProcess.kill()."""
        handle = _k32.OpenProcess(_SYNCHRONIZE, False, os.getppid())
        if not handle:
            return

        def watch() -> None:
            _k32.WaitForSingleObject(handle, _INFINITE)
            os._exit(1)
        threading.Thread(target=watch, daemon=True).start()

    class _WinPipe:
        def __init__(self, name: str):
            self._event = _k32.CreateEventW(None, True, False, None)
            self._pipe = _k32.CreateNamedPipeW(
                rf"\\.\pipe\{name}", _PIPE_ACCESS_INBOUND | _FILE_FLAG_OVERLAPPED, 0, 1, 0, 65536, 0, None
            )
            if not self._pipe or self._pipe == _INVALID_HANDLE:
                raise OSError(f"CreateNamedPipeW failed: {ctypes.get_last_error()}")
            self._ov = _OVERLAPPED()
            self._connected = False
            self._connecting = False
            self._listen()

        def _listen(self) -> None:
            self._ov = _OVERLAPPED(hEvent=self._event)
            _k32.ResetEvent(self._event)
            self._connected = False
            self._connecting = False
            if _k32.ConnectNamedPipe(self._pipe, ctypes.byref(self._ov)):
                self._connected = True
            else:
                err = ctypes.get_last_error()
                if err == _ERROR_IO_PENDING:
                    self._connecting = True
                elif err in (_ERROR_PIPE_CONNECTED, _ERROR_NO_DATA):
                    self._connected = True

        def read(self, wait_ms: int) -> bytes:
            if self._connecting:
                if _k32.WaitForSingleObject(self._event, wait_ms) != _WAIT_OBJECT_0:
                    return b""
                self._connecting = False
                got = wintypes.DWORD(0)
                if _k32.GetOverlappedResult(self._pipe, ctypes.byref(self._ov), ctypes.byref(got), False):
                    self._connected = True
                elif ctypes.get_last_error() in (_ERROR_PIPE_CONNECTED, _ERROR_NO_DATA):
                    self._connected = True
                else:
                    _k32.DisconnectNamedPipe(self._pipe)
                    self._listen()
                    return b""
            if not self._connected:
                self._listen()
                return b""
            avail = wintypes.DWORD(0)
            if not _k32.PeekNamedPipe(self._pipe, None, 0, None, ctypes.byref(avail), None):
                _k32.DisconnectNamedPipe(self._pipe)
                self._listen()
                return b""
            if not avail.value:
                if wait_ms:
                    time.sleep(wait_ms / 1000.0)
                return b""
            buf = ctypes.create_string_buffer(min(avail.value, 65536))
            got = wintypes.DWORD(0)
            ov = _OVERLAPPED(hEvent=self._event)
            _k32.ResetEvent(self._event)
            if not _k32.ReadFile(self._pipe, buf, len(buf), ctypes.byref(got), ctypes.byref(ov)):
                if (ctypes.get_last_error() != _ERROR_IO_PENDING
                        or not _k32.GetOverlappedResult(self._pipe, ctypes.byref(ov), ctypes.byref(got), True)):
                    _k32.DisconnectNamedPipe(self._pipe)
                    self._listen()
                    return b""
            return buf.raw[:got.value]
else:
    import select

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
        self.state = {"ack": 0, "demo": "", "time": 0, "paused": False, "seeking": False, "clip": 0,
                      "over": False, "recording": "", "frames": 0, "error": ""}
        self.told = None

    def tell(self) -> None:
        if self.state != self.told:
            self.told = dict(self.state)
            path = os.path.join(self.main, "demostate.json")
            with open(path + ".new", "w", encoding="utf-8") as file:
                json.dump(self.state, file)
            for _ in range(20):
                try:
                    os.replace(path + ".new", path)
                    return
                except PermissionError:
                    time.sleep(0.002)
            os.replace(path + ".new", path)

    def run(self) -> None:
        rest = b""
        if sys.platform == "win32":
            pipe = _WinPipe(self.cvars["com_pipefile"])
            while True:
                playing = bool(self.state["demo"] and not self.state["paused"])
                chunk = pipe.read(1 if playing else 10)
                if chunk:
                    rest += chunk
                    *lines, rest = rest.split(b"\n")
                    for line in lines:
                        self.command(line.rstrip(b"\r"))
                if self.state["demo"] and not self.state["paused"]:
                    self.play()
                self.tell()
        else:
            pipe_path = os.path.join(self.main, self.cvars["com_pipefile"])
            os.mkfifo(pipe_path)
            pipe = os.open(pipe_path, os.O_RDWR | os.O_NONBLOCK)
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
                loaded = json.load(file)
                self.demo = loaded | {"path": loaded.get("source") or os.path.realpath(path)}
        except OSError:
            self.state["error"] = f"couldn't open demos/{name}.dm3"
            return
        if self.goes_wrong("load"):
            self.state["error"] = "Couldn't load maps/dm/custom.bsp"
            return
        self.state |= {"demo": name, "time": 1}

    def do_demoevents(self, name: str) -> None:
        with open(os.path.join(self.main, name), encoding="ascii") as file:
            if not file.read().endswith(f"end {self.demo['duration']}\n"):
                self.state["error"] = "What's in the demo couldn't be read"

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
            state["time"] = min(state["time"] + STEP, self.demo["duration"])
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
            if sys.platform == "win32":
                _k32.TerminateProcess(_k32.GetCurrentProcess(), 0xC0000005)
            os.kill(os.getpid(), signal.SIGKILL)
        if self.goes_wrong("hang"):
            self.tell()
            while True:
                time.sleep(60)
        if to == int(end):
            self.go_to_clip(state["clip"] + 1)

    def save_config(self) -> None:
        """As the game does: all its settings, and the keys."""
        with open(os.path.join(self.main, "configs", "omconfig.cfg"), "a", encoding="latin-1") as file:
            file.write('seta sensitivity "3"\n')
            file.writelines(f'seta {name} "{value}"\n' for name, value in self.cvars.items() if "fs_" not in name)
            file.writelines(['bind F5 "screenshot"\n', *self.binds])


def main() -> None:
    if sys.platform == "win32":
        _watch_parent()
    mode = os.environ.get("FAKE_GAME")
    if mode == "broken":
        sys.exit(3)
    if mode == "deaf" and hasattr(signal, "SIGTERM"):
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
    Game(sys.argv[1:]).run()


if __name__ == "__main__":
    main()
