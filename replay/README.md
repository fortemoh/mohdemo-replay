# MoH Demo Replay

Makes videos of the frags in Allied Assault demos (`.dm3`, `.dm_8`): a list of demos,
filters for the frags you want, and Record.

    python3 replay/mohreplay.py [--exe PROGRAM] [--game FOLDER] [--demos FOLDER] [DEMO]

It runs on Linux and Windows, and needs Python 3.11, PySide6, FFmpeg, and MoHAA
Reloaded built from this repository, with `mohdemo` (`mohdemo.exe` on Windows)
next to it. The first start asks for the game program (found by itself in
`.cmake/RelWithDebInfo/`), the folder with the game files (the one with
`main/Pak0.pk3`) and the folder with your demos.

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

## Tests

    python3 -m unittest discover -t . -s replay/tests

They use a fake tool, game and FFmpeg, and run with `ctest` too.
`docs/replay-design.md` has how the app, the tool and the game work together.
