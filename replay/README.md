# MoH Demo Replay

Makes videos of the frags in Allied Assault demos (`.dm3`, `.dm_8`): a list of demos,
filters for the frags you want, and Record.

## Download & Install (Windows and Linux)

Ready-to-run downloads are on the [Releases page](https://github.com/fortemoh/mohdemo-replay/releases/latest).
Everything is bundled (the MoH Reloaded Vulkan engine, `mohdemo`, FFmpeg, and the app) — **you do not need to install Python, PySide6, FFmpeg, or Visual C++.**

You only need your own **Medal of Honor: Allied Assault** game folder (the one with `main/Pak0.pk3`) and a Vulkan graphics driver (any modern NVIDIA, AMD, or Intel driver). Nothing inside your game folder is ever modified.

### Windows (10 / 11, 64-bit)

1. Download **`MoH-Demo-Replay-Setup-…-windows-x64.exe`** from [Releases](https://github.com/fortemoh/mohdemo-replay/releases/latest) and run it (no admin rights needed; adds Start Menu and Desktop shortcuts).
   - *Portable option:* download `mohdemo-replay-…-windows-x64.zip`, right-click → **Extract All**, and double-click **`MoH Demo Replay.exe`**.
2. If Windows says **Windows protected your PC**, click **More info** → **Run anyway**.
3. Open **MoH Demo Replay**. It looks for your MOHAA folder automatically (GOG, EA, `C:\Games\MOHAA`); if it doesn't find it, click **Browse** and pick the folder that contains `main` (`Pak0.pk3`), then pick the folder with your demos.

### Linux (64-bit)

1. **Single-file AppImage (easiest):** download **`MoH-Demo-Replay-…-linux-x64.AppImage`** from [Releases](https://github.com/fortemoh/mohdemo-replay/releases/latest), make it executable (`chmod +x MoH-Demo-Replay-*.AppImage` or right-click → **Properties** → **Allow executing**), and double-click it.
2. **Or install into your Applications menu:** download **`mohdemo-replay-…-linux-x64.tar.gz`**, extract it, and run `./install.sh` (no `sudo` required; uninstall with `~/.local/share/mohdemo-replay/uninstall.sh`).

## Finding frags

- **Search** finds demos by name, map or player: all the words, and commas
  separate searches (`pstn v2, tommeh`). A `*` is any one character.
- **Recorder**, **Fragger** and **Victim** take parts of names, separated by
  commas. Their menus list the players of the demos listed. A name with a comma
  in it goes between quotes.
- **From**: the recorder's own frags, those of players they spectated (Specced),
  or of others the demo has long enough to film (Unspecced). None of them: any.
- **Great** leaves out slow scoped sniper shots unless in a streak (team kills,
  grenade kills and AFK victims are always left out). **Obj maps**
  keeps the frags on the objective maps. **Short demos** lists those under 5
  minutes too.

## Watching

Double-click a demo to watch it. The keys in the game window:

| Key | Does |
| --- | --- |
| Pause | pauses or plays |
| Left / Right | 5 seconds back or forward |
| Down / Up | previous or next frag listed |
| PgDn / PgUp | previous or next round |

The settings you change in the game are kept in `~/.config/mohreplay` on Linux
(`%LOCALAPPDATA%\mohreplay` on Windows), for the next time. Nothing is written
in the game's folder.

## Recording

Record takes the demos selected, or all those listed: their frags, all of them,
or a stretch of one. Its dialog has the cameras, the skins, weapon view (Full,
Weapon only, or None), clip numbers (with a `.csv` list of the clips) and parts
of so many minutes. Settings has the size (including Stretched 4:3 at
1440×1080), quality and sound. **Play live** shows the video in the game without
recording it.

The videos wait in a queue, and record in the background. What's recorded stays
in a hidden `.mohreplay-…` folder next to the video until the video is finished:

- Pause and Resume go on from the same frame, also after closing the app.
- A clip that fails twice is left out; the status tells which and why. Three in a
  row stop the video, and Resume tries them again.
- When joining the clips or moving the video fails, Resume only does that again.

## Running from source

    python3 replay/mohreplay.py [--exe PROGRAM] [--game FOLDER] [--demos FOLDER] [DEMO]

Running directly from a checkout needs Python 3.12+, PySide6, FFmpeg, and MoHAA
Reloaded built from this repository with `mohdemo` (`mohdemo.exe` on Windows)
next to it (auto-detected in `.cmake/RelWithDebInfo/` or `build/RelWithDebInfo/`).

## Tests

    python3 -m unittest discover -t . -s replay/tests

They use a fake tool, game and FFmpeg, and run with `ctest` too.
`docs/replay-design.md` has how the app, the tool and the game work together.
