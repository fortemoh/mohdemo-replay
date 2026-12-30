# Demo replay: design

Turns Allied Assault demos (`.dm3`, `.dm_8`) into videos of the frags in them, on top of
MoH Reloaded's `vulkan` branch. This is a rewrite of `mohdemo-replay`: same
results, one owner for each job, and as few changes to stock files as possible.

## Rules

1. **One owner per rule.** What a frag is, which ones a filter keeps and where a
   clip starts and ends live in `code/demo` only. The app and the game are told.
2. **New code goes in new files.** A stock file only gets a call, at one place,
   marked `// Replay:`. No demo logic in `cl_main.cpp`, `cl_parse.cpp` or
   `cg_view.c`.
3. **No cvars as messages** between client and cgame: `cgi.DemoView()` and
   `cgi.DemoShots()`.
4. **Use what Reloaded has**: `cg_followeyes.c` for a player's eyes, the
   renderer's readback writer for video frames, the weapon files for a gun's
   kick, spread and zoom. No tables of weapons.
5. **Never lose work.** A clip recorded is deleted only once the finished video
   is in place. Every failure reaches the user with its cause.
6. **Live play is untouched.** Everything is behind `clc.demoplaying` or
   `cg.demoPlayback`; a fix that also helps live play is its own commit.

## Pieces

| Piece | Files | Does |
| --- | --- | --- |
| Library | `code/demo/demo_index`, `demo_roster`, `demo_obituary`, `demo_plan` | reads a demo into events and shots; filters frags; plans clips |
| Tool | `code/demo/demo_tool.cpp` (`mohdemo`), `demo_query`, `demo_cache` | keeps the index of the demo folders and answers the app |
| Playback | `code/client/cl_demo.cpp` | seek, pause, clip list, state file |
| Video | `code/client/cl_video.cpp` | frames and sound into FFmpeg |
| View | `code/cgame/cg_demoview.c`, `cg_followeyes.c` | whose eyes or back, hits, hidden HUD |
| Aim | `code/cgame/cg_demoaim.c` | the crosshair and the sniper scope |
| App | `replay/` | lists, filters, queue, settings |

The game reads no demo ahead. The app has the tool do it (`mohdemo events <demo>`)
while the game loads the demo, and gives it what's to come: the rounds, the deaths
and the shots (`demo_events.h`). Played from the game's console, without the app, a
demo has none: no round to jump to, and the crosshair and scopes as far as it tells.

## The tool, `mohdemo`

`mohdemo serve [cache file]` stays open for the app, till its stdin closes: a request is a line of
tab-separated fields on stdin, an answer or event is a line of JSON on stdout.
All text is UTF-8; names from demos are Latin-1 inside and converted once, here.
Paths are in the folder opened, as the file system has them.

| Request | Answer |
| --- | --- |
| `open` id folder | `{"id","demos":n}`, then `{"event":"indexed","done","total","failed":[{"path","error"}]}` as it goes |
| `query` id filter... | `{"id","demos":[{"path","date","duration","recorder","levels","rules","server","frags","length","players":[[name,frags]]}],"fraggers":[[name,frags]],"victims":[...],"recorders":[...]}` |
| `clips` id path filter... | `{"id","clips":[{"start","end","view","client","frags":[{"time","killer","victim","weapon"}]}]}` |
| `cancel` | stops indexing |

A filter field is `key=value`, repeatable: `killer`, `victim`, `recorder`,
`search`, `weapon`, `level`, `rules`, `from` (`recorder`, `followed`,
`unshown`), `great`, `short`. A request that can't be answered gets
`{"id","error"}`. `players` are those of a demo that the filter or the search
found; `fraggers` and `victims` are to choose from, so whichever are chosen, and
`recorders` are all of the folder's. `rules` can be `mixed`.

The tool owns its cache (`~/.cache/mohdemo/indexes`), indexes in parallel, one
crash or bad demo never costs another its index, and an entry is fresh when size
and mtime are both equal. `indexed` lists all that failed so far.

