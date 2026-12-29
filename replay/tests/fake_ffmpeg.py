#!/usr/bin/env python3
"""Joins the fake game's videos, as FFmpeg does with the arguments the app gives it.
FAKE_JOIN in the environment is "fails", or "short" to leave out the last part and
call it a success, as FFmpeg does with a part it can't read."""

import json
import os
import sys
import time


def _watch_parent() -> None:
    if sys.platform != "win32":
        return
    import ctypes
    import threading
    from ctypes import wintypes

    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    k32.OpenProcess.restype = wintypes.HANDLE
    k32.WaitForSingleObject.argtypes = [wintypes.HANDLE, wintypes.DWORD]
    k32.WaitForSingleObject.restype = wintypes.DWORD
    handle = k32.OpenProcess(0x00100000, False, os.getppid())
    if handle:
        threading.Thread(target=lambda: (k32.WaitForSingleObject(handle, 0xFFFFFFFF), os._exit(1)), daemon=True).start()


def main() -> None:
    _watch_parent()
    mode = os.environ.get("FAKE_JOIN")
    if mode == "fails":
        sys.exit("parts.txt: No space left on device")
    if mode == "hangs":
        print("out_time_us=1000000", flush=True)
        while True:
            time.sleep(60)
    with open(sys.argv[sys.argv.index("-i") + 1], encoding="ascii") as file:
        parts = [line.split("'")[1] for line in file]
    joined = {"frames": 0, "played": []}
    for part in parts[:-1] if mode == "short" else parts:
        with open(part, encoding="utf-8") as file:
            video = json.load(file)
        joined["frames"] += video["frames"]
        joined["played"] += video["played"]
        print(f"out_time_us={joined['frames'] * 1_000_000 // 60}", flush=True)
    with open(sys.argv[-1], "w", encoding="utf-8") as file:
        json.dump(joined, file)


if __name__ == "__main__":
    main()
