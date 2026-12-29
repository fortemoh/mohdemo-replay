"""What the user chose, kept from one start to the next."""

import os
import re
import shutil
import sys
from dataclasses import dataclass, field

from PySide6.QtCore import QStandardPaths

from . import store

# the first of each is the default
RECORDER_CAMERAS = {"eyes": "In their eyes", "behind": "Behind them"}
FOLLOWED_CAMERAS = {"behind": "Behind them", "eyes": "In their eyes", "recorded": "As the server shows them"}
UNSHOWN_CAMERAS = {"behind": "Behind them", "eyes": "In their eyes"}
VIEWMODELS = {"full": "Full", "weapon": "Weapon only", "none": "None"}
VIEWMODEL_CVARS = {"none": "0", "weapon": "1", "full": "2"}

STRETCHED_SIZE = (1440, 1080)
STRETCHED_FILTER = "scale=1920:1080:flags=lanczos,setsar=1"

# FFmpeg's video options
CODECS = {
    "H.264": "-c:v libx264 -preset medium -crf {crf} -pix_fmt yuv420p",
    "H.265": "-c:v libx265 -preset medium -crf {crf} -pix_fmt yuv420p -tag:v hvc1",
    **(
        {
            "Hardware H.264 (NVENC)": "-c:v h264_nvenc -preset p5 -cq {crf} -pix_fmt yuv420p",
            "Hardware H.264 (AMF)": "-c:v h264_amf -quality balanced -rc cqp -qp_i {crf} -qp_p {crf} -pix_fmt yuv420p",
            "Hardware H.264 (QSV)": "-c:v h264_qsv -global_quality {crf} -pix_fmt nv12",
        }
        if sys.platform == "win32"
        else {
            "Hardware H.264": "-vaapi_device /dev/dri/renderD128 -vf format=nv12,hwupload -c:v h264_vaapi -qp {crf}",
        }
    ),
}

# words a video can be flagged for, starred out of names and messages
CENSOR_WORDS = ("nigger, nigga, nlgger, nlgga, negro, chink, gook, kike, wetback, beaner, paki, raghead, towelhead, "
                "faggot, fag, dyke, tranny, gay, homo, nazi, hitler, heil, swastika, holocaust, auschwitz, kkk, jew, "
                "retard")


def parse_size(text: str) -> tuple[int, int] | None:
    """(width, height) from "1920x1080", None if it isn't a size."""
    match = re.fullmatch(r"\s*([1-9]\d{1,4})\s*[x×]\s*([1-9]\d{1,4})\s*", text, re.IGNORECASE)
    return (int(match[1]), int(match[2])) if match else None


def with_filter(options: str, vf: str) -> str:
    """Prepends vf to FFmpeg's -vf/-filter:v in options, or adds -vf vf."""
    updated, count = re.subn(
        r"(^|\s)(-vf|-filter:v)\s+(?:(')([^']*)'|(\S+))",
        lambda m: f"{m[1]}{m[2]} '{vf},{m[4]}'" if m[3] else f"{m[1]}{m[2]} {vf},{m[5]}",
        options, count=1)
    return updated if count else f"-vf {vf} {options}".strip()


@dataclass
class Look:
    """How demos are shown, in the game window and in videos."""
    recorder_camera: str = "eyes"
    followed_camera: str = "behind"
    unshown_camera: str = "behind"
    allies_skin: str = ""  # of the player followed, "" for theirs
    axis_skin: str = ""
    viewmodel: str = "full"
    force_models: bool = True
    censor: bool = True
    censor_words: str = CENSOR_WORDS

    @classmethod
    def migrate(cls, data: dict) -> dict:
        if isinstance(data.get("viewmodel"), bool):
            return data | {"viewmodel": "weapon" if data["viewmodel"] else "none"}
        return data


@dataclass
class Encoding:
    """How videos are made."""
    size: str = "1920x1080"
    stretched: bool = False
    fps: int = 60
    blur: bool = False
    crf: int = 20
    sound: bool = True
    bitrate: str = "192k"
    codec: str = "H.264"
    advanced: str = ""  # FFmpeg options instead of the codec and the quality
    ffmpeg: str = field(default_factory=lambda: shutil.which("ffmpeg") or "")

    def render_size(self) -> tuple[int, int]:
        """The size the game draws at."""
        return STRETCHED_SIZE if self.stretched else (parse_size(self.size) or (1920, 1080))

    def options(self) -> str:
        """How FFmpeg encodes the pictures."""
        base = self.advanced or CODECS.get(self.codec, CODECS["H.264"]).format(crf=self.crf)
        return with_filter(base, STRETCHED_FILTER) if self.stretched else base

    def summary(self) -> str:
        size = "1440x1080 (4:3 stretched)" if self.stretched else self.size
        return ", ".join([size, f"{self.fps} fps" + (" with motion blur" if self.blur else ""),
                          "FFmpeg options of your own" if self.advanced else f"{self.codec} (CRF {self.crf})",
                          f"sound {self.bitrate}" if self.sound else "no sound"])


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
    base = os.environ.get("MOHREPLAY_CONFIG_DIR") or QStandardPaths.writableLocation(
        QStandardPaths.StandardLocation.GenericConfigLocation)
    return os.path.join(base, "mohreplay", name)


def load_settings() -> Settings:
    return store.read(Settings, config_path("settings.json"), Settings())