## The game

Commands: `demoskip`, `demopause`, `demoround next|prev`, `demoevents <file>`,
`democlips <file>`, `democlip next|prev`, `demovideo <name>`, `stopvideo`,
`demoack <n>`.

A clip list is a text file, a clip a line:

    <start msec> <end msec> <recorded|eyes|behind> <client or -1> <number or 0>

With one, the game plays only the clips, in order, and pauses after the last;
`democlips <file> all` plays the whole demo, the clips only being where
`democlip` goes. A clip with a client films them as it says. With -1, or without
a list, it's whoever the demo shows, as two settings say: `cl_demoRecorderView`
(`recorded`, `behind`) and `cl_demoFollowedView` (`recorded`, `behind`, `eyes`).
Only `cl_demo.cpp` reads them; cgame asks `cgi.DemoView()`.

`demovideo` records what plays; seeks and pauses aren't recorded. Any `clips` of
several demos are one recording session per demo, in one game process.

`demostate.json`, replaced atomically: `ack` (the last `demoack`), `demo`,
`time`, `paused`, `seeking`, `clip` (from 1), `over` (the last clip
has played), `recording`, `frames`, `error` (the last failure, in words). The app never reads the game's log.

## What is shown

- **Views**: as recorded, from a player's eyes, or from behind them; for the
  recorder, the players they followed, and players the demo doesn't show.
- **Hits**: the red flash, view kick and damage direction, for everyone seen from
  their eyes. From the health in the demo; for a player it doesn't show, from
  their pain sounds and the blood that came with them.
- **Health and ammo**: only when the demo has them. Never estimated.
- **Crosshair**: through each shot, from the shooter's aim, their gun's own kick
  and spread (its `viewkick`, `dmbulletspread`, `dmfirespreadmult`).
- **Scope**: the real one when the demo has it. For a player it doesn't show, one
  decided in the index (`DemoShot::scopeTime`) by how near to their aim the shot went,
  from when they stopped running or turning; from their eyes with the crosshair above,
  and from behind by zooming the camera as a spectator sees it (`cg_demoscope 0` turns
  behind-camera zoom off).
- **Hidden**: chat, pickups, comings and goings, what the server told of the bombs
  and their stopwatch, server ads, `"SLOW SERVER"`, middle-of-the-screen messages
  other than round results, the menus and settings a server gave the recorder, and
  the icons over heads, in `cg_demoview.c` and `cl_demo.cpp`.
- **Doors**: by a player the demo doesn't show, those the recorder couldn't see are put
  in, closed, as the level started with them.
- **Guns**: a player the demo has without the gun their body holds gets it back
  (`cg_demoguns.c`), while someone it doesn't show is filmed. Weapons some servers'
  mods hang on players' bodies are hidden (`cg_demoholsters 1` shows them).
- **Clip numbers**: a clip's, from its line in the list, at the bottom of the screen.
- **Skins**: `cg_followedModel` and `cg_followedGermanModel` for whoever is seen from
  behind. With force models, any can be forced: a demo has no server to ask.

## Dropped

Estimated health and ammo, the AVI and Motion JPEG writer, multi-kills in the
console, `loopdemos`, `cg_followplayer`, `demofilter` and `demoonly` (the tool
plans), the old index's migration.

## Checking it

The old project, built next to this one, is the reference: the same events, and
the same clips but where the old one is known to be wrong, over real demos.

## How the view works

`CG_DemoView_Snapshot` rewrites each snapshot that isn't shown as
recorded into what a server sends someone who follows the player shown. From behind,
the playerstate has no one's number (`ENTITYNUM_NONE`), so that everyone is drawn and
heard as another. `CL_HudPlayerState()` is the one the HUD is of. Health the demo
doesn't have is `DEMO_NO_HEALTH`.

Never tried: macOS, the app on a real desktop. Windows is only tested in CI.
