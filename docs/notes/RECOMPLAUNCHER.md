# RecompLauncher support

[RecompLauncher](https://recomplauncher.com) installs and starts recomps from their GitHub releases. It reads one file,
`recomplauncher.json`, at the top of a release zip. This port ships that file in the portable zip
(`installer/recomplauncher.json`, copied by `installer/tools/assemble_portable.py`). Nothing changes for the setup program,
the portable zip's `run.cmd` or a hand build: every rule below applies only when RecompLauncher starts the program.

**Status: not yet run in RecompLauncher.** The file validates against RecompLauncher's published schema (draft 7), and the host
test `installer/tools/recomplauncher_test.py` checks it against the port. Nobody has yet installed a release from the launcher,
run its setup screen or pressed Play there.

## What the file says

| Part | Value | Why |
|---|---|---|
| `inputs` `game` | a folder, checked by `PS3_GAME/PARAM.SFO` and the ids `BLUS31519`, `BLES02136` | the ids `firstrun.py` accepts (check D2). A folder only: the port reads the disc folder while it runs (`PS3_VFS_ROOT`) and reads no `.iso` |
| `inputs` `eboot` | one `.elf` file, role `other` | the decrypted `EBOOT.elf`, from your own copy (see RPCS3 and its documentation). Role `other` passes it unchecked; `firstrun.py` checks it (E1 to E3) |
| `prepare` | `jsp-launcher.exe --prepare --disc={input:game} --eboot={input:eboot}` | the build (lift, SPU jobs, compile, place) runs as the launcher's setup step. It is the same program as `start`, with a `--prepare` flag: it runs the bundled Python on `firstrun.py --prepare` for its own folder, passes the output on, waits and returns that exit code (RecompLauncher's guide asks for no separate setup program) |
| `prepare.done` | `{install}/game/jsp.exe`, `{data}/prepared.txt` | the built game, and a file written only once a `--prepare` run has finished (removed when one starts) |
| `prepare.options` | "Try an EBOOT.elf this port does not know (unsupported)", off | passes `--allow-unknown-eboot`, the same opt-in as `run.cmd --allow-unknown-eboot` |
| `start` | `jsp-launcher.exe` | the program the installer's shortcuts start: disc check, `paths.txt`, settings file |
| `saves` | `{data}/hdd0_gamedata/dev_hdd0/home/00000001/savedata`, `{data}/play_settings.txt` | the game's save root is `<hdd0>_gamedata` (`installer/port/jsp/main.cpp`) with hdd0 in the data folder |
| `config`, `settings` | `{data}/play_settings.txt` as `ini`; render resolution, display mode, edge smoothing, shadows, FPS counter | display and graphics keys of the in-game settings table (`installer/port/jsp/jsp_settings.h`) with their values and the defaults the port uses when a key is absent (Shadows start at Medium, value 2; Low, value 1, is the original game's own size). Online, netcode and controls settings stay in the port's settings window and Port Settings |
| `folders`, `actions` | `logs` = `{install}/logs`, an Open Logs Folder button | `firstrun.py`'s logs |
| `exit_codes` | `1` | `jsp-launcher.exe` returns 1 when it cannot start the game (it shows a message box first); the game itself returns 1 when it stops with an error. The text is general; the message box and the logs folder say why |
| `looks` | off | ReShade has not been tried with the port; the launcher would also put it next to `jsp-launcher.exe`, not next to `game\jsp.exe` |

## The data folder

RecompLauncher sets `RECOMPLAUNCHER=1` and `RECOMPLAUNCHER_DATA` (its `{data}`, the `recompdata` folder in the game's folder)
for its setup step and for the game. With both, and an absolute path:

- `firstrun.py` (`rl_data_dir`) puts `hdd0` (the 2.5 GB game data install and, beside it, the saves in `hdd0_gamedata`) and
  `play_settings.txt` in that folder, and writes `JSP_DATA_DIR=@APP@/recompdata` into `paths.txt`.
- `jsp-launcher.exe` reads `JSP_DATA_DIR` from `paths.txt` only (it clears an inherited value first): it then loads
  `<data>\play_settings.txt` (settings rule 2, after `--settings`) and gives the game `PS3RECOMP_SHARED_DIR=<data>\shared` for
  the online files unless a value is set. The game's settings pages save to the same file.
- The settings window (`jsp-settings.exe`, `launcher/JStarsLauncher.cs`), opened by hand from the game's folder, reads the same
  line and uses the same two places.
- With `RECOMPLAUNCHER=1`, `jsp-launcher.exe` waits for the game and exits with the game's exit code, so the launcher sees the
  session end (it backs up saves then). Otherwise it returns at once with 0, as before.

Unset, another value than `1`, an empty or a relative `RECOMPLAUNCHER_DATA`: nothing changes, and `paths.txt` has no
`JSP_DATA_DIR` line. The build tree (`build`, `game`, `logs`) stays in the game's folder, as RecompLauncher allows. The game's own
`repsn.ini` (port and room settings) stays in the game's folder too, because the zip is a portable install.

A folder built earlier with `run.cmd` keeps its saves in its own `hdd0_gamedata`. When RecompLauncher sets the same folder up,
the build steps should be skipped (their inputs are unchanged; read from the code, not run) and only the place step runs again,
now with the data folder; nothing is copied.
Copy the save folder by hand if you want it there.

## The setup step

`firstrun.py --prepare` asks nothing and opens no window. It prints `progress <0-1> <text>` lines as it goes, repeats the last
one every 5 minutes while a long command runs (the launcher stops a step that prints nothing for an hour), and ends with
`progress 1 Already built` when every step was current. A refused disc folder (checks D1 to D3, P2) or EBOOT.elf (E1 to E3)
ends with `wrong-input game <reason>` or `wrong-input eboot <reason>`, so the launcher's setup screen asks for that file again.
Logs go to `logs\firstrun-<time>.log` (the newest five are kept). Exit codes: 0 done, 1 refused or a step failed, 2 bad
arguments or the bundled Python missing.

## Not in this file yet

- A disc image (`.iso`): the port reads only a disc folder.
- `dumps` (a verified-copy badge): the launcher compares whole-image CRC32 values, and the port takes a folder.
- An RPCS3 folder for the opening movie's FFmpeg DLLs: without it the opening movie stays black (check M1), as in a portable
  install where the question is skipped.
- The release asset name: the zip is `jsp-<version>-portable.zip`; RecompLauncher's guide asks for the system and processor in
  the name (`-Windows-x64.zip`).
- The support bundle does not yet look in the data folder for `play_settings.txt`.

## Sources

RecompLauncher's developer guide (https://recomplauncher.com/sdk-files/guide.md) and schema
(https://recomplauncher.com/schema/recomplauncher.json), read 2026-12-15. The schema is not copied into this repository; the
test validates against a copy given in `RL_SCHEMA` or at `build/recomplauncher.schema.json`.
