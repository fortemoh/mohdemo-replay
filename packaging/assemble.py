#!/usr/bin/env python3
"""Assembles a self-contained MoH Demo Replay distribution folder for Windows or Linux."""

import argparse
import os
import shutil
import stat
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

ENGINE_FILES = {
    "windows": [
        "mohreloaded.exe",
        "mohdemo.exe",
        "cgame.dll",
        "game.dll",
        "renderer_vulkan.dll",
        "SDL3.dll",
    ],
    "linux": [
        "mohreloaded",
        "mohdemo",
        "cgame.so",
        "game.so",
        "renderer_vulkan.so",
        "libSDL3.so.0",
    ],
}

VC_CRT_REQUIRED = ("vcruntime140.dll", "msvcp140.dll")
VC_CRT_OPTIONAL = ("vcruntime140_1.dll", "msvcp140_1.dll", "msvcp140_2.dll", "concrt140.dll")


def die(message: str) -> None:
    print(f"assemble.py: {message}", file=sys.stderr)
    sys.exit(1)


def copy_file(src: str, dst: str, *, executable: bool = False) -> None:
    if not os.path.isfile(src):
        die(f"missing required file: {src}")
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copy2(src, dst)
    if executable and os.name != "nt":
        os.chmod(dst, 0o755)


def copy_readme(src: str, dst: str, *, crlf: bool) -> None:
    with open(src, encoding="utf-8") as inp:
        text = inp.read().replace("\r\n", "\n")
    if crlf:
        text = text.replace("\n", "\r\n")
    with open(dst, "wb") as out:
        out.write(text.encode("utf-8"))


def strip_linux_debug(paths: list[str]) -> None:
    strip = shutil.which("strip")
    if not strip:
        return
    for path in paths:
        if not os.path.isfile(path):
            continue
        with open(path, "rb") as f:
            if f.read(4) != b"\x7fELF":
                continue
        subprocess.run([strip, "--strip-debug", path], check=True)


