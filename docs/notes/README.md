# J-Stars Victory VS+ — ps3recomp port notes

Notes from the static-recompilation port of **J-Stars Victory VS+** (BLUS31519, US disc) with
**ps3recomp v0.15.0** plus local changes (originally the branch `jstars-port`). Many dated notes below were written on that v0.15 port; paths such as `jstars/port/...` or `jstars/toolkit/...` in them refer to the git tag `legacy-v15`, which holds that tree. The port in the tree now is `installer/port` on v0.19.0. Written so the work can
be resumed without rediscovering anything.

## Where it stands (2026-10-30)

The game plays from start to finish on PC: opening movie with sound, every Main Menu mode, fights at
~29-30 real frames/s on every tested map (CPU_PROFILE §42; 4K 28.4 f/s, FINDINGS "Higher resolution"),
music and sound effects (FINDINGS "Audio"), skill effects and shadows fixed. Render size 720p / 1440p / 4K
(RES_SCALE 1/2/3), fullscreen, keyboard / keyboard & mouse / controller (DualSense) input, fight HUD size,
point-and-click main menu, Exit Game in Options, 2 players. A Training mode was added (TRAINING_MODE.md, FINDINGS "Training mode step 3"); a few cases are still untested, listed in TRAINING_MODE.md.
What changed, how it was tested and the evidence: table at the top of STATUS.md. History: STATUS.md.

## Start here

| File | What is in it |
|---|---|
| [STATUS.md](STATUS.md) | "Right now" on top, the table of recent changes with their tests and evidence, then the dated log |
| [FINDINGS.md](FINDINGS.md) | Every problem: symptom → root cause → fix → files (newest at the end) |
| [SETUP.md](SETUP.md) | What the build step does, how to run it by hand, the launcher and its environment variables |

## Topic notes

| File | What is in it |
|---|---|
| [CPU_PROFILE.md](CPU_PROFILE.md) | Speed work: profiles, A/B runs, every speed switch (§1-§43) |
| [AUDIO.md](AUDIO.md) | How sound was fixed (CRI SPU jobs, SPURS_CTX_PAD, AUDIO_NBLOCK, CRI_LEAD) |
| [VFX.md](VFX.md) | Skill effects / beams (SPURS job stack gap fix) |
| [SHADOWS_ENV.md](SHADOWS_ENV.md) | Environment shadow flicker (fixed by ZPASS_LOD0) |
| [RESOLUTION.md](RESOLUTION.md) | 4K plan (done: RES_SCALE) |
| [LAUNCHER.md](LAUNCHER.md) | `J-Stars Launcher.exe`: settings file, key bindings, tests |
| [RECOMPLAUNCHER.md](RECOMPLAUNCHER.md) | `recomplauncher.json` in the portable zip: inputs, setup step, data folder, settings; not yet run in RecompLauncher |
| [TRAINING_MODE.md](TRAINING_MODE.md) | Training mode design and build steps. Training settings menu in the pause menu (Unlimited Stamina, Free Camera, Hide HUD). Time limit lock on Stage select |
| [FREEZE_FIX.md](FREEZE_FIX.md) | Fight freeze: cause (counter overflow) and fix |
| [TEST_FIGHT.md](TEST_FIGHT.md) | `Test Fight.bat`: open the game straight into a Training match with chosen fighters and stage, about 72 s from launch. How to use it, timings, what it can't skip |
| [COLOR_EXPOSURE.md](COLOR_EXPOSURE.md) | Brightness / glare study (parked until near the end) |
| [STAGES.md](STAGES.md), [STAGE_PLAN.md](STAGE_PLAN.md), [STAGE_TEXTURES.md](STAGE_TEXTURES.md) | Per-stage rendering checks |
| [PALE_TEXTURES.md](PALE_TEXTURES.md), [GREEN_SURFACE.md](GREEN_SURFACE.md) | Early texture bugs (solved) |
| [TEXTURE_PACKS.md](TEXTURE_PACKS.md) | Texture replacement / upscaling ideas (open) |
| [DLSS.md](DLSS.md), [UPSCALERS.md](UPSCALERS.md), [FPS_60.md](FPS_60.md) | Upscaling and >30 fps answers |
| [GAME_INTERNALS.md](GAME_INTERNALS.md) | The game's own architecture: job system, fibers, file server, CRI, addresses |
| [GAME_MAP.md](GAME_MAP.md) | Index of the game's data files, triggers and main functions, each marked tested or read-only |
| [WHAT_STARTS_A_SPECIAL.md](WHAT_STARTS_A_SPECIAL.md) | How a button press becomes a special move: the request chain, the move graph file, Jotaro's second actor |
| [DEBUGGING.md](DEBUGGING.md) | How problems were found: tools, env vars, debug console |
| [FAKED_IMPORTS.md](FAKED_IMPORTS.md) | Faked / missing imports |
| [UNUSED_CONTENT.md](UNUSED_CONTENT.md) | Search for unused fighters, moves, stages and menus in the game data; the map99 test stage and the Tokyo Game Show character select |
| [PLAYABLE_EXTRA_CHARACTERS.md](PLAYABLE_EXTRA_CHARACTERS.md) | Can Jotaro, Dio, Dai or Asakura Yoh be made playable? What is on the disc and what a borrowed body does |
| [RUNTIME_BUGS.md](RUNTIME_BUGS.md) | Early toolkit bugs (written 10-19; the full set of toolkit changes is `jstars/toolkit/ps3recomp-local.patch`) |
| [REUSABLE.md](REUSABLE.md) | What carries over to the next game |
| [CARDS.md](CARDS.md) | The 276 cards: where the names and the save bits are, how many exist per character, how the save was checked |
| [UPGRADE_0.17.md](UPGRADE_0.17.md), [UPGRADE_0.18.md](UPGRADE_0.18.md) | Upstream toolkit upgrade surveys (decision: stay on v0.15.0) |
| [RPCS3_COMPARISON.md](RPCS3_COMPARISON.md), [RPCS3_BEAM_READ.md](RPCS3_BEAM_READ.md) | RPCS3 reference captures (`docs/archive/jstars-notes/reference/rpcs3/`) |
| [docs/archive/jstars-notes/tools/README.md](../archive/jstars-notes/tools/README.md) | RSX_CAP capture helper scripts |
| [docs/archive/jstars-notes/patches/](../archive/jstars-notes/patches/) | Write-ups of single experiments as diffs (against the branch of that day, **not** a build recipe; the real changes are in `jstars/toolkit/ps3recomp-local.patch`) |

Last updated: 2026-11-05 (Training notes and launcher FPS counter added).
