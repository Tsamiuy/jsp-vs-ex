# Layers and entry points

How the pieces sit on each other, from setup on the player's PC down to the lifted game code, and where control enters
each one. Conventions: [README.md](README.md#how-to-read-it).

## 1. Layer diagram

```mermaid
flowchart TD
  subgraph L0["L0 install time (player PC)"]
    ISS["installer/jsp.iss (Inno Setup)<br/>wizard, RPCS3 page, BuildSettings"]
    FR["installer/tools/firstrun.py<br/>checks, lift, spu, build, place"]
    TK["installer/tools/export_toolkit.py<br/>(when the installer is made: pin + patches)"]
  end
  subgraph L1["L1 launchers"]
    CS["jsp-settings.exe<br/>launcher/JStarsLauncher.cs (settings window)"]
    CS19["launcher/JStarsLauncher19.cs<br/>(development launcher, starts jsp.exe itself)"]
    LC["jsp-launcher.exe<br/>installer/launcher/launcher.c"]
  end
  subgraph L2["L2 jsp.exe startup"]
    TLS["TLS callback<br/>jsp_thread_registry.cpp"]
    SC["static constructors<br/>jsp_online, jsp_net_game EnvInit, feat_3v3"]
    MAIN["main.cpp main()"]
  end
  subgraph L3["L3 game glue (installer/port/jsp)"]
    G1["render and RSX glue"]
    G2["audio, sysutil, HLE overrides"]
    G3["input"]
    G4["save, unlock, roster"]
    G5["menus, Port Settings, 3v3, settings"]
    G6["mods"]
    G7["game's own online + net probe"]
    G8["rollback (opt-in, JSP_ROLLBACK=1)"]
  end
  subgraph L4["L4 ps3recomp v0.19.0 runtime + 205 patches"]
    RT["runtime/ppu (loader, HLE, fs, sysprx)<br/>runtime/syscalls (lv2)<br/>runtime/spu"]
    LIBS["libs/* (cellGcmSys + rsx_d3d12_backend, cellAudio, cellPad,<br/>cellSpurs, cellFs, np_psnr ...)"]
  end
  subgraph L5["L5 lifted code (made on the player PC, never in git)"]
    PPU["build/recompiled: ppu_recomp.h, ppu_recomp_*.cpp,<br/>function table, fn-hook and insn-patch wrappers"]
    SPU["build/spu/&lt;job&gt;/spu_recomp.c + spu_workloads.c<br/>(18 JOBCRT jobs)"]
  end
  ISS --> FR
  TK -. "patched toolkit in the payload" .-> FR
  FR -->|"paths.txt, game/jsp.exe"| LC
  ISS -->|"shortcut (when the settings window built)"| CS
  CS -->|"Start Game"| LC
  CS19 -->|"starts jsp.exe"| MAIN
  LC -->|"CreateProcess jsp.exe EBOOT.elf + env"| TLS --> SC --> MAIN
  MAIN --> L3
  MAIN --> RT
  L3 -->|"hook globals, ps3_hle_register_ctx, ppu_register_function"| L4
  L4 --> L5
  L5 -->|"fn-hook enter/leave symbols"| L3
  L5 -->|"HLE import stubs, syscalls"| L4
```

## 2. Layers

### L0 Setup and first run (Inno Setup, Python)

- `installer/jsp.iss`: the shortcuts open `jsp-settings.exe` when it was built, else `jsp-launcher.exe` (`:101-108`). The settings
  window is compiled from `tools/jsp-settings.cs` (a copy of `launcher/JStarsLauncher.cs`) with the C# compiler that comes with
  Windows. After the copy, `RunBuildStep` runs the bundled Python on `firstrun.py` (`:872-916`).
- `installer/tools/firstrun.py`: steps `checks, lift, spu, build, place` (`:78`).
  - `step_lift` (`:693`): `ppu_loader.py`, `find_functions.py`, `ppu_lifter.py` with `--insn-patches lift_insn_patches.json`
    (US only) and `--fn-hooks` (the LOD and game hook manifests merged), then stamps and verifies the LOD hooks (`lod_hooks.py`).
  - `step_spu` (`:732`): `lift_jobs.py` lifts the JOBCRT jobs into `build/spu`.
  - `step_build` (`:841`): CMake and Ninja with the bundled llvm-mingw, giving `build/port/jsp.exe`.
  - `step_place` (`:864`): copies the exe and the player's `EBOOT.elf` into `game/` and writes `paths.txt` (`PS3_VFS_ROOT`,
    `PS3_HDD0_ROOT`, `PS3_DEV_FLASH`, `PS3_TITLE`, `PS3_VERBOSE=0`, `EXE`, `ELF`; `:885-889`).
- `installer/tools/export_toolkit.py`: when the installer is made, `git archive` of the pinned toolkit, then every
  `installer/port/patches/*.patch` in name order.
