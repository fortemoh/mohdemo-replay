"""Runtime paths, clean child environments and zero-config auto-detection."""

import contextlib
import os
import shutil
import sys
from collections.abc import Iterable

from PySide6.QtCore import QProcess, QProcessEnvironment

from .settings import Settings

GAME = "mohreloaded.exe" if sys.platform == "win32" else "mohreloaded"
FFMPEG = "ffmpeg.exe" if sys.platform == "win32" else "ffmpeg"
DEMO_EXTENSIONS = (".dm3", ".dm_8")

_WIN_REG_KEYS = (
    (r"SOFTWARE\WOW6432Node\GOG.com\Games\1207658930", ("path", "PATH")),
    (r"SOFTWARE\GOG.com\Games\1207658930", ("path", "PATH")),
    (r"SOFTWARE\WOW6432Node\EA GAMES\Medal of Honor Allied Assault", ("Install Dir", "InstallDir")),
    (r"SOFTWARE\EA GAMES\Medal of Honor Allied Assault", ("Install Dir", "InstallDir")),
    (r"SOFTWARE\WOW6432Node\Electronic Arts\EA GAMES\Medal of Honor Allied Assault", ("Install Dir", "InstallDir")),
    (r"SOFTWARE\Electronic Arts\EA GAMES\Medal of Honor Allied Assault", ("Install Dir", "InstallDir")),
    (r"SOFTWARE\WOW6432Node\2015\Medal of Honor Allied Assault\1.1.12.200", ("basepath", "Install Dir")),
    (r"SOFTWARE\2015\Medal of Honor Allied Assault\1.1.12.200", ("basepath", "Install Dir")),
)

_WIN_SUBDIRS = (
    os.path.join("GOG Games", "Medal of Honor - Allied Assault War Chest"),
    os.path.join("GOG Games", "Medal of Honor Allied Assault"),
    os.path.join("Program Files (x86)", "GOG Galaxy", "Games", "Medal of Honor - Allied Assault War Chest"),
    os.path.join("Program Files (x86)", "EA GAMES", "MOHAA"),
    os.path.join("Program Files (x86)", "EA Games", "Medal of Honor Allied Assault"),
    os.path.join("Program Files (x86)", "Origin Games", "Medal of Honor Allied Assault"),
    os.path.join("Program Files", "EA Games", "MOHAA"),
    os.path.join("Program Files", "EA Games", "Medal of Honor Allied Assault"),
    os.path.join("Games", "MOHAA"),
    os.path.join("Games", "Medal of Honor Allied Assault"),
    "MOHAA",
)


def is_frozen() -> bool:
    """True when running from a PyInstaller-packaged binary."""
    return bool(getattr(sys, "frozen", False))


def app_dir() -> str:
    """Folder holding the packaged app (symlinks resolved), or the repository root from source."""
    if is_frozen():
        return os.path.dirname(os.path.realpath(sys.executable))
    return os.path.dirname(os.path.dirname(os.path.realpath(__file__)))


def resource_path(rel: str) -> str:
    """Path to a bundled data file inside a frozen app or the repository."""
    base = getattr(sys, "_MEIPASS", "") if is_frozen() else app_dir()
    return os.path.join(base or app_dir(), rel)


def app_icon_path() -> str:
    """Path to the app's PNG icon if present, else ''."""
    for candidate in (resource_path("app-icon-128.png"),
                      resource_path(os.path.join("launcher", "assets", "app-icon-128.png"))):
        if os.path.isfile(candidate):
            return candidate
    return ""


def clean_process_env(env: QProcessEnvironment | None = None, *,
                      frozen: bool | None = None, platform: str | None = None) -> QProcessEnvironment:
    """Child-process environment without PyInstaller's LD_LIBRARY_PATH on Linux,
    so bundled Qt/Python libraries never interfere with system Vulkan/Mesa drivers."""
    result = QProcessEnvironment(env) if env is not None else QProcessEnvironment.systemEnvironment()
    is_pkg = is_frozen() if frozen is None else frozen
    plat = sys.platform if platform is None else platform
    if is_pkg and plat != "win32":
        if result.contains("LD_LIBRARY_PATH_ORIG"):
            result.insert("LD_LIBRARY_PATH", result.value("LD_LIBRARY_PATH_ORIG"))
        else:
            result.remove("LD_LIBRARY_PATH")
    return result


def configure_child_env(process: QProcess, **extra: str) -> None:
    """Sets a clean child environment when frozen on Linux or when extra vars are needed."""
    if sys.platform != "win32" and (is_frozen() or extra):
        env = clean_process_env()
        for key, value in extra.items():
            env.insert(key, value)
        process.setProcessEnvironment(env)


def _find_entry(folder: str, name: str) -> str:
    """Direct child of folder matching name case-insensitively, or ''."""
    exact = os.path.join(folder, name)
    if os.path.exists(exact):
        return exact
    target = name.lower()
    with contextlib.suppress(OSError):
        with os.scandir(folder) as entries:
            for entry in entries:
                if entry.name.lower() == target:
                    return entry.path
    return ""


def has_game_files(folder: str) -> bool:
    """True when folder has main/Pak0.pk3 (case-insensitive)."""
    if not folder or not os.path.isdir(folder):
        return False
    main = _find_entry(folder, "main")
    if not main or not os.path.isdir(main):
        return False
    pak0 = _find_entry(main, "Pak0.pk3")
    return bool(pak0 and os.path.isfile(pak0))


