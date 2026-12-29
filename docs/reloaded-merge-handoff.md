# Handoff: Auditing `mohdemo-replay` Before Merging with `MoH-Reloaded`

This document hands off the current state of `fortemoh/mohdemo-replay` (`main`) to a fresh session whose job is to **audit everything thoroughly before deciding what and how to merge into `fortemoh/MoH-Reloaded`**.

> **Guardrail:** Do **not** push anything to `fortemoh/MoH-Reloaded` (`origin`) during the audit. Keep all audit work read-only or on a local branch/PR plan until the user explicitly approves merging or upstreaming.

---

## 1. Repository & Branch Snapshot

- **Replay repo:** `fortemoh/mohdemo-replay`, default branch `main` (HEAD `a166ac8ea`, the only branch; latest release tag is `replay-v1.0.0` at `e9339117f`, which predates the isolation, cleanup, and camera accuracy commits below).
- **Upstream Reloaded repo:** `fortemoh/MoH-Reloaded`, branch `vulkan` (currently at `6bc823632`; `main` is at `779106ca4`).
- **Divergence point (merge-base):** `5acc68d57ba59b9afbcf2c0d09e46b7e06ff3302` (`fix(fgame): Manon's death cry cuts off her cry of pain`).
  - `mohdemo-replay/main` has **78 commits** since `5acc68d57`.
  - `MoH-Reloaded/vulkan` has moved ahead significantly since `5acc68d57` (`git fetch origin` first in the audit session to get the live tip `6bc823632`).
  - Note: upstream commit `05d11e507` (`fix(cgame): set followed player's pm_type in first-person spectating`) was already cherry-picked as `9a8a867c1` on `mohdemo-replay/main`.

---

## 2. Architecture & Isolation Boundary (`BUILD_DEMO_REPLAY`)

The replay system was explicitly refactored so `MoH-Reloaded` can carry it with **zero runtime or `.bss` overhead when disabled** — or remove it cleanly later without untangling core engine code:

- **CMake option:** `-DBUILD_DEMO_REPLAY=ON|OFF` (default `ON`, defined in `CMakeLists.txt`).
  - When `OFF`:
    - `code/demo/` (`demo_lib`, `mohdemo`), `code/client/cl_demo.cpp`, `code/client/cl_video.cpp`, `code/cgame/cg_demo*.c`, and demo/replay tests are not compiled or linked.
    - Engine boundary headers (`code/cgame/cg_demo.h`, `code/client/cl_demo.h`, `code/client/cl_video.h`) compile down to `static inline` no-op stubs.
    - Stock `CL_PlayDemo_f` (`demo <name>`) is preserved in `code/client/cl_main.cpp`.
    - Only the 27 stock unit tests build and run.
  - When `ON`:
    - Static demo `.bss` footprint was reduced to ~652 bytes (replaced the old 5.6 MiB static `clientActive_t` in `CL_DemoClearState` with `std::make_unique`, and dropped the static `playerState_t` in `CL_DemoMessage`).
    - All 38 unit tests build and run (27 stock + 4 C++ `code/demo` + 7 Python `replay/` tests).
- **Design reference:** See [`docs/replay-design.md`](replay-design.md) for module responsibilities, IPC protocol (`mohdemo serve`, `com_pipefile`, `demostate.json`), clip list format, and view architecture. (Note: the last line of `replay-design.md` still says "Never tried: macOS, Windows..." from the original rewrite; Windows builds, tests, and installers are now implemented and green in CI.)

---

## 3. Complete Footprint Outside Dedicated Replay Directories

