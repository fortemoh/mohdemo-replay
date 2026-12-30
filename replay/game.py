"""A game process: its throwaway home folder, its commands and what it reports."""

import contextlib
import errno
import json
import os
import shutil
import sys
import tempfile
from collections.abc import Callable
from dataclasses import dataclass

if sys.platform == "win32":
    import _winapi

from PySide6.QtCore import QObject, QProcess, Qt, QTimer, Signal

from . import store
from .runtime import configure_child_env, tool_path
from .settings import VIEWMODEL_CVARS, Encoding, Look, config_path

PIPE = "replay_pipe"
CONFIG = os.path.join("configs", "omconfig.cfg")
# keys above 127 only: during a demo, the others run +buttons
BINDS = {"PAUSE": "demopause", "LEFTARROW": "demoskip -5", "RIGHTARROW": "demoskip 5",
         "UPARROW": "democlip next", "DOWNARROW": "democlip prev",
         "PGUP": "demoround next", "PGDN": "demoround prev"}


def _link_file(src: str, dst: str) -> None:
    """Places src at dst without requiring elevated privileges on Windows."""
    if sys.platform != "win32":
        os.symlink(src, dst)
        return
    try:
        os.link(src, dst)
    except OSError:
        try:
            os.symlink(src, dst)
        except OSError:
            shutil.copy2(src, dst)


def _link_dir(src: str, dst: str) -> None:
    """Links directory src at dst: symlink on Unix, NTFS junction on Windows."""
    if sys.platform == "win32":
        _winapi.CreateJunction(os.path.abspath(src), os.path.abspath(dst))
    else:
        os.symlink(src, dst)


def _unlink_dir(path: str) -> None:
    """Removes a directory link/junction without touching its target's files."""
    with contextlib.suppress(OSError):
        (os.rmdir if sys.platform == "win32" else os.unlink)(path)


def look_cvars(look: Look, blur: bool) -> dict[str, str]:
    """The game's settings for how demos look; blur is over all of a frame's time."""
    cvars = {"cg_fov": "80", "r_uselod": "0", "cg_drawviewmodel": VIEWMODEL_CVARS.get(look.viewmodel, "2"),
             "cg_forceModel": str(int(look.force_models)), "dm_playermodel": "allied_airborne",
             "dm_playergermanmodel": "german_winter_1",
             "cg_followedModel": look.allies_skin, "cg_followedGermanModel": look.axis_skin,
             "cl_demoRecorderView": "behind" if look.recorder_camera == "behind" else "recorded",
             "cl_demoFollowedView": look.followed_camera}
    if blur:
        cvars |= {"r_temporal": "1", "r_motionBlur": "1", "r_motionBlurShutter": "1", "r_motionBlurFps": "0",
                  "r_saturation": "1.1"}
    return cvars


def window_cvars(width: int = 1280, height: int = 720) -> dict[str, str]:
    return {"r_fullscreen": "0", "r_mode": "-1", "r_customwidth": str(width), "r_customheight": str(height),
            "r_swapInterval": "1", "com_maxfps": "0"}


def video_cvars(encoding: Encoding) -> dict[str, str]:
    return window_cvars(*encoding.render_size()) | {
        "r_swapInterval": "0", "s_initsound": str(int(encoding.sound)), "s_volume": "1",
        "cl_videoFps": str(encoding.fps), "cl_videoFFmpeg": encoding.ffmpeg, "cl_videoOptions": encoding.options(),
        "cl_videoSoundOptions": f"-c:a aac -b:a {encoding.bitrate}"}


@dataclass
class State:
    """demostate.json."""
    ack: int = 0
    demo: str = ""
    time: int = 0
    seeking: bool = False
    clip: int = 0  # the one playing, from 1
    over: bool = False  # the last clip has played
    recording: str = ""  # the video being made
    frames: int = 0  # of the video being made, or the last one
    error: str = ""


