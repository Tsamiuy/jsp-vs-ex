# J-Stars Victory VS+ in Godot: the tools

This folder holds the tools for running the PC port of J-Stars Victory VS+ inside the Godot engine, and for turning
the stages, fighters and effects of your own copy of the game into things Godot draws itself.

It is work in progress. Nothing from the game is in here: every tool reads your own copy, and what the tools make
from it stays on your PC.

## What you need first

- The PC port, built and started once the normal way. Its folder is used by every tool here.
- Your own game disc (or its folder) and the installed game data the port uses.
- Windows 10 or 11, Python 3, git, and Godot 4.7.
- A godot-cpp checkout that matches Godot 4.7 (for the extension).
- Blender 5.2 and Spindle (for the fighters and the stages; the stages use only Spindle, but `prepare.py` asks for
  both).

## The three ways to run it

| Way | What draws the picture | Tools you need |
|---|---|---|
| bridge | the port's own renderer, shown in a Godot window | extension, runtime |
| draw | Godot's renderer, from the game's own draw calls | extension, runtime, a shaderc DLL |
| live | Godot's own scene with converted stages and fighters; the game's 2D parts on top | all five parts |

Start with "bridge". It is the shortest way to see the game running in Godot, and the other two build on it.

## The parts, in the order to use them

### 1. `extension`: use this first

In `extension`, run this with an empty work folder. Quote paths that contain spaces.

```
python build_extension.py --install "<built port>" --godot-cpp "<godot-cpp folder>" --work "<work folder>"
```

Use `<work folder>/build/jsp.dll`. Later runs build the copies in that work folder. Use a new folder for updated sources.

- `build_extension.py` copies the port's source from your built port, applies the patch, and builds with the port's own
  toolchain. Your port folder is not changed.
- `godot-extension.patch` is the change to the port's source: sound, input and picture go to Godot, and the drawing can
  be handed to Godot.
- `glue` is the code between the port and Godot (the `JspGame` node, sound, input, the live link that tells Godot where
  the fighters and the camera are).
- `rd` is the drawing code for Godot's RenderingDevice.

### 2. `runtime`: use this second

Starts the game inside Godot. Steps are in `runtime/STEPS.txt`.

- `play_in_godot.py` starts the game in one of the three ways. Fill in `play_in_godot.ini` first (copy the example).
  `Play in Godot.bat` does the same with a double-click.
- `project` is the small Godot project the game runs in.
- `live` holds the files the "live" way adds to the converted scene. They also do the waiting for you: the fighters'
  shaders are built on a "Preparing shaders" screen at the first start, the stages' shaders while you are in the menus,
  and the game's loading screen stays up until Godot has the stage and the fighters ready.
- `make_ready_shaders.py` is optional: it builds the shaders of the converted stages and fighters ahead of time into a
  folder of their own, so the first match on a stage starts faster.

### 3. `godot_draws`: read this for the "draw" way

- `STEPS.txt`: where to get the shaderc DLL, the settings behind the "draw" way, and what the Godot project needs.
- `programs.txt` lists the shader programs the game is known to use, as hashes, places and numbers. With it the first
  start can make them all before the game begins instead of during the first matches.
- `find_programs.py` takes those programs out of your own installed game, once.
- `make_list.py` adds to the list from what the game noted while somebody played.

The launcher uses the list automatically for draw and live. Keep `godot_draws` and `fighters/jsarc.py` beside
`runtime` for this, or use `--no-shader-list`. Draw needs no fighter conversion, Blender or Spindle.

### 4. `fighters`: use this before the stages

Turns fighters, Supports and effects into files for Godot, and holds the converters the stages use too. Steps are in
`fighters/STEPS.txt`.

- `prepare.py` comes first. It checks your folders, adds the J-Stars reader to a copy of Spindle, builds two small shader
  tools and writes `settings.json`, which the other scripts read.
- `build_all.py` runs the whole chain for the characters you name: unpack, models (in Blender, no window), shaders,
  parts, motion names, effects. The single steps are the other scripts in the folder; you only need them by name when
  one step stops. A failed model stops the build. Check `models/models.jsonl` and retry with `--from models`.
- `sounds.py` is an extra: voices and sound effects as .wav files. A live match does not need it.
- `live` is the Godot scene that shows a match with the converted files.
- `spindle-jstars` is our J-Stars reader for Spindle. It is under Spindle's licence, GPL-3.0 (see its `LICENSE`).

### 5. `stages`: use this last

Turns the twelve battle stages into folders for Godot. Steps are in `stages/STEPS.txt`.

- `build_stages.py` runs everything for the stages you name: the light values, the unpacking and the conversion.
- `show_stage.py` opens one converted stage in Godot and saves pictures of it.

## What has been tested

On one Windows PC:

- "live": Training on all twelve stages, and on some of them matches up to 2 against 2 and the split screen of
  2 Players. In the 30 FPS mode a 2 against 2 holds about 30 FPS. In the port's 60 FPS mode it does not hold 60 yet: about 51 FPS at
  1440p in a 2 against 2.
- "bridge" and "draw": up to a Training match and a clean close.
- The extension built from an empty folder against version 0.9.0 of the port.

Not tested: another PC, a real controller, online play, whole matches with every character, and a build by someone who
was not part of the work. "live" needs more memory than the normal port: about 5 GB in a 2 against 2.

Two looks are off until you turn them on, and nobody has judged them yet: `--env REMASTER=1` (softer light, glow and
shadows), and HD pictures, which are used only if you have set up the port's own HD texture pack.

The patch is made for version 0.9.0 of the port's source. If it does not apply to yours, `git apply` names the files;
the script then tells you where to fit them by hand and how to go on (`--skip-patch`).

## Licence

The tools here are under this repository's licence (MIT). The one exception is the folder `fighters/spindle-jstars`:
it is a reader written for Spindle and is under Spindle's licence, GPL-3.0, with the licence text beside it. The scripts
that load it stay MIT, but anyone who passes on the reader together with them follows GPL-3.0 for that combination.