Dedicated directories/files owned exclusively by demo replay:
- `code/demo/` — demo parser/indexer/planner library, `mohdemo` CLI, Win32 helpers (`demo_win.h`), unit tests
- `replay/` — PySide6 GUI, job queue, FFmpeg recorder wrapper, tests
- `packaging/` — Windows Inno Setup / PyInstaller & Linux AppImage / desktop installers
- `.github/workflows/replay-release.yml` — tag-triggered (`replay-v*`) release builder
- `code/cgame/cg_demo.h`, `cg_demojump.c`, `cg_demoview.c`, `cg_demoguns.c`, `cg_demoaim.c`
- `code/client/cl_demo.h`, `cl_demo.cpp`, `cl_video.h`, `cl_video.cpp`

Core engine files touched since merge-base `5acc68d57` (51 files total, `+962 / -232` lines):

### A. Fixes worth considering for `MoH-Reloaded` proper (even with `BUILD_DEMO_REPLAY=OFF`)
Audit these first — they fix real bugs in live play, camera smoothness, or Windows builds:
1. **`code/cgame/cg_followeyes.c`** (`+285 / -93` overall, mixed live-play fixes + demo hooks):
   - *Live-play bug fix:* Stock MoHAA servers leave an unspawned spectator's `ps->clientNum` at `0` while `PMF_SPECTATING | PMF_CAMERA_VIEW` is set. Previously `CG_FollowEyes_Snapshot` falsely tripped `fe.serverMode = qtrue` (`ps->clientNum != cg.clientNum`) and refused to activate client-side first-person spectating (`cg_spectatefirstperson`) until the spectator spawned; `CG_FollowEyes_PlayerState` also falsely returned non-NULL on unspawned 3rd-person/free spectators.
   - *Missing-skin crash/fallback fix:* `CG_FollowEyes_BodyTiki()` falls back to the default player model when a player's custom skin isn't installed locally, used across all 6 body-tiki lookups.
   - *Shared helper:* `CG_FollowEyes_InitEntity()` for `Level::AllocEdict` entity defaults (shared with `cg_demoguns.c`).
   - *Demo-specific parts inside `cg_followeyes.c`:* `FE_Wanted` calling `CG_DemoFollowEyes`, `CG_FollowEyes_Blood` / `FE_Damage` for `DEMO_NO_HEALTH`, and exposing `CG_FollowEyes_Player` / `CG_FollowEyes_Weapon` / `CG_FollowEyes_OnTurret` / `CG_FollowEyes_ModelArg`. **Audit question:** Should the demo-only blood/pain fallback stay behind `#ifdef BUILD_DEMO_REPLAY` or is it clean as-is?
2. **`code/cgame/cg_predict.c`** (1 line): `CG_InterpolatePlayerStateCamera()` uses `cg.frameInterpolation` instead of integer `(cg.time - prev->serverTime) / (next->serverTime - prev->serverTime)` for sub-millisecond camera and zoom FOV interpolation.
3. **`code/qcommon/msg.cpp`** (`+14 / -3`): Bounds-checks `lc > numFields` in delta entity/playerstate readers (marks overread cleanly instead of `Com_Error` / `assert` on truncated/corrupt demo packets).
4. **`code/cgame/tests/test_self_predict.cpp` & `test_stufftext_filter.cpp`**: Windows MSVC Debug fixes (heap-allocating large test structs to avoid stack overflow; stubbing `Z_TagMallocDebug`).

### B. Engine boundary hooks supporting `BUILD_DEMO_REPLAY`
Audit each of these for cleanliness, zero live-play side effects, and whether anything should be further guarded by `#ifdef BUILD_DEMO_REPLAY`:
- **Build & tests:** `CMakeLists.txt`, `LAYOUT.md`, `cmake/basegame.cmake`, `cmake/client.cmake`, `cmake/demo.cmake`, `cmake/tests/{all,demo,replay}.cmake`, `.github/workflows/unit-testing.yml`, `.github/workflows/branches-build.yml` (auto-`dev` prerelease jobs were removed on `mohdemo-replay`).
- **Vulkan renderer readback & offscreen/hidden recording:**
  - `code/renderervk/tr_init.c`, `tr_cmds.c`, `tr_local.h`, `vk.c`, `vk.h`, `code/renderercommon/tr_public.h` — async GPU readback writer thread so `RE_TakeVideoFrame` delivers frames directly to `CL_VideoWriteFrame` without stalling or dropping frames (`26d8de1d2`, `38734651c`, `950a422cd`).
  - `code/sdl/sdl_vkimp.c` — hidden/borderless window support (`r_hidden`, `r_noborder`, `in_nograb`) for headless Windows recording.
  - **Audit question:** Check whether the readback writer thread and `r_hidden` in `renderervk`/`sdl_vkimp.c` have zero cost when not recording, and whether any of it should be `#ifdef BUILD_DEMO_REPLAY` or kept generally useful in Reloaded.
