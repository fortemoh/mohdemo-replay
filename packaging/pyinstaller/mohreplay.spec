# -*- mode: python ; coding: utf-8 -*-
"""PyInstaller spec for MoH Demo Replay (Windows & Linux --onedir)."""

import glob
import os
import sys

ROOT = os.path.abspath(os.path.join(SPECPATH, "..", ".."))
IS_WIN = sys.platform == "win32"
APP_NAME = "MoH Demo Replay" if IS_WIN else "MoH-Demo-Replay"

datas = [
    (os.path.join(ROOT, "launcher", "assets", "app-icon-128.png"), "."),
]

binaries = []
if not IS_WIN:
    # Qt 6's xcb plugin links libxcb-cursor.so.0, which is often not pre-installed on Linux desktops.
    for pattern in ("/usr/lib/*/libxcb-cursor.so.0", "/usr/lib64/libxcb-cursor.so.0", "/usr/lib/libxcb-cursor.so.0"):
        for lib in sorted(glob.glob(pattern)):
            if os.path.isfile(lib):
                binaries.append((lib, "."))
                break
        if binaries:
            break

a = Analysis(
    [os.path.join(SPECPATH, "entry.py")],
    pathex=[ROOT],
    binaries=binaries,
    datas=datas,
    hiddenimports=[],
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=["tkinter", "unittest", "pydoc", "doctest", "test"],
    noarchive=False,
)

pyz = PYZ(a.pure)

exe = EXE(
    pyz,
    a.scripts,
    [],
    exclude_binaries=True,
    name=APP_NAME,
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=False,
    console=False,
    disable_windowed_traceback=False,
    icon=os.path.join(ROOT, "misc", "windows", "mohreloaded.ico") if IS_WIN else None,
)

coll = COLLECT(
    exe,
    a.binaries,
    a.datas,
    strip=False,
    upx=False,
    name=APP_NAME,
)
