#!/usr/bin/env python3
"""Stands in for `mohdemo` (docs/replay-design.md): demos are JSON files with what the
tool would find in them, and a few of its rules, in short.

A demo with "bad" can't be indexed, and `mohdemo events` can't read it. The word "quit" searched makes the tool quit.
"""

import json
import os
import re
import sys


def has(text: str, part: str) -> bool:
    return bool(re.search(re.escape(part).replace(r"\*", "."), text, re.IGNORECASE))


def read_demos(folder: bytes) -> tuple[dict, list]:
    demos, failed = {}, []
    for root, _, names in sorted(os.walk(folder)):
        for name in sorted(names):
            if name.lower().endswith((b".dm3", b".dm_8")):
                file = os.path.join(root, name)
                path = os.path.relpath(file, folder).replace(b"\\", b"/").decode("utf-8", "surrogateescape")
                with open(file, encoding="utf-8") as opened:
                    demo = json.load(opened)
                if "bad" in demo:
                    failed.append({"path": path, "error": demo["bad"]})
                else:
                    demos[path] = demo | {"date": int(os.path.getmtime(file))}
    return demos, failed


def kept(demo: dict, chosen: dict) -> list:
    def keeps(kill: dict) -> bool:
        return all((not chosen.get(key) or any(test(kill, value) for value in chosen[key])) for key, test in (
            ("killer", lambda kill, name: has(kill["killer"], name)),
            ("victim", lambda kill, name: has(kill["victim"], name)),
            ("weapon", lambda kill, weapon: kill["weapon"] == weapon),
            ("from", lambda kill, source: kill.get("from", "recorder") == source),
            ("level", lambda kill, level: any(level in name for name in demo["levels"])),
            ("great", lambda kill, _: not kill.get("slow"))))
    return [kill for kill in demo["kills"] if keeps(kill)]


def clips(demo: dict, chosen: dict) -> list:
    planned = []
    for kill in kept(demo, chosen):
        start, end = max(0, kill["time"] - 2000), min(demo["duration"], kill["time"] + 2000)
        frag = {key: kill[key] for key in ("time", "killer", "victim", "weapon")}
        unshown = kill.get("from") == "unshown"
        if planned and start <= planned[-1]["end"]:
            planned[-1]["end"] = end
            planned[-1]["frags"].append(frag)
        else:
            planned.append({"start": start, "end": end, "view": "behind" if unshown else "recorded",
                            "client": 7 if unshown else -1, "frags": [frag]})
    return planned


def ranked(names) -> list:
    counts = {}
    for name in names:
        counts[name] = counts.get(name, 0) + 1
    return sorted(counts.items(), key=lambda pair: (-pair[1], pair[0]))


def query(demos: dict, chosen: dict) -> dict:
    listed, fraggers, victims = [], [], []
    by_frag = any(chosen.get(key) for key in ("killer", "victim", "weapon", "from", "level", "great"))
    for path, demo in demos.items():
        text = " ".join([path, *demo["levels"], *(kill["killer"] for kill in demo["kills"])])
        searches, frags = chosen.get("search", []), kept(demo, chosen)
        if (searches and not any(all(has(text, word) for word in search.split()) for search in searches)
                or chosen.get("recorder") and not any(has(demo["recorder"], name) for name in chosen["recorder"])
                or chosen.get("rules") and demo["rules"] not in (*chosen["rules"], "mixed")
                or demo["duration"] < 300_000 and not ("short" in chosen and frags)
                or by_frag and not frags):
            continue
        fraggers += [kill["killer"] for kill in kept(demo, chosen | {"killer": []})]
        victims += [kill["victim"] for kill in kept(demo, chosen | {"victim": []})]
        found = [kill["killer"] for kill in frags
                 if by_frag or any(has(kill["killer"], word) for search in searches for word in search.split())]
        listed.append({"path": path, "server": "a server", "frags": len(frags), "players": ranked(found),
                       "length": sum(clip["end"] - clip["start"] for clip in clips(demo, chosen)),
                       **{key: demo[key] for key in ("date", "duration", "recorder", "levels", "rules")}})
    return {"demos": listed, "fraggers": ranked(fraggers), "victims": ranked(victims),
            "recorders": ranked(demo["recorder"] for demo in demos.values())}


def tell(answer: dict) -> None:
    line = json.dumps(answer, ensure_ascii=False).encode("utf-8", "surrogateescape")
    sys.stdout.buffer.write(line + b"\n")
    sys.stdout.buffer.flush()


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
    if sys.argv[1] == "events":
        with open(sys.argv[2], encoding="utf-8") as opened:
            demo = json.load(opened)
        if "bad" in demo:
            sys.exit(demo["bad"])
        print("round 0", *(f"death {kill['time']} 1" for kill in demo["kills"]), f"end {demo['duration']}", sep="\n")
        return
    demos = {}
    for line in sys.stdin.buffer:
        request, number, *values = line.rstrip(b"\r\n").decode("utf-8", "surrogateescape").split("\t")
        if request == "open":
            folder = os.fsencode(values[0])
            if not os.path.isdir(folder):
                tell({"id": number, "error": f"{values[0]} isn't a folder"})
                continue
            demos, failed = read_demos(folder)
            total = len(demos) + len(failed)
            tell({"id": number, "demos": total})
            tell({"event": "indexed", "done": total, "total": total, "failed": failed})
            continue
        if request == "clips":
            path, *values = values
        chosen = {}
        for value in values:
            key, _, value = value.partition("=")
            chosen.setdefault(key, []).append(value)
        if "quit" in chosen.get("search", []):
            sys.exit("out of memory")
        if request == "query":
            tell({"id": number, **query(demos, chosen)})
        elif path in demos:
            tell({"id": number, "clips": clips(demos[path], chosen)})
        else:
            tell({"id": number, "error": f"{path} isn't indexed"})


if __name__ == "__main__":
    main()
