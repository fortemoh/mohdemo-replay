"""What the game's files have."""

import contextlib
import functools
import os
import re
import zipfile


def player_skins(game: str) -> list[str]:
    """The names of the player models, but the first-person arms, in lower case."""
    main = os.path.join(game, "main")
    try:
        return _skins(main, os.stat(main).st_mtime_ns)
    except OSError:
        return []


@functools.lru_cache(maxsize=1)
def _skins(main: str, _changed: int) -> list[str]:
    names = []
    for file in os.scandir(main):
        if file.name.lower().endswith(".pk3"):
            with contextlib.suppress(OSError, zipfile.BadZipFile), zipfile.ZipFile(file.path) as pk3:
                names += pk3.namelist()
    folder = os.path.join(main, "models", "player")
    if os.path.isdir(folder):
        names += [f"models/player/{name}" for name in os.listdir(folder)]
    found = (re.fullmatch(r"models/player/([^/]+)\.tik", name.lower()) for name in names)
    return sorted({match[1] for match in found if match and not match[1].endswith("_fps")})


def team_skins(skins: list[str], axis: bool) -> list[str]:
    """Those a team can have, by how the game tells a model's team from its name: one
    named for neither is either's."""
    other = ("american", "allied") if axis else ("german", "axis", "it", "sc")
    return [skin for skin in skins if not skin.startswith(other)]