def normalize_game_folder(folder: str) -> str:
    """If the user selected .../MOHAA/main instead of .../MOHAA, step up to its parent."""
    if not folder:
        return ""
    cleaned = os.path.normpath(folder)
    if has_game_files(cleaned):
        return cleaned
    if os.path.basename(cleaned).lower() == "main":
        parent = os.path.dirname(cleaned)
        if parent and has_game_files(parent):
            return parent
    return cleaned


def find_bundled_exe(base: str | None = None) -> str:
    """Bundled mohreloaded next to the app, or built in the repository."""
    root = base or app_dir()
    for candidate in (
        os.path.join(root, GAME),
        os.path.join(root, ".cmake", "RelWithDebInfo", GAME),
        os.path.join(root, "build", "RelWithDebInfo", GAME),
    ):
        if os.path.isfile(candidate):
            return candidate
    return ""


def find_bundled_ffmpeg(base: str | None = None) -> str:
    """Bundled ffmpeg next to the app, or ''."""
    bundled = os.path.join(base or app_dir(), FFMPEG)
    return bundled if os.path.isfile(bundled) else ""


def _windows_game_candidates() -> list[str]:
    found: list[str] = []
    if sys.platform != "win32":
        return found
    with contextlib.suppress(ImportError):
        import winreg
        for root_key in (winreg.HKEY_LOCAL_MACHINE, winreg.HKEY_CURRENT_USER):
            for subkey, values in _WIN_REG_KEYS:
                with contextlib.suppress(OSError):
                    with winreg.OpenKey(root_key, subkey) as key:
                        for value_name in values:
                            with contextlib.suppress(OSError):
                                value, _ = winreg.QueryValueEx(key, value_name)
                                if isinstance(value, str) and value.strip():
                                    found.append(value.strip())
    drives = [f"{letter}:\\" for letter in ("C", "D", "E", "F") if os.path.isdir(f"{letter}:\\")]
    for drive in drives:
        for sub in _WIN_SUBDIRS:
            found.append(os.path.join(drive, sub))
    found.append(os.path.join(os.path.expanduser("~"), "Games", "MOHAA"))
    return found


def _linux_game_candidates() -> list[str]:
    home = os.path.expanduser("~")
    return [
        os.path.join(home, ".local", "share", "openmohaa"),
        os.path.join(home, "Games", "MOHAA"),
        os.path.join(home, "Games", "mohaa"),
        os.path.join(home, "Games", "Medal of Honor Allied Assault"),
        os.path.join(home, "MOHAA"),
        os.path.join(home, "mohaa"),
        "/usr/share/games/mohaa",
        "/usr/local/games/mohaa",
        "/opt/mohaa",
    ]


def find_game_folder(extra_candidates: Iterable[str] = (), *, base: str | None = None) -> str:
    """First standard install location containing main/Pak0.pk3, or ''."""
    candidates = [
        *extra_candidates,
        base or app_dir(),
        *(_windows_game_candidates() if sys.platform == "win32" else _linux_game_candidates()),
    ]
    seen: set[str] = set()
    for folder in candidates:
        if not folder:
            continue
        key = os.path.normcase(os.path.normpath(folder))
        if key in seen:
            continue
        seen.add(key)
        if has_game_files(folder):
            return os.path.normpath(folder)
    return ""


def _has_demo_files(folder: str, depth: int = 2) -> bool:
    """True if folder (up to depth levels deep) contains at least one .dm3 or .dm_8 file."""
    with contextlib.suppress(OSError):
        with os.scandir(folder) as entries:
            for entry in entries:
                if entry.is_file() and entry.name.lower().endswith(DEMO_EXTENSIONS):
                    return True
                if depth > 0 and entry.is_dir() and _has_demo_files(entry.path, depth - 1):
                    return True
    return False


def find_demos_folder(game: str) -> str:
    """<game>/main/demos if it exists and contains at least one demo file, else ''."""
    if not game or not os.path.isdir(game):
        return ""
    main = _find_entry(game, "main")
    if not main or not os.path.isdir(main):
        return ""
    demos = _find_entry(main, "demos")
    if demos and os.path.isdir(demos) and _has_demo_files(demos):
        return demos
    return ""


def _is_ephemeral_mount(path: str) -> bool:
    """AppImage (/tmp/.mount_*) or temporary extract paths that change every launch."""
    norm = path.replace("\\", "/")
    return norm.startswith("/tmp/.mount_") or norm.startswith("/tmp/_MEI")


def _program_exists(path: str) -> bool:
    if not path:
        return False
    if os.path.sep in path or (os.path.altsep and os.path.altsep in path):
        return os.path.isfile(path)
    return bool(shutil.which(path))


def apply_defaults(settings: Settings, *, base: str | None = None,
                   first_run: bool = False, detect_game: bool = True) -> None:
    """Fills missing or stale paths from the bundled files and standard install locations."""
    bundled_exe = find_bundled_exe(base)
    if bundled_exe and (not settings.exe or not os.path.isfile(settings.exe) or _is_ephemeral_mount(settings.exe)):
        settings.exe = bundled_exe

    bundled_ffmpeg = find_bundled_ffmpeg(base)
    stale_ffmpeg = not _program_exists(settings.encoding.ffmpeg) or _is_ephemeral_mount(settings.encoding.ffmpeg)
    if bundled_ffmpeg and (first_run or stale_ffmpeg):
        settings.encoding.ffmpeg = bundled_ffmpeg
    elif stale_ffmpeg:
        settings.encoding.ffmpeg = shutil.which("ffmpeg") or ""

    if detect_game:
        if not settings.game or not os.path.isdir(settings.game):
            found = find_game_folder(base=base)
            if found:
                settings.game = found
        if not settings.demos or not os.path.isdir(settings.demos):
            found = find_demos_folder(settings.game)
            if found:
                settings.demos = found