class Game(QObject):
    """Plays what play() is given, and tells how that goes: advanced, then over or
    failed. exited comes once, when the process is over."""

    advanced = Signal(State)
    over = Signal(State)
    failed = Signal(str)  # it couldn't play it, but goes on
    exited = Signal(str)  # why, "" when stopped

    POLL = 100  # msec
    QUIT_WAIT = 5000  # msec given to quit, then to SIGTERM

    def __init__(self, exe: str, files: str, cvars: dict[str, str], videos: str = "",
                 parent: QObject | None = None):
        """files: the folder with the game's. videos: the folder videos go to; with it,
        the game has no window, and doesn't keep the settings changed in it."""
        super().__init__(parent)
        self.cvars = cvars
        self.answered = False  # whether it ever took a command
        self.state = State()
        self._videos = videos
        self._outbox: list[bytes] = []
        self._ack = 0
        self._plays = 0
        self._demo = ""  # the name of the one played
        self._then: list[str] | None = None  # what to send once the demo is loaded
        self._ends: Callable[[State], bool] | None = None  # whether what plays is over
        self._why: str | None = None  # it was made to quit
        self._terminated = False
        self._home = tempfile.mkdtemp(prefix="mohreplay-")
        self._main = os.path.join(self._home, "main")
        self._pipe = os.path.basename(self._home) if sys.platform == "win32" else PIPE
        self._poller = QTimer(self, interval=self.POLL, timeout=self._poll)
        self._quitter = QTimer(self, interval=self.QUIT_WAIT, timeout=self._insist)
        self._process = QProcess(self)
        self._process.setStandardOutputFile(QProcess.nullDevice())
        self._process.setStandardErrorFile(QProcess.nullDevice())
        configure_child_env(self._process, **({"SDL_VIDEO_DRIVER": "offscreen"} if videos else {}))
        self._process.setWorkingDirectory(os.path.dirname(exe))
        self._process.finished.connect(self._finished)
        # queued: on Windows, one that can't start tells so before start() returns
        self._process.errorOccurred.connect(self._process_error, Qt.ConnectionType.QueuedConnection)
        self._reader = QProcess(self)  # reads the demo ahead
        self._exe, self._files = exe, files
        self._make_home()

    @property
    def stopping(self) -> bool:
        return self._why is not None

    def start(self) -> None:
        self._process.start(self._exe, ["+set", "fs_basepath", self._files, "+set", "fs_homepath", self._home])
        self._poller.start()

    def play(self, demo: str, clips: list[str], video: str = "", whole: bool = False) -> None:
        """Plays the clips of a demo, recorded in <video>.mp4 if given, or with whole all
        of the demo, the clips being where the keys go. The demo gets a name of its own, as
        a file's can be any bytes, and what's in a command can't."""
        self._plays += 1
        self._demo = f"d{self._plays}"
        linked = os.path.join(self._main, "demos", f"{self._demo}.dm3")
        _link_file(demo, linked)
        self._read(linked)
        self._then = [f"demoevents {self._demo}.events", self._clip_list(clips, whole),
                      *([f"demovideo {video}"] if video else [])]
        self._ends = ((lambda state: not state.recording) if video else
                      (lambda state: state.over and not whole))
        self._send(f"demo {self._demo}")

    def mark(self, clips: list[str]) -> None:
        """Changes where the keys go in the demo that plays whole."""
        if self._then:
            self._then[1] = self._clip_list(clips, True)
        elif self._ends:
            self._send(self._clip_list(clips, True))

    def cut(self) -> None:
        """Ends the video being recorded where it is; over tells where."""
        self._send("demopause", "stopvideo")

    def stop(self) -> None:
        """Asks it to quit, then makes it."""
        if not self.stopping:
            self._leave("")
            self._send("quit")

    def kill(self, why: str) -> None:
        self._leave(why)
        self._process.kill()

    def _leave(self, why: str) -> None:
        self._why, self._ends = why, None
        self._quitter.start()

    def _insist(self) -> None:
        if self._terminated:
            self._process.kill()
        else:
            self._terminated = True
            self._process.terminate()

    def _make_home(self) -> None:
        """With autoexec.cfg for the settings forced and the keys: the game runs it after
        the settings kept, and its command line only takes so many."""
        os.makedirs(os.path.join(self._main, "configs"))
        os.mkdir(os.path.join(self._main, "demos"))
        if self._videos:
            _link_dir(self._videos, os.path.join(self._main, "videos"))
        if os.path.isfile(config_path("omconfig.cfg")):
            shutil.copyfile(config_path("omconfig.cfg"), os.path.join(self._main, CONFIG))
        own = os.path.join(self._files, "main", "autoexec.cfg")
        if os.path.isfile(own):
            shutil.copyfile(own, os.path.join(self._main, "autoexec.cfg"))
        extra = {"com_pipefile": self._pipe}
        if self._videos and sys.platform == "win32":
            extra |= {"r_hidden": "1", "r_noborder": "1", "in_nograb": "1"}
        with open(os.path.join(self._main, "autoexec.cfg"), "a", encoding="utf-8") as file:
            file.write("\n")
            for name, value in (self.cvars | extra).items():
                file.write('set {} "{}"\n'.format(name, value.replace('"', "")))
            file.writelines(f'bind {key} "{command}"\n' for key, command in BINDS.items())

    def _read(self, demo: str) -> None:
        """Has the tool read the demo ahead while the game loads it, for the game to know what's to come."""
        self._reader.kill()
        self._reader = QProcess(self)
        configure_child_env(self._reader)
        self._reader.setStandardOutputFile(os.path.join(self._main, f"{self._demo}.events"))
        self._reader.start(tool_path(self._exe), ["events", demo])

    def _clip_list(self, clips: list[str], whole: bool) -> str:
        """The command that plays them."""
        with open(os.path.join(self._main, f"{self._demo}.clips"), "w", encoding="ascii") as file:
            file.writelines(clip + "\n" for clip in clips)
        return f"democlips {self._demo}.clips" + (" all" if whole else "")

    def _send(self, *commands: str) -> None:
        """What it reports counts from once it has run these."""
        self._ack += 1
        self._outbox.append("".join(command + "\n" for command in (*commands, f"demoack {self._ack}")).encode("ascii"))
        self._flush()

    def _flush(self) -> None:
        """Without ever waiting for the game, which opens its pipe when it's up."""
        if not self._outbox:
            return
        try:
            if sys.platform == "win32":
                pipe = os.open(rf"\\.\pipe\{self._pipe}", os.O_WRONLY | os.O_BINARY)
            else:
                pipe = os.open(os.path.join(self._main, self._pipe), os.O_WRONLY | os.O_NONBLOCK)
        except OSError:
            return
        try:
            while self._outbox:
                os.write(pipe, self._outbox[0])  # all of it or none, as it's shorter than PIPE_BUF
                del self._outbox[0]
                self.answered = True
        except OSError as error:
            if sys.platform != "win32" and error.errno not in (errno.EAGAIN, errno.EPIPE):
                raise
        finally:
            os.close(pipe)

    def _poll(self) -> None:
        self._flush()
        try:
            with open(os.path.join(self._main, "demostate.json"), encoding="utf-8", errors="replace") as file:
                state = store.build(State, json.load(file))
        except (OSError, json.JSONDecodeError):
            return
        if state == self.state and not self._then:
            return
        self.state = state
        if state.ack < self._ack or not self._ends:
            return
        if state.error:
            self._ends = None
            self.failed.emit(state.error)
        elif self._then:
            read = self._reader.state() == QProcess.ProcessState.NotRunning
            if read and state.demo == self._demo and state.time > 0 and not state.seeking:
                commands, self._then = self._then, None
                self._send(*commands)
        elif self._ends(state):
            self._ends = None
            self.over.emit(state)
        else:
            self.advanced.emit(state)

    def _process_error(self, error: QProcess.ProcessError) -> None:
        if error == QProcess.ProcessError.FailedToStart:
            self._gone(f"Couldn't start {self._exe}: {self._process.errorString()}")

    def _finished(self, code: int, status: QProcess.ExitStatus) -> None:
        crashed = status == QProcess.ExitStatus.CrashExit
        self._gone(self._why if self.stopping else "The game crashed" if crashed else
                   "The game quit" + (f" with exit code {code}" if code else ""))

    def _gone(self, why: str) -> None:
        self._poll()  # how far it got
        self._poller.stop()
        self._quitter.stop()
        self._ends = None
        if not self._videos:
            self._keep_config()
        self._reader.kill()
        self._reader.waitForFinished()  # or its file can't be deleted on Windows
        _unlink_dir(os.path.join(self._main, "videos"))
        shutil.rmtree(self._home, ignore_errors=True)
        self.exited.emit(why)

    def _keep_config(self) -> None:
        """The settings changed in the game, for the next one. Not those forced here, nor
        the keys, as they're set each time; and never in the game's own folder."""
        forced = {name.lower() for name in (*self.cvars, "com_pipefile")}

        def kept(line: str) -> bool:
            words = line.lower().split(None, 2)
            return not (len(words) > 1 and (words[0] == "bind" and words[1].upper() in BINDS
                                            or words[0] in ("set", "seta") and words[1] in forced))
        try:
            with open(os.path.join(self._main, CONFIG), encoding="latin-1", newline="") as file:
                text = "".join(line for line in file if kept(line))
            os.makedirs(os.path.dirname(config_path("omconfig.cfg")), exist_ok=True)
            with open(config_path("omconfig.cfg.new"), "w", encoding="latin-1", newline="") as file:
                file.write(text)
            os.replace(config_path("omconfig.cfg.new"), config_path("omconfig.cfg"))
        except OSError:
            pass  # it wrote none, or they can't be kept: the next game starts as this one did
