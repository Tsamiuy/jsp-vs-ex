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
- Blender 5.2 and Spindle (only for the fighters).

## The three ways to run it

| Way | What draws the picture | Tools you need |
|---|---|---|
| bridge | the port's own renderer, shown in a Godot window | extension, runtime |
| draw | Godot's renderer, from the game's own draw calls | extension, runtime, a shaderc DLL |
| live | Godot's own scene with converted stages and fighters; the game's 2D parts on top | all five parts |

Start with "bridge". It is the shortest way to see the game running in Godot, and the other two build on it.

## The parts, in the order to use them

### 1. `extension`: use this first

Builds `jsp.dll`, the port as a Godot extension.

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
- `project` is the small Godot project the game runs in.
- `live` holds the files the "live" way adds to the converted scene.
- `make_ready_shaders.py` is optional: it builds the shaders of the converted stages and fighters ahead of time, so the
  first match on a stage starts faster.

### 3. `godot_draws`: read this for the "draw" way

Only a step list (`STEPS.txt`): where to get the shaderc DLL, the settings behind the "draw" way, and what the Godot
project needs.

### 4. `fighters`: use this before the stages

Turns fighters, Supports and effects into files for Godot, and holds the converters the stages use too. Steps are in
`fighters/STEPS.txt`.

- `prepare.py` comes first. It checks your folders, adds the J-Stars reader to a copy of Spindle, builds two small shader
  tools and writes `settings.json`, which the other scripts read.
- `build_all.py` runs the whole chain for the characters you name: unpack, models (in Blender, no window), shaders,
  parts, motion names, effects. The single steps are the other scripts in the folder; you only need them by name when
  one step stops.
- `sounds.py` is an extra: voices and sound effects as .wav files. A live match does not need it.
- `live` is the Godot scene that shows a match with the converted files.
- `spindle-jstars` is our J-Stars reader for Spindle. It is under Spindle's licence, GPL-3.0 (see its `LICENSE`).

### 5. `stages`: use this last

Turns the twelve battle stages into folders for Godot. Steps are in `stages/STEPS.txt`.

- `build_stages.py` runs everything for the stages you name: the light values, the unpacking and the conversion.
- `show_stage.py` opens one converted stage in Godot and saves pictures of it.

## What has been tested

On one Windows PC, each part from an empty folder: the extension build; the "bridge", "draw" and "live" ways up to a
Training match with a clean close; three stages built and viewed; seven characters built; the ready-made shaders built.

Not tested: another PC, all characters and all stages in one go, full screen, a whole fight with all moves in the kit
build, and a build by someone who was not part of the work.

The patch is made for one version of the port's source. If it does not apply to yours, `git apply` names the files;
the script then tells you where to fit them by hand and how to go on (`--skip-patch`).

## Licence

The tools here are under this repository's licence (MIT). The one exception is the folder `fighters/spindle-jstars`:
it is a reader written for Spindle and is under Spindle's licence, GPL-3.0, with the licence text beside it. The scripts
that load it stay MIT, but anyone who passes on the reader together with them follows GPL-3.0 for that combination.