- **Audio mixer gating (Omaha sound backend):**
  - `code/client/omaha/snd_omaha.cpp` (`localNum = s_iListenerNumber` when `clc.demoplaying`), `snd_render_omaha.cpp`, `snd_renderer.h` (`S_Omaha_HoldMix`, `S_Omaha_MixFormat`, `S_Omaha_Mix` for deterministic offline audio capture during `demovideo`).
- **Win32 named pipe for `com_pipefile`:**
  - `code/sys/sys_win32.c` (`+143`), `code/qcommon/common.c` (`+18`), `code/qcommon/qcommon.h` (`+8`) — Windows parity for Unix `com_pipefile` FIFO (`Sys_PipeCreate`/`Read`/`Close`).
- **Client hooks (`// Replay:`):**
  - `code/client/cl_main.cpp`, `cl_parse.cpp`, `cl_scrn.cpp`, `cl_cgame.cpp`, `cl_ui.cpp`, `cl_uicomp.cpp`, `cl_uiextras.{cpp,h}`, `cl_uistd.cpp`, `client.h` — demo frame stepping, `CL_HudPlayerState()`, `CL_DemoDeadThisRound()` HUD alive-count accuracy after seeks, centerprint/HUD filtering, `CL_DemoDrawNumber()`.
- **CGame hooks (`// Replay:`):**
  - `code/cgame/cg_main.c`, `cg_local.h`, `cg_public.h`, `cg_snapshot.c`, `cg_view.c`, `cg_servercmds.c`, `cg_drawtools.cpp`, `cg_modelanim.c`, `cg_viewmodelanim.c`, `cg_viewkick.{c,h}` (`CG_ViewKick_At`), `cg_parsemsg.{cpp,h}` (`CG_ClearBulletEffects`, `CG_FollowEyes_Blood`), `cg_specialfx.{cpp,h}` (`CG_ClearPendingEffects`).

---

## 4. Known Overlap With Upstream `MoH-Reloaded/vulkan`

Between merge-base `5acc68d57` and local `origin/vulkan` (`c85fc93b5`; live upstream tip is `6bc823632`), **at least 16 files** were modified on both sides and will need careful conflict/semantic review after `git fetch origin`:

| Area | Overlapping files | Notable upstream commits to check |
| --- | --- | --- |
| Build | `cmake/basegame.cmake`, `cmake/tests/all.cmake` | — |
| CGame | `cg_followeyes.c`, `cg_local.h`, `cg_main.c`, `cg_predict.c`, `cg_servercmds.c`, `tests/test_self_predict.cpp` | `77a441714` / `5289a9253` / `cd80d03c2` / `f5e27f85c` (prediction cache), `05d11e507` (already cherry-picked as `9a8a867c1`) |
| Client / Audio | `cl_cgame.cpp`, `client.h`, `cl_uicomp.cpp`, `omaha/snd_omaha.cpp`, `qcommon/common.c` | `9b3f4beed` (frame rate cap pacing), `e667b3dda` (map preload), `4c7339e6e` / `16b8c672f` (HUD radar/shapes) |
| Vulkan | `renderervk/tr_init.c`, `tr_local.h`, `vk.c` | `6a8b751f4`, `b4d5a7be9`, `54551fd24`, `828547fe6` (render thread, frame memory, fullscreen recovery) |