- More in [build-and-test.md](build-and-test.md#1-player-build).

### L1 Launchers

- `installer/launcher/launcher.c` (`jsp-launcher.exe`, `WinMain` `:280`): reads `paths.txt`, picks one settings file
  (`--settings`, the data folder of `paths.txt` `JSP_DATA_DIR` (RecompLauncher), `settings_here.txt`, install folder, `%APPDATA%`; rules in the header and in
  [installer/README.md](../../installer/README.md#settings-which-file-wins)), turns every `KEY=VALUE` into an environment variable,
  sets `JSP_SETTINGS_FILE`, `JSP_MODS_DIR` and `JSP_MODS_LIST`, optionally boosts the CPU, then starts `game\<EXE> game\<ELF>` in
  `game\run` with stdout and stderr in `play_stdout.txt` and `play_stderr.txt` (`:352`).
- `launcher/JStarsLauncher.cs` (WinForms, `Main` `:36`): the settings window. In an installed tree it hands the start to
  `jsp-launcher.exe`; only a hand-built tree starts the game itself (`:1935`).
- `launcher/JStarsLauncher19.cs`: the development launcher (not shipped). Starts `jsp.exe "<elf>" --disc --hdd0 --flash` with the
  `PS3_*` variables, `JSP_SETTINGS_FILE` and `JSP_UNLOCK_ALL` (`:1878-1907`).
- The settings file format is shared with the game: `jsp/jsp_settings.h` holds the key table; `installer/tools/settings_test.cpp`
  compares it with both launchers.

### L2 jsp.exe startup

From process start to `ppu_run`; see [section 4](#4-startup-sequence). The order is fixed by the Windows loader and `main.cpp`.
The order of static constructors across files is not, which `jsp/jsp_net_game.cpp:139-171` handles with a two-party rendezvous.

### L3 Game glue (`installer/port/jsp/`)

The built list is `jsp/CMakeLists.txt:221-270` (`add_executable`); the toolkit hooks each file uses are in [patches.md](patches.md).
Every file directly in `installer/port/jsp/` is named in one of the tables below.

Startup and registration

| File | Purpose |
|---|---|
| `main.cpp` | Entry point: guest memory reservation, ELF load, VFS / hdd0 / flash mapping, title id from PARAM.SFO, registration order, the frame-clock thread (vblank, flip, present, FIFO drain), `ppu_run` |
| `jsp_cpu_check.c` | The processor check before anything else runs: a message on a processor without AVX2 and FMA (built without them) |
| `stubs.cpp` | `ps3_load_prx_modules()` (`:48-62`) calls every `jsp_register_*` in a fixed order, which is also the hook chaining order |
| `jsp_region.h` | Which disc the exe is lifted from: `JSP_US_CODE` (compile time, from `JSP_GAME_REGION`) and `jsp_game_is_us()` (run time). The US-only features (fixed US 1.00 addresses) are compiled out or not installed on the EU disc and log `JSP_NOT_THIS_DISC` |
| `jsp_hook_chain.h` | `install_with()`: chains several wrappers on one guest address through `ppu_register_function` (the toolkit keeps one function per address) |
| `jsp_hle.cpp` | HLE overrides (UCS2toUTF8, cellNetCtlGetState, BGM status, cellAudioGetPortConfig, cellGameDataCheck; `:320-328`), the thread-dump and screenshot-at-flip diagnostic threads, function tracing |
| `jsp_jobqueue.cpp` | cellSpursJq Port2 job-queue HLE (8 NIDs, `:94-103`) |
| `jsp_sysutil.cpp` | cellSearch / cellMusic stand-ins (`:142-159`) |
| `jsp_lod_lifetime.cpp`, `jsp_lod_lifetime.h` | Binds the loaded ELF buffer (SHA-256) so the verified LOD entry hooks act only for the program they were lifted for (`g_ppu_image_load_hook`) |
| `lod_hooks.py`, `lift_lod_hooks.json` | Plan, verify and stamp the 3 LOD hooks (`0x003955B4`, `0x0039595C`, `0x003959C8`) at lift and configure time (`CMakeLists.txt:79-100`) |
| `jsp_build_id.cmake` | Rollback build id and pipeline-cache stamp, computed from the sources at configure time |
| `CMakeLists.txt` | The `jsp` target, the toolkit runtime, the lifted PPU and SPU sources, GekkoNet; see [build-and-test.md](build-and-test.md#13-what-cmake-builds-installerportjspcmakeliststxt) |
| `lift_game_hooks.json`, `lift_insn_patches.json` | The lift-time hook and instruction-patch manifests (section 3, lift-time hooks) |

Rendering

| File | Purpose |
|---|---|
| `jsp_game.cpp` | The large game file: PC text through `g_spu_put_hook_img`, Exit Game, texture patch hook, the finished-frame hooks (`g_rsx_copy_rects`, `stamp`, `tint_rects`, `cutout`, `ui_scale`, `aa_mode`), FPS counter, HUD size, menus with mouse and arrows, Training and Impossible modes, the Training readout (`g_readout`, `:1080`; fed at `:2852` and `:2937`, drawn at `:2995`), free camera, LOD hook bodies (`:4533-4545`); registration `jsp_register_game_overrides` (`:4553`) |
| `jsp_train_readout.h` | Pure: the Training readout's state, text and layout (last hit damage, combo, both fighters' health and Stamina; on unless `TRAINING_READOUT=0`); it ignores rollback re-run ticks (`jsp_stepper_in_replay`) and yields the shared overlay layer (`layer_step`) |
| `jsp_overlay_api.h` | Declarations of the present-time RGBA overlay and the menu-label switches (toolkit 2516-2518) |
| `jsp_version_line.h` | Pure: which version line the main menu shows |
| `mp_pic_<lang>.inc` (lang en, es, fr, de, it; packed, 0.6 MB together), `jsp_mp_pack.h` (the unpacker) | Generated pictures (row labels, title, watermark) for the two-page main menu, included by `feat_menu_pages.cpp` |
| `exit_label_dark.inc`, `exit_label_light.inc` | Generated label art for Exit Game, included by `jsp_game.cpp` |
| `jsp_session_startup.cpp` | Reports the two-thread drawing state (toolkit 7904) as startup evidence for the rollback session |
| `jsp_hdtex.cpp` | HD textures (off unless `HD_TEXTURES=1`): opens the disc-locked pack in `<install>\hdtex\` on a thread at boot and hands it to the toolkit's loader (`g_hdtex_provider`, toolkit 7996); display only, local to this PC (`jsp_session_registry.h`) |
| `jsp_hdpak.h` | Pure: the HD texture pack format, its disc key (from the disc's art archives) and the status line `jsp-launcher.exe --hdtex-status` prints; host test `hdpak_test.cpp` |

Audio has no glue file of its own: defaults in `main.cpp:642-647` (`AUDIO_NBLOCK=16`, `CRI_LEAD=12`, `VDEC_ALPHA=255`),
`cellAudioGetPortConfig` in `jsp_hle.cpp`, cellMusic in `jsp_sysutil.cpp`, the rest in toolkit patches 3001-3004 and 3900.

Input

| File | Purpose |
|---|---|
| `jsp_game.cpp` | `g_cellpad_filter = game_pad_filter`, `g_cellpad_rstick_filter`, the `g_pad_*` menu and mouse switches (`:4574-4582`; toolkit 6500, 6501) |
| `jsp_port_menu.cpp` | Chains a pad filter behind the one from `jsp_game.cpp`, and the join notice (`g_pad_join_notify`, toolkit 7908) |
| `jsp_autopilot.cpp` | Test only (`AUTO_FIGHT`, `AUTO_MENU`): drives the pad through `g_ppu_icall_hook` and `g_cellpad_filter` (see [open findings](README.md#open-findings)) |
| `jsp_step_input.h` | Pure: the canonical per-tick input for rollback |

Save, unlock, roster

| File | Purpose |
|---|---|
| `jsp_unlock.cpp` | Opt-in `JSP_UNLOCK_ALL`: edits the in-memory save; wraps the save-update function `0x0014E898` (`:155-163`) |
| `jsp_roster.cpp` | Opt-in roster mod: adds fighters on character select (`:165-201`) |
| `feat_skip_logos.cpp`, `jsp_skip_logos.h` | Opt-in `SKIP_LOGOS`: the boot logo list without the four company logos (the copyright notice stays); wraps the list builder `0x00143A84` |
| `feat_ko_window.cpp`, `feat_box_shapes.cpp` | The "KOs to win" and Turbo windows on Free Battle's Stage Select (`KO_WINDOW=0` for the L1 / R1 line, `TURBO_WINDOW=0` for the Turbo Mode row instead of its window); offline only |
| `feat_team_lives.cpp` | Lives in Free Battle: the KOs window counts lives instead (L1 / R1); offline only |
| `feat_turbo.cpp` | Turbo Mode: attacks that connect cancel into other moves (Stage Select's window, a Training row; `TURBO=0` off); offline only |
| `feat_ffa.cpp`, `feat_ffa_*.cpp` | Free For All, a row of the Battle Modes page (`FFA=0` off): the rules in `feat_ffa.cpp`, one file each for the KO bars, the Burst gauge, labels, the VS screen, start places, results, watching and the victory scene; offline only |
| `feat_four_supports*.cpp`, `jsp_unit_build.cpp` | Free For All with four players: a Support for each of them, and the unit built into the match for it |
| `feat_fps_probe.cpp` | The experimental 60 FPS mode (`FPS_60=1`, off by default, offline only) and the probes it was built with |
| `main.cpp:680-698` | `PS3_GAMEDATA_ROOT` (default `<hdd0>_gamedata`) and the `/dev_hdd0`, `/dev_flash` mappings |

Menus and settings

| File | Purpose |
|---|---|
| `jsp_port_menu_model.h` | Pure: the Port Settings page's state machine (`jpm::Menu`) and its two OS-side interfaces (`jpm::Backend`, `jpm::SettingsIO`), moved out of `jsp_port_menu.cpp` unchanged; no guest memory, drawing or OS calls; host tests `port_menu_test.sh`, `net_online_test.sh` |
| `jsp_port_menu.cpp` | The in-game Port Settings page (US 1.00 only, checked at `0x001E71C0`); wraps `0x001E0830` (build Options) and `0x001E7238` (panel update); sets `g_port_menu_six_rows` for the instruction patch |
| `jsp_settings.cpp`, `jsp_settings.h` | Settings file read and atomic write, live values (`jsp_setting_get`), change counter; the rollback session layer sits on top |
| `feat_menu_pages.cpp` | Two-page main menu (on by default, `MENU_PAGES=0` off) |
| `feat_3v3.cpp` | 3v3 Free Battle (on with the menu, `SIX=0` off): 93 lift-hook bodies, the team-size window, six fighters |
| `jsp_training.cpp` | Not built (absent from `CMakeLists.txt:221-254`; an earlier version) |
| `jsp_menu_lang.h` | Pure: the two-page Main Menu's language and the gate that keeps it to the languages that have all its text (`menu_lang_test.sh`) |
| `feat_arcade_coop.cpp` | Arcade for two players (on by default, `ARC_COOP=0` off): the 1 Player / 2 Players window, both players on one team; nothing in a rollback run |
| `feat_model_preview.cpp` | The Gallery's model viewer on the 1 Player Character Select (off unless `MODEL_PREVIEW=1`) |
| `jsp_safemode.h` | Pure: the safe mode of an automatic resolution (`RES_SCALE_AUTO=1`): the step down, its watch and the settings file edit; glue in `jsp_port_menu.cpp`, host test `safemode_test.sh` |

Menus in the game's own art

| File | Purpose |
|---|---|
| `jsp_pick_art.h` | Pure: reads the game's menu art, system font and menu words from the player's installed archives at run time (nothing of the game is stored in the repository) |
| `jsp_pick_skin.h` | The painter the port's menus draw with: panels, row band, gold cursor, button glyphs and text in the game's art, into an RGBA picture the overlay draws |
| `jsp_label_face.h` | The game's heavy italic menu lettering as a font, cut from the game's own menu words at run time (`label_face_test.sh`) |
| `jsp_train_skin.h` | The Training menu's model and painter (Style A), the Ghost Workshop and Quick Select pages, and the Battle Modes page's Training Mode label (`train_skin_test.sh`) |
| `jsp_ui_draw.h`, `jsp_ui_text.h` | Pure, not called yet: the online menu pages' drawing primitives (anti-aliased shapes, gradients, shadows, halftone, blits) and the heavy italic text, on `jpskin::Canvas` (`ui_skin_test.sh`) |
| `jsp_online_art.h`, `jsp_ui_backdrop.h` | Pure, not called yet: reads the game's online menu art from the player's installed archives into memory with a flat-shape fallback, and composes and caches the online pages' manga-page backdrop on a worker thread (`ui_skin_test.sh`) |
| `jsp_online_rooms.h`, `jsp_online_roomdata.h`, `jsp_online_roomdata.cpp` | The online menus' room data over toolkit 7943. `jsp_online_rooms.h` is pure: the ROOM_LIST parse, the room tag (`jor::make_advert`, `jor::parse_advert`), the netcode label per room, the list model (`jor::RoomList`: pages, pacing, lost answers, staleness) and the ping text (`online_rooms_test.sh`). `jsp_online_roomdata.cpp` registers the tag provider at start (`jsp_room_advert`, off unless `JSP_ROOM_ADVERT=1`) and polls the list (`jrd::poll`, `JSP_ROOM_LIST=0` off, never during a fight); nothing calls `poll` yet, so no list request is sent (`online_roomdata_test.sh`) |

Training, Quick Select and Ghost Training (offline only: each returns in an online or rollback session)

| File | Purpose |
|---|---|
| `feat_training_menu.cpp` | The two-window Training pause menu (off unless `REMASTER_MENUS=1`, the "Remastered menus" box; off or `TRAIN_MENU=0`: the game's own pause menu with its Training settings row): categories, rows, the Skill table and Yes / No box over the right window |
| `feat_training_opts.cpp` | Training options (on by default, `TRAIN_OPTS=0` off): Infinite Support, Infinite Victory Burst, CPU options, position resets, no fighter intros (`TRAIN_NOINTRO`) |
| `feat_training_swap.cpp` | Quick Select (on by default, `TRAIN_SWAP=0` hidden): new fighters, Supports and stage, and the new fight without Character Select |
| `feat_ghost_training.cpp` | Ghost Training: the Training menu's Ghost category (Start Ghost Match, Record my fights with its consent step, Make my ghost for a first ghost, the Workshop), the match rules |
| `jsp_ghost.cpp` | The ghost CPU: a ghost built from recordings plays one CPU slot of an offline fight (`JSP_GHOST_PLAY`, `JSP_GHOST_LEVEL`, `JSP_GHOST_SLOT`) |
| `jsp_ghost_rec.cpp`, `jsp_ghost_rec.h` | The recorder (off unless `JSP_GHOST_RECORD=1`, written by the consent row): every offline fight to `run\ghost_rec\*.csv`; the pure part is host-tested (`ghost_rec_test`) |
| `jsp_ghost_core.h` | Pure: the `.jghost` file, the situation key and the policy (`ghost_core_test`) |
| `jsp_ghost_gt.h` | Pure: the offline gate, match rules, ghost list, the consent step and the Make my ghost rules: row, words, tag, file name, how a build ends (`ghost_gt_test`) |
| `jsp_ghost_build.cpp`, `jsp_ghost_build.h` | The in-game ghost builder, a line-for-line port of `installer/tools/ghost_build.py` (`ghost_build_parity`) |
| `jsp_ghost_stats.h`, `jsp_ghost_advice.h` | Pure: per-match counters (`ghost_stats.txt`) and the advice from the player's own matches |
| `jsp_ghost_tune.h`, `jsp_ghost_profile.h`, `jsp_ghost_drill.h` | Pure: the Workshop's controls, the player's edits to a ghost (`.jgtune`) and player-made drills |
| `jsp_ghost_ui.h`, `jsp_ghost_reclist.h` | Pure: the Workshop's model (and the confirm / progress / result cards Make my ghost reuses) and the list of recordings it reads (`ghost_ui_test`) |
| `jsp_unit_names.h` | The fighters' and Supports' English names for the port's own text |

Mods

| File | Purpose |
|---|---|
| `jsp_mods.cpp` | `jsp_mods_init` (`:513`): reads `mods.txt`, plans virtual CPK archives, installs `g_ps3_fs_vfile_ops` (`:593`, toolkit 6502) |
| `jsp_mods_core.h`, `jsp_mods_glue.h` | Pure manifest, plan and CPK logic and the glue decisions (host-tested) |

Online and rollback. `jsp_online.cpp`, `jsp_net_probe.cpp` and `jsp_net_native.cpp` serve the game's own online; every other file here is the rollback
netcode, which does nothing unless `JSP_ROLLBACK=1`. How they fit together: [netcode.md](netcode.md#5-rollback-pieces). "Pure" files
have no OS or game calls and are host-tested ([build-and-test.md](build-and-test.md#31-the-list-toolscihost-teststxt)).

| File | Purpose |
|---|---|
| `jsp_online.cpp` | Before `main()`: `repsn.ini` / `community.ini` and `--psnr` / `--username` to the environment of the game's own online (`jsp_online_boot`, `:712-739`, run by a static constructor at `:740`) |
| `jsp_net_probe.cpp` | Opt-in sys_net call-site probe (toolkit 7905); `jsp_register_net_probe` (`:99`) |
| `jsp_net_native.cpp` | Test tooling, US disc only: the trace of the game's own online (`JSP_NATIVE_TRACE=1`: sys_net calls, net-module indirect calls, share pad) and the `AUTO_ONLINE=host\|join` menu auto-pilot; both apply only with `JSP_ROLLBACK_ALLOW_DEBUG=1` (`native_get`, `:98`); `jsp_register_native_online` (`:555`) |
| `jsp_rollback.cpp` | The three rollback entry points that the start-up code calls: guest reservation (`jsp_rollback.cpp:27`), after the function table (`jsp_rollback.cpp:41`), HLE registrations (`jsp_rollback.cpp:49`) |
| `jsp_net_game.cpp` | The game side of the session: start decision (`EnvInit`, `:171`), `jsp_net_game_install` (`:1843`), `conn_open` / `conn_close` (`:1753`, `:1814`), `boundary` (`:1416`), match end rules, tick locks, bench, replays, adaptive delay, badge and message line |
| `jsp_net_online.h` | Pure: the in-game Online page's Netcode choice, the start decision `resolve_env` (`:323-365`), the rollback defaults `kDefaults` (`:215`), the bench depth, the F9 hold |
| `jsp_net_session.cpp`, `jsp_net_session.h` | `UdpMux`, `MessageHub`, `DirectRendezvous`, `PumpThread`, `NetSession` (GekkoNet wrapper: Game, Stress and Replay modes, keepalive thread, host abort) |
| `jsp_net_glue.h` | Pure: `Glue::iteration`, the per-iteration driver between `NetSession` and the stepper |
| `jsp_net_m2_link.h` | `M2LinkT` and `M2Pump`: the settings handshake over the `UdpMux` 'S' tag, and its pump thread |
| `jsp_net_repsn.h`, `jsp_net_repsn_client.h` | `RePsnRendezvous` (a room on the re-psn server, punch, relay) and `PsnrClientTransport` (toolkit 7918's client) |
| `jsp_net_badge.h` | Pure: the opt-in status badge and status line (`JSP_ROLLBACK_BADGE=1`) |
| `jsp_net_delay_rule.h` | Pure: the adaptive input delay decision (rule 2 by default) |
| `jsp_net_pick.h` | Pure, not yet used by the game: the two-PC character pick (wire message, `PickAgreement`, `roster_apply`); host test `net_pick_test.sh` |
| `jsp_net_postgame.h` | Pure, not yet used by the game: the two-PC after-match choice (Fight again / Select character / Leave: wire message, `Agreement`, timeouts, `NativeGate` for the game's own after-fight menu); host test `net_postgame_test.sh` |
| `jsp_net_pick_flow.h` | Pure, not yet used by the game: one rollback link's after-match flow for 2 players (`jspf::Flow`: switch handshake, prompt, pick round, freeze owner, window close; `apply_pair` roster write; `JSP_ROLLBACK_PICK`, read by nobody yet); host test `net_pick_flow_test.sh` |
| `jsp_net_ko_rule.h` | Pure: KO / time-up end of a match and the live confirmation watermark for a disconnect |
| `jsp_net_team_rule.h` | Pure: reads the fight's team size; a rollback match is 2 vs 2 only |
| `jsp_net_debug_gate.h` | Pure: the test switches that apply only with `JSP_ROLLBACK_ALLOW_DEBUG=1` (rollback layer, fight hash, `jsp_net_native.cpp`'s test tooling) |
| `jsp_host_abort.h` | The frame clock's failure request to the session's keepalive worker |
| `jsp_session_handshake.h` | Pure: host and client handshake state machines (Hello, Propose, Ack, Start, Cancel) |
| `jsp_session_registry.h` | Pure: every session setting, synchronized or local, its canonical value, and `host_proposal` (`:215`) |
| `jsp_session_manifest.h` | Pure: the canonical match manifest and control messages |
| `jsp_session_digest.h` | Pure: SHA-256 of the manifest bytes |
| `jsp_session_effective.h` | Pure: effective values with the temporary session layer on top; `host_proposal` with startup evidence (`:52`) |
| `jsp_session_reader.h` | Temporary session inputs for the real settings readers |
| `jsp_session_settings.h` | Pure: the settings agreement contract and the shared graphics profile (`jpss`) |
| `jsp_stepper.cpp`, `jsp_stepper.h` | Maps GekkoNet frames to game ticks; replay clock, lockstep clock, canonical pad and pad info hooks, local pad peek, the replay flag `jsp_stepper_in_replay` (`jsp_stepper.cpp:208`) |
| `jsp_step_effects.h` | Pure: host side effects during a replay (suppressed, deduplicated or held for confirmation) |
| `jsp_stall_rule.h` | Pure: the frame clock's lost-flip write-off (toolkit 7927) and the 60 s failure |
| `jsp_snapshot.cpp` | The per-tick snapshot ring on write-watched guest memory: freeze, census, gate, copy workers, thread audit |
| `jsp_snapshot_core.h`, `jsp_snapshot_flow.h`, `jsp_snapshot_ops.h`, `jsp_snapshot_ring.h`, `jsp_snapshot_sync.h` | Pure parts of the snapshot: range sets, the per-tick decision flow, platform-operation order, the dirty-page undo ring, the park and sync gate |
| `jsp_thread_registry.cpp`, `jsp_thread_registry.h` | The host thread table for the snapshot freeze, kept by the TLS callback; the audit |
| `jsp_thread_bit.h` | Pure: guest thread id (1-64) to its bit in a 64-bit mask |
| `jsp_audit_start.h` | Pure: the background thread-audit worker's start, retried at every scheduled audit, with a synchronous fallback |
| `jsp_fight_hash.cpp` | The rollback tick (scene pass at `0x0014EA68`), the per-tick fight hash, the seeded clock HLE, KO winner and end state; `jsp_register_fight_hash_overrides` (`:560`) |
| `jsp_fight_setup_rule.h` | Pure: whether the battle setup table is in the rollback checksum |
| `jsp_net_native_fight.cpp`, `jsp_net_native_fight.h` | The rollback takeover of the game's own online fight (US 1.00 only): pad-take, share pad and net-error hooks, the fighter-to-pad map and arm/disarm; pure part `jnf` (pad edges, net slot map, `kPatches`, region `support`). Nothing calls it yet (the native-room pairing does, later) |
| `jsp_sound_preload.cpp`, `jsp_sound_preload_rule.h` | The game's sound archive held in RAM in a rollback session (`jsp_sound_preload_install` from `jsp_net_game_install`, `jsp_sound_preload_fight_start` at each session start; `JSP_SOUND_PRELOAD_MB`, 0 off); the rule file is pure |
| `gekkonet/` | The vendored GekkoNet (BSD-2-Clause, pinned in `gekkonet/PIN.md` with two marked local additions), a static library (`CMakeLists.txt:284-293`) |

### L4 ps3recomp runtime (v0.19.0 + `installer/port/patches/`, 205 patches)

- Compiled into the exe per lift (`CMakeLists.txt:164-169`): `runtime/ppu/ppu_loader.cpp` (ELF load, `ppu_run`, function table,
  indirect calls and `g_ppu_icall_hook` from patch 0500), `ppu_hle.cpp` (`ps3_hle_register_ctx`, `ppu_hle_init`), `ppu_fs.cpp`,
  `ppu_sysprx.cpp`.
- HLE NID table: `ppu_hle_nids.cpp`, from the lifter or generated by `tools/gen_hle_nids.py` (`CMakeLists.txt:133-160`).
- `runtime/syscalls/*` (lv2: threads, events, mutexes, timers), `runtime/spu/*` (SPU channels, DMA, SPURS job runner).
- `libs/`: audio, codec (cellVdec), filesystem (cellFs), input (cellPad), network (np_psnr, sceNp*, sys_net), spurs (cellSpurs,
  cellSpursJq, cellFiber), system (cellGame, cellSaveData, cellSysutil, cellRtc), video (`cellGcmSys`, `rsx_commands`,
  `rsx_d3d12_backend` and the shader decompilers).
- The hook surface the glue uses is added by patches: [patches.md](patches.md#hooks-the-glue-uses).

### L5 Lifted code (made on the player's PC; nothing in git)

- `build/recompiled/`: `ppu_recomp.h`, `ppu_recomp_*.cpp` (globbed, `CMakeLists.txt:64-66`); `ppu_recomp_register()` maps the
  lifted function table. Function-hook wrappers call the `jsp_*_enter` / `_leave` symbols in L3; instruction patches become
  `if (guard) new else original` (for example `g_port_menu_six_rows` at `0x001E71C0`).
- `build/spu/<job>/spu_recomp.c` and `spu_workloads.c` (`CMakeLists.txt:185-217`); they register themselves from constructors,
  and cellSpurs picks the lifted job by content fingerprint.

## 3. Entry points

### Process start, before `main()`

| # | Entry | Where | Notes |
|---|---|---|---|
| 1 | TLS callback `jsp_tls_cb` (process attach, then every thread attach and detach) | `jsp/jsp_thread_registry.cpp:41-93` | Runs before the C runtime is set up; reads `JSP_ROLLBACK` and `JSP_SNAPSHOT_THREADS` once and registers threads only then |
| 2 | Static constructor `JspOnlineInit` calls `jsp_online_boot()` | `jsp/jsp_online.cpp:740` | Reads `repsn.ini` / `community.ini`, parses `--psnr` / `--username` itself, sets the environment, reports with `jsp_net_env_part(2)` (`:738`) |
| 3 | Static constructor `EnvInit` | `jsp/jsp_net_game.cpp:171` | The rollback start decision runs when both 2 and 3 have reported |
| 4 | Namespace-scope initialisers | `jsp/feat_3v3.cpp:59` (puts the 15 `SIX_*` defaults), `jsp/jsp_game.cpp:695`, `:1512` | Environment read before `main()` |
| 5 | Lifted SPU registration constructors | generated `build/spu/...` | inferred from `CMakeLists.txt:178-181` |

### `main()` (`jsp/main.cpp:614-735`)

`parse_paths` (`--disc`, `--hdd0`, `--flash`, `--env`; `:574-612`), `timeBeginPeriod(1)` and the audio and video defaults
(`:627-647`), `alloc_guest_vm` (`:654`; a write-watched reservation when rollback is on), `g_ppu_image_load_hook` (`:659`),
`ppu_load_elf` (`:660`), VFS root, title id (`:674`), hdd0 / flash / gamedata mapping (`:680-698`), `jsp_mods_init` (`:703`),
`ppu_recomp_register` (`:705`), `ps3_load_prx_modules` (`:706`), `jsp_rollback_after_table` (`:707`), `ppu_hle_init` (`:708`),
the GCM default command buffer HLE (`:709`), `ppu_sysprx_register`, `ppu_fs_register`, `lv2_init_syscalls` (`:710-712`),
`g_ps3_guest_caller` (`:716`), `CreateThread(frame_clock)` (`:717`), then `ppu_run(entry, STACK_TOP)` on the main thread (`:568`).

### Hook registration, in call order

| Order | Function | File:line | What it installs |
|---|---|---|---|
| 1 | `jsp_register_net_probe` | `jsp_net_probe.cpp:99` | script-report observer and probe HLE (default off) |
| 2 | `jsp_register_job_queue_overrides` | `jsp_jobqueue.cpp:94` | 8 HLE handlers |
| 3 | `jsp_register_sysutil_overrides` | `jsp_sysutil.cpp:142` | cellSearch / cellMusic HLE |
| 4 | `jsp_register_hle_overrides` | `jsp_hle.cpp:320` | 5 HLE handlers, the thread-dump thread, optional function trace |
| 5 | `jsp_register_autopilot_overrides` | `jsp_autopilot.cpp:193` | icall hook and pad filter, only with `AUTO_FIGHT` / `AUTO_MENU` |
| 6 | `jsp_register_game_overrides` | `jsp_game.cpp:4553` | `g_spu_put_hook_img`, `g_tex_patch_hook`, `g_ppu_icall_hook`, `g_rsx_*`, `g_cellpad_*`, `g_pad_*` |
| 7 | `jsp_register_unlock_overrides` | `jsp_unlock.cpp:155` | wraps `0x0014E898` (opt-in) |
| 8 | `jsp_register_skip_logos_overrides` | `feat_skip_logos.cpp:96` | wraps `0x00143A84` (opt-in) |
| 9 | `jsp_register_roster_overrides` | `jsp_roster.cpp:165` | roster mod only |
| 10 | `jsp_register_port_menu_overrides` | `jsp_port_menu.cpp:754` | wraps `0x001E0830`, `0x001E7238`; chained pad filter; label mask; `g_port_menu_six_rows = 1` |
| 11 | `jsp_rollback_register_overrides` | `jsp_rollback.cpp:49`, `jsp_fight_hash.cpp:560` | `cellRtcGetCurrentTick` HLE, scene hook `0x0014EA68`, pad filter only with `JSP_PAD_TICKS` (`jsp_fight_hash.cpp:583-584`), snapshot init (rollback only) |
| 12 | `jsp_register_native_online` | `jsp_net_native.cpp:555` | icall hook (and with `JSP_NATIVE_TRACE=1` sys_net HLE and two function hooks), pad filter with `AUTO_ONLINE`; test tooling, only with `JSP_ROLLBACK_ALLOW_DEBUG=1` |
| 13 | `jsp_rollback_after_table` (from `main.cpp:707`) | `jsp_rollback.cpp:41-46` | stepper (`g_cellpad_canon_hook`) and the 4 frame hooks of `jsp_net_game_install` (rollback only) |
| 14 | `main.cpp:709` | | `cellGcmSetDefaultCommandBuffer` HLE, after `ppu_hle_init` |

Registration before `ppu_hle_init` wins over the runtime's own handlers (`stubs.cpp:46`).

Lift-time hooks, baked into L5 by `step_lift`:

- `lift_lod_hooks.json`: 3 entry/leave hooks; bodies in `jsp_game.cpp:4533-4545`.
- `lift_game_hooks.json`: 82 entry/leave hooks (Impossible AI, KO bar and sound, two-page menu, 3v3, VS screen). Of the 114
  distinct `jsp_*` symbols in both manifests, 93 are defined in `feat_3v3.cpp`, 14 in `jsp_game.cpp` and 7 in `feat_menu_pages.cpp`.
- `lift_insn_patches.json`: 11 patches, US only: `0x001E71C0` (guard `g_port_menu_six_rows`) and the ten native fight takeover lines (guard `g_jsp_native_fight_armed`, `jsp_net_native_fight.cpp`; mirrored in `jnf::kPatches`, `jsp_net_native_fight.h`).

### Per-frame entry points

| Entry | Where | When |
|---|---|---|
| `frame_clock` thread loop | `main.cpp:214-409` | 60 Hz vblank from the performance counter; `cellGcmTickVBlank` / `TickFlip`, FIFO drain, present on a new guest flip, window messages |
| `jsp_rollback_clock_turbo` | `jsp_stepper.cpp:546`, called at `main.cpp:242` | every frame-clock pass; replay speed-up while rollback runs |
| Guest vblank / flip callbacks | `g_ps3_guest_caller`, `main.cpp:515`, `:716` | the runtime calls the handlers the game registered |
| Finished-frame hooks | set in `jsp_game.cpp:4569-4584` | called by the D3D12 backend before present (patches 2509-2511, 2920) |
| Present-time overlay | `jsp_port_menu.cpp`, `jsp_net_game.cpp:383-397` | redrawn on change, blended at present (2517) |
| Pad filters | `jsp_game.cpp` `game_pad_filter`, `jsp_port_menu.cpp`, `jsp_fight_hash.cpp` | once per pad read (6500, 6501) |
| Indirect-call hook | `training_icall`, `jsp_game.cpp:2686` | every guest indirect call (0500) |
| Rollback tick | `0x0014EA68` (fight hash), `0x00642C3C` BeginFrame (session) | per simulation tick, rollback only |

### Threads the port starts

| Thread | Where | When |
|---|---|---|
| `frame_clock` (4 MB stack) | `main.cpp:717` | always |
| guest main = the process main thread | `main.cpp:568` | always |
| `thread_dump_main` | `jsp_hle.cpp:250` | always started; exits after 2 s unless `JSP_THREADDUMP_MS` is set |
| `shot_at_flips_main` | `jsp_hle.cpp:247` | `JSP_SHOT_AT_FLIPS` |
| `six_stacks`, `six_arm` (short-lived) | `feat_3v3.cpp:334`, `:364`; a second copy in `jsp_game.cpp:2429`, `:2459` | diagnostic switches |
| rollback: pump, keepalive, re-psn connect, snapshot copy workers, thread audit worker | [netcode.md](netcode.md#7-threads) | rollback only |

The runtime starts the rest (inferred from the toolkit's thread creation calls): guest PPU threads, SPU / SPURS workers, the
audio mixer, video decode, sysutil, timers, and the second drawing thread when two-thread drawing is on (patches 2912, 7907).

## 4. Startup sequence

```mermaid
sequenceDiagram
  autonumber
  participant U as Player
  participant S as jsp-settings.exe
  participant L as jsp-launcher.exe
  participant K as Windows loader
  participant T as TLS callback
  participant C as static constructors
  participant M as main()
  participant RT as ps3recomp runtime
  participant FC as frame_clock thread
  participant G as lifted game (main thread)
  U->>S: Start Game
  S->>L: start (JSP_UNLOCK_ALL if ticked)
  L->>L: paths.txt + settings file to env, JSP_SETTINGS_FILE, JSP_MODS_*
  L->>K: CreateProcess jsp.exe EBOOT.elf (cwd game/run)
  K->>T: jsp_tls_cb(process attach)
  K->>C: C runtime init
  C->>C: jsp_online_boot (ini files to PS3_NET_ONLINE ...), EnvInit, rollback start decision
  C->>C: feat_3v3 SIX_* defaults
  K->>M: main(argc, argv)
  M->>M: parse_paths, timeBeginPeriod, audio and video defaults
  M->>RT: alloc_guest_vm, ppu_load_elf (+ LOD image bind)
  M->>RT: VFS root, title id, cellFs hdd0 and flash maps
  M->>M: jsp_mods_init (virtual files)
  M->>RT: ppu_recomp_register (lifted table)
  M->>M: ps3_load_prx_modules: jsp_register_* (HLE, hook globals, wrappers)
  M->>M: jsp_rollback_after_table (JSP_ROLLBACK=1 only)
  M->>RT: ppu_hle_init, GCM command buffer, sysprx, fs, lv2 syscalls
  M->>FC: CreateThread(frame_clock)
  FC->>RT: D3D12 backend init (window), then vblank, flip, FIFO, present loop
  M->>G: ppu_run(entry, STACK_TOP)
  G->>RT: HLE imports, syscalls, SPURS jobs
  G-->>M: fn-hook enter/leave, icall hook, pad filters (glue)
```
