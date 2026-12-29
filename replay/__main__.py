"""Starts the app."""

import argparse
import contextlib
import os
import sys

from PySide6.QtCore import QLockFile
from PySide6.QtGui import QIcon
from PySide6.QtWidgets import QApplication, QMessageBox

from . import __version__
from .runtime import app_icon_path, apply_defaults
from .settings import config_path, load_settings
from .window import Window


def main() -> int:
    parser = argparse.ArgumentParser(prog="mohreplay", description="Videos of the frags in Allied Assault demos.")
    parser.add_argument("--version", action="version", version=f"MoH Demo Replay {__version__}")
    parser.add_argument("--exe", help="the game program")
    parser.add_argument("--game", help="the folder with the game files (main/Pak0.pk3)")
    parser.add_argument("--demos", help="the folder with the demos (.dm3, .dm_8)")
    parser.add_argument("demo", nargs="?", help="a demo to play")
    arguments = parser.parse_args()

    if sys.platform == "win32":
        with contextlib.suppress(Exception):
            import ctypes
            ctypes.windll.shell32.SetCurrentProcessExplicitAppUserModelID("fortemoh.mohdemo-replay")

    app = QApplication(sys.argv[:1])
    app.setApplicationName("mohreplay")
    app.setApplicationDisplayName("MoH Demo Replay")
    app.setQuitOnLastWindowClosed(False)  # the window hides while the game ends
    icon = app_icon_path()
    if icon:
        app.setWindowIcon(QIcon(icon))
    os.makedirs(os.path.dirname(config_path("lock")), exist_ok=True)
    lock = QLockFile(config_path("lock"))
    lock.setStaleLockTime(0)  # it's another's as long as that one runs
    if not lock.tryLock(0):
        QMessageBox.information(None, "MoH Demo Replay", "It's already open.")
        return 1

    first_run = not os.path.isfile(config_path("settings.json"))
    settings = load_settings()
    for name in ("exe", "game", "demos"):
        if getattr(arguments, name):
            setattr(settings, name, os.path.abspath(getattr(arguments, name)))
    apply_defaults(settings, first_run=first_run)
    window = Window(settings)
    window.closed.connect(app.quit)
    window.show()
    window.start()
    if arguments.demo and settings.ready():
        window.player.watch(os.path.abspath(arguments.demo), [])
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