---

## 5. Recent Commits Already Completed & Verified

The latest commits on `mohdemo-replay/main` (all passing Linux + Windows CI `Unit Tests` and `Builds`):
- `a166ac8ea` — Behind-camera unscope aim fade-out threshold (`cg_fov->value - 0.5f`), Reloaded `SVF_VIEWCLIENT` watch indexing in `DemoReader::ShownBy`, and `extern "C"` warning fix in `demo_standalone.cpp`.
- `4c133673c` — Camera accuracy fixes (sub-ms `CG_InterpolatePlayerStateCamera`, crouch-walk `CROUCH_RUN_MAXS_Z`, PVS-drop velocity/B-spline preservation, stock behind-camera trace start `maxs[2] - 2` + `behindViewHeight` easing, smooth `CG_DemoAim` firing + FPS-independent `KICK_SHOWN`, turret aim `EF_PLAYER_ARTILLERY`), unspawned stock-server spectator `ps.clientNum == 0` fix, and `CG_FollowEyes_BodyTiki`/`InitEntity` deduplication.
- `d3384fd0a` — Removed auto-`dev` prerelease jobs from `.github/workflows/branches-build.yml`.
- `77ea815f0` — Deduplicated Win32 helpers (`code/demo/demo_win.h`), trimmed `#else` stubs, removed redundant scans/buffers, fixed `os.scandir` close in `replay/recorder.py`.
- `dd9157466` — Isolated demo replay behind `-DBUILD_DEMO_REPLAY=ON/OFF`, removed 5.6 MiB static `.bss` buffer.
- `b39e5c068` — Dropped word censoring and simplified cross-platform engine/replay code.

---

## 6. Suggested Audit Checklist for the Fresh Session

1. **Fetch live upstream:** `git fetch origin` and re-compute the exact overlap against live `origin/vulkan` (`6bc823632`) and `origin/main` (`779106ca4`).
2. **Audit core engine diff line-by-line:** Inspect `git diff 5acc68d57..HEAD` across the 51 non-demo files above. Verify:
   - Zero unintended behavior changes when `clc.demoplaying == qfalse` / `cg.demoPlayback == qfalse`.
   - Zero leaks of replay code when `-DBUILD_DEMO_REPLAY=OFF` (check whether `cg_followeyes.c` blood/pain fallback, `cl_uicomp.cpp` `CL_DemoDeadThisRound`, `renderervk` readback thread, `snd_render_omaha.cpp` `HoldMix`, or `sys_win32.c` named pipe need tighter `#ifdef BUILD_DEMO_REPLAY` guards or should be general Reloaded features).
   - No stale Reloaded API mismatches (especially Vulkan frame/readback changes and prediction cache changes on `origin/vulkan`).
3. **Audit `code/demo/` and `replay/`:** Check for any remaining edge cases in demo indexing/planning, clip recording, Windows path/process handling, and GUI settings.
4. **Decide merge strategy with the user:**
   - **Option A (Full merge into `MoH-Reloaded`):** Rebase/merge onto live `MoH-Reloaded/vulkan` with `-DBUILD_DEMO_REPLAY=OFF` as default for normal game builds and `ON` for replay builds.
   - **Option B (Split upstream + standalone):** Upstream only the clean live-play fixes (`cg_followeyes.c`, `cg_predict.c`, `msg.cpp`, Windows test fixes) to `MoH-Reloaded/vulkan`, and rebase `mohdemo-replay` cleanly on top of live `MoH-Reloaded/vulkan` as a thin downstream fork.
5. **Verify both build matrices before any push:**
   - `-DBUILD_DEMO_REPLAY=ON` (all 38 tests + real demo clip renders in `eyes` and `behind` views).
   - `-DBUILD_DEMO_REPLAY=OFF` (all stock tests + clean live-play build).