def main() -> None:
    parser = argparse.ArgumentParser(description="Assemble a MoH Demo Replay release folder.")
    parser.add_argument("--platform", choices=("windows", "linux"), required=True)
    parser.add_argument("--dist", required=True, help="PyInstaller output folder to populate")
    parser.add_argument("--engine", required=True, help="CI build artifact folder (out-windows-x64 / out-linux-amd64)")
    parser.add_argument("--ffmpeg", required=True, help="Path to ffmpeg(.exe) binary to bundle")
    parser.add_argument("--ffmpeg-license", default="", help="Path to FFmpeg LICENSE.txt")
    parser.add_argument("--vc-redist", default="", help="Windows x64 MSVC CRT directory")
    parser.add_argument("--include-linux-installer", action="store_true",
                        help="Include install.sh and uninstall.sh (for .tar.gz, not AppImage)")
    parser.add_argument("--smoke-test", action="store_true",
                        help="Verify the assembled bundle executes (--version, ffmpeg, mohdemo, required files)")
    args = parser.parse_args()

    dist = os.path.abspath(args.dist)
    engine = os.path.abspath(args.engine)
    if not os.path.isdir(dist):
        die(f"dist directory does not exist: {dist}")
    if not os.path.isdir(engine):
        die(f"engine directory does not exist: {engine}")

    is_win = args.platform == "windows"
    app_exe = os.path.join(dist, "MoH Demo Replay.exe" if is_win else "MoH-Demo-Replay")
    if not os.path.isfile(app_exe):
        die(f"PyInstaller executable not found: {app_exe}")

    # 1. Engine binaries & libraries
    copied_engine = []
    for name in ENGINE_FILES[args.platform]:
        dst = os.path.join(dist, name)
        copy_file(os.path.join(engine, name), dst, executable=not is_win and not name.endswith(".so") and ".so." not in name)
        copied_engine.append(dst)

    main_src = os.path.join(engine, "main")
    if os.path.isdir(main_src):
        shutil.copytree(main_src, os.path.join(dist, "main"), dirs_exist_ok=True)

    # 2. Bundled FFmpeg
    ffmpeg_name = "ffmpeg.exe" if is_win else "ffmpeg"
    copy_file(args.ffmpeg, os.path.join(dist, ffmpeg_name), executable=not is_win)

    # 3. Licenses & COPYING
    copy_file(os.path.join(ROOT, "COPYING.txt"), os.path.join(dist, "COPYING.txt"))
    licenses_src = os.path.join(ROOT, "misc", "release", "licenses")
    licenses_dst = os.path.join(dist, "licenses")
    if os.path.isdir(licenses_src):
        shutil.copytree(licenses_src, licenses_dst, dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns("mohlauncher"))
    omaha_license = os.path.join(engine, "OMAHA-SOUND-LICENSES.txt")
    if os.path.isfile(omaha_license):
        copy_file(omaha_license, os.path.join(licenses_dst, "omaha-sound", "OMAHA-SOUND-LICENSES.txt"))
    if args.ffmpeg_license and os.path.isfile(args.ffmpeg_license):
        copy_file(args.ffmpeg_license, os.path.join(licenses_dst, "ffmpeg", "LICENSE.txt"))

    # 4. Windows MSVC CRT DLLs (so users do not need vc_redist.x64.exe)
    if is_win and args.vc_redist:
        for name in VC_CRT_REQUIRED:
            copy_file(os.path.join(args.vc_redist, name), os.path.join(dist, name))
        for name in VC_CRT_OPTIONAL:
            src = os.path.join(args.vc_redist, name)
            if os.path.isfile(src):
                copy_file(src, os.path.join(dist, name))

    # 5. Linux strip, permissions & optional user-space installer scripts
    if not is_win:
        strip_linux_debug(copied_engine)
        os.chmod(app_exe, os.stat(app_exe).st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
        copy_file(os.path.join(ROOT, "launcher", "assets", "app-icon-128.png"),
                  os.path.join(dist, "mohdemo-replay.png"))
        if args.include_linux_installer:
            copy_file(os.path.join(ROOT, "packaging", "linux", "install.sh"),
                      os.path.join(dist, "install.sh"), executable=True)
            copy_file(os.path.join(ROOT, "packaging", "linux", "uninstall.sh"),
                      os.path.join(dist, "uninstall.sh"), executable=True)
            copy_file(os.path.join(ROOT, "packaging", "linux", "mohdemo-replay.desktop"),
                      os.path.join(dist, "mohdemo-replay.desktop"))

    # 6. Quick-start README
    readme_src = os.path.join(ROOT, "packaging", f"README-{args.platform}.txt")
    copy_readme(readme_src, os.path.join(dist, "README.txt"), crlf=is_win)

    print(f"Assembled {args.platform} bundle in {dist}")

    if args.smoke_test:
        smoke_test(dist, args.platform, expect_linux_installer=args.include_linux_installer)


def smoke_test(dist: str, platform: str, *, expect_linux_installer: bool = False) -> None:
    is_win = platform == "windows"
    app_exe = os.path.join(dist, "MoH Demo Replay.exe" if is_win else "MoH-Demo-Replay")
    ffmpeg_exe = os.path.join(dist, "ffmpeg.exe" if is_win else "ffmpeg")
    mohdemo_exe = os.path.join(dist, "mohdemo.exe" if is_win else "mohdemo")

    required = [*ENGINE_FILES[platform], os.path.basename(app_exe), os.path.basename(ffmpeg_exe), "README.txt", "COPYING.txt"]
    if is_win:
        required += list(VC_CRT_REQUIRED)
    elif expect_linux_installer:
        required += ["install.sh", "uninstall.sh", "mohdemo-replay.desktop"]
    for name in required:
        path = os.path.join(dist, name)
        if not os.path.isfile(path):
            die(f"smoke test failed: missing {path}")

    env = os.environ.copy()
    if not is_win:
        env["QT_QPA_PLATFORM"] = "offscreen"

    ver = subprocess.run([app_exe, "--version"], capture_output=True, text=True, env=env, check=True)
    if "MoH Demo Replay" not in ver.stdout:
        die(f"smoke test failed: unexpected --version output: {ver.stdout!r} / {ver.stderr!r}")
    print("Smoke test app:", ver.stdout.strip())

    ff = subprocess.run([ffmpeg_exe, "-version"], capture_output=True, text=True, check=True)
    print("Smoke test FFmpeg:", ff.stdout.splitlines()[0] if ff.stdout else "(empty)")

    tool = subprocess.run([mohdemo_exe], capture_output=True, text=True)
    print("Smoke test mohdemo exit:", tool.returncode)

    if not is_win and shutil.which("ldd"):
        ldd = subprocess.run(["ldd", os.path.join(dist, "mohreloaded")], capture_output=True, text=True, check=True)
        expected_sdl = os.path.join(dist, "libSDL3.so.0")
        if expected_sdl not in ldd.stdout:
            die(f"smoke test failed: mohreloaded did not resolve {expected_sdl}:\n{ldd.stdout}")
        print("Smoke test SDL3 RPATH OK:", expected_sdl)


if __name__ == "__main__":
    main()
