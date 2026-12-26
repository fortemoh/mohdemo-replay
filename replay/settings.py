"""What the user chose, kept from one start to the next."""

import os
import re
import shutil
from dataclasses import dataclass, field

from PySide6.QtCore import QStandardPaths

from . import store

# the first of each is the default
RECORDER_CAMERAS = {"eyes": "In their eyes", "behind": "Behind them"}
FOLLOWED_CAMERAS = {"behind": "Behind them", "eyes": "In their eyes", "recorded": "As the server shows them"}
UNSHOWN_CAMERAS = {"behind": "Behind them", "eyes": "In their eyes"}

# FFmpeg's video options
CODECS = {
    "H.264": "-c:v libx264 -preset medium -crf {crf} -pix_fmt yuv420p",
    "H.265": "-c:v libx265 -preset medium -crf {crf} -pix_fmt yuv420p -tag:v hvc1",
    "Hardware H.264": "-vaapi_device /dev/dri/renderD128 -vf format=nv12,hwupload -c:v h264_vaapi -qp {crf}",
}

# words a video can be flagged for, starred out of names and messages
CENSOR_WORDS = ("nigger, nigga, nlgger, nlgga, negro, chink, gook, kike, wetback, beaner, paki, raghead, towelhead, "
                "faggot, fag, dyke, tranny, gay, homo, nazi, hitler, heil, swastika, holocaust, auschwitz, kkk, jew, "
                "retard")


def parse_size(text: str) -> tuple[int, int] | None:
    """(width, height) from "1920x1080", None if it isn't a size."""
    match = re.fullmatch(r"\s*([1-9]\d{1,4})\s*[x×]\s*([1-9]\d{1,4})\s*", text, re.IGNORECASE)
    return (int(match[1]), int(match[2])) if match else None


@dataclass
class Look:
    """How demos are shown, in the game window and in videos."""
    recorder_camera: str = "eyes"
    followed_camera: str = "behind"
    unshown_camera: str = "behind"
    allies_skin: str = ""  # of the player followed, "" for theirs
    axis_skin: str = ""
    viewmodel: bool = True
    force_models: bool = True
    censor: bool = True
    censor_words: str = CENSOR_WORDS


@dataclass
class Encoding:
    """How videos are made."""
    size: str = "1920x1080"
    fps: int = 60
    blur: bool = False
    crf: int = 20
    sound: bool = True
    bitrate: str = "192k"
    codec: str = "H.264"
    advanced: str = ""  # FFmpeg options instead of the ones above
    ffmpeg: str = field(default_factory=lambda: shutil.which("ffmpeg") or "")

    def options(self) -> str:
        """FFmpeg's output options."""
        audio = f"-c:a aac -b:a {self.bitrate}" if self.sound else "-an"
        return self.advanced or f"{CODECS.get(self.codec, CODECS['H.264']).format(crf=self.crf)} {audio}"

    def summary(self) -> str:
        parts = [self.size, f"{self.fps} fps" + (" with motion blur" if self.blur else "")]
        if self.advanced:
            parts.append("FFmpeg options of your own")
        else:
            parts += [f"{self.codec} (CRF {self.crf})", f"sound {self.bitrate}" if self.sound else "no sound"]
        return ", ".join(parts)


@dataclass
class RecordChoices:
    """The Record dialog's, but how it looks."""
    what: str = "frags"  # or "everything" or "range"
    join: bool = True
    numbers: bool = False
    split: bool = False
    split_minutes: int = 60
    pattern: str = "{demo} {start}"
    folder: str = field(default_factory=lambda: os.path.expanduser("~/Videos"))


@dataclass
class Settings:
    exe: str = ""
    game: str = ""  # the folder with main/Pak0.pk3
    demos: str = ""
    rules: str = ""
    short: bool = False
    sources: list[str] = field(default_factory=list)
    look: Look = field(default_factory=Look)
    encoding: Encoding = field(default_factory=Encoding)
    record: RecordChoices = field(default_factory=RecordChoices)

    def save(self) -> None:
        store.save(config_path("settings.json"), self)

    def ready(self) -> bool:
        return os.path.isfile(self.exe) and os.path.isdir(self.game)


def config_path(name: str) -> str:
    base = QStandardPaths.writableLocation(QStandardPaths.StandardLocation.GenericConfigLocation)
    return os.path.join(base, "mohreplay", name)


def load_settings() -> Settings:
    return store.read(Settings, config_path("settings.json"), Settings())
