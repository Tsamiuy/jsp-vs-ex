# Troubleshooting

Find what you see, then follow the fix. Setup refusals with a code (`D1` to `S1`) are in [INSTALL.md](INSTALL.md#what-setup-refuses).

Contents: [Setup stops](#setup-stops) · [Black screen](#black-screen) · [First fight is black or waits after a new install](#first-fight-is-black-or-waits-after-a-new-install) · [Controller does not work](#controller-does-not-work) · [Black bars or a stretched picture](#black-bars-or-a-stretched-picture) · [Resolution went down by itself](#resolution-went-down-by-itself) · [Windows or antivirus warns](#windows-or-antivirus-warns) · [Where the logs are](#where-the-logs-are) · [Support bundle](#support-bundle) · [Report a bug](#report-a-bug)

## Setup stops

- **You see:** setup or the first build stops with an error.
- **Cause:** a refused input, too little disk space or memory, or a failed build step.
- **Fix:** read the line with the code and see [INSTALL.md](INSTALL.md#what-setup-refuses). If there is no code, click **Build again** in the Start menu to resume.
- **Log:** `logs\firstrun-<time>.log` in the install folder (the newest five are kept).

## Black screen

- **You see:** the game starts and the window stays black.
- **Cause:** not known in general; the first run may have failed, or the graphics driver lacks Direct3D 12.
- **Fix:** click **Build again** in the Start menu. If that does not help, make a support bundle.
- **Only the opening movie is black:** setup did not copy the movie decoder files from your RPCS3, or they are from another version. Builds after 0.8.0 skip the movie after a few seconds; in older builds press a button to skip it.
- **Log:** `game\run\launcher_log.txt`, `play_stdout.txt` and `play_stderr.txt` in the install folder.

## First fight is black or waits after a new install

- **You see:** on the very first fight after an install, the end of the loading fade lasts a few seconds longer (about 4 seconds on the PC it was tried on). With the wait turned off, or with the wait cut short, that fight is black for 8 to 13 seconds with only parts of the HUD, while it already runs.
- **Cause:** a new install has no shader cache (`shader_cache.bin`, `pipelines.bin`) yet. The game waits until the shaders of the scene are built, and draws it complete. It waits at most 30 seconds, and longer on a PC with few cores. Later starts do not wait, and rollback or online sessions never wait.
- **Fix:** nothing is needed; wait for the fight to start. To get the old behaviour back (a black first fight, no wait), add the line `BUILD_HOLD=0` to `play_settings.txt`.
- **Log:** the `[HOLD]` lines in `game\run\play_stderr.txt` (`frame held ... ms` says how long the wait was).

## Controller does not work

- **You see:** the pad does nothing in the game.
- **Cause:** a pad that only works through DirectInput is not handled by the code.
- **Fix:** use the keyboard, or a pad that Windows reads through XInput (Xbox-style pads). Buttons can be remapped in the settings window.

## Black bars or a stretched picture

- **You see:** black bars at the sides, or at the top and bottom, on a screen that is not 16:9 (16:10, ultrawide). In 0.8.0 and older the picture is stretched instead.
- **Cause:** the picture is 16:9 and keeps its shape.
- **Fix:** nothing is needed. To stretch the picture over the whole screen as before, add the line `ASPECT_BARS=0` to `play_settings.txt`. A wider view without bars is planned ([Features: Wide screens](FEATURES.md#wide-screens)).

## Resolution went down by itself

- **You see:** the main menu says “Safe mode: the game ran under 27 FPS for 10 seconds.” and names the resolution of the next start.
- **Cause:** the resolution was picked for your screen at the first start, and fights then ran too slow, so the game steps down one level (4K, then 1440p, then 720p) from the next start. It only does this to a resolution it picked itself.
- **Fix:** nothing is needed. To keep a resolution, choose one in the settings window or in Options > Port Settings: a resolution you choose is never changed.
- **Log:** the `[safemode]` lines in `game\run\play_stderr.txt`.

## Windows or antivirus warns

The setup program and the game are not code-signed. See [Check your download](INSTALL.md#check-your-download).

If an antivirus removed a file of the game (for example `game\jsp.exe`, and the launcher says "The game program is missing"), run Build again: it redoes only the step that made the missing file, and its log names that file.

## Where the logs are

| Log | Place |
|---|---|
| Setup and build steps | `logs\firstrun-<time>.log` and the `build` step logs |
| Launcher and game | `game\run\launcher_log.txt`, `play_stdout.txt`, `play_stderr.txt` (`play_stderr.prev.txt` is the launch before) |
| Settings | `play_settings.txt` (install folder, or `%APPDATA%\JSP Fan Revival\`) |

## Support bundle

Click **Make a support bundle (JSP Fan Revival)** in the Start menu. For the portable zip, double-click `support-bundle.cmd`.

It writes `jsp-support-<version>-<time>.zip` on the Desktop, with the logs and settings as text, with your user profile folder replaced. Its `facts.txt` also names your CPU, graphics card and driver, each monitor with its size and refresh rate, the monitor the game is on and how the game shows its frames; that tells us whether a frame-rate drop comes from a 60 Hz monitor. It also says which online mode is chosen (Off, Delay or Rollback) and, for the last two starts, whether a rollback match started, was refused (and why), synchronized or desynced. The online server, your and other players' online names, your Windows user name and IPv4 addresses are replaced by placeholders wherever the bundle knows them (from your settings files and the game's online log lines); a name or address it cannot know, such as one given only on the command line, may still be there. If Record my fights is on in Ghost Training, it also holds your fight recordings (button presses, positions and health per fight tick; files with any other line are left out), but never the ghost keys. It never holds the EBOOT, disc files or saves. It sends nothing anywhere. Open the zip and look before you attach it.

Details: [installer/README.md, "Support bundle"](../installer/README.md#support-bundle).

## Report a bug

1. Make a support bundle.
2. Open a [new issue](https://github.com/Tsamiuy/jsp-vs-ex/issues/new/choose) and pick a form: bug report, performance report, play-test report, feature request, or feedback or question.
3. Attach the zip, and say which graphics card and CPU you have.

Never attach game files.
