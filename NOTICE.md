# Notices

## ps3recomp

This project is built on [ps3recomp](https://github.com/sp00nznet/ps3recomp) by Ned Heller (sp00nznet) and
contributors, licensed under the MIT licence. Parts of `installer/port/jsp/` started as copies of the ps3recomp project
template (for example `main.cpp`, `stubs.cpp` and `CMakeLists.txt`). The patches in `installer/port/patches/` and in
`docs/archive/jstars-notes/patches/` are written against ps3recomp source files. Keep ps3recomp's copyright and licence
notice with any of these files that you copy.

The toolkit itself is not part of this tree: `third_party/ps3recomp` is a submodule that points at ps3recomp's
`v0.19.0` commit, and its files come from the upstream repository. Changes to ps3recomp are kept only as patches:
`installer/port/patches/` (the set the port builds with) and the single-experiment patches under
`docs/archive/jstars-notes/patches`. The earlier v0.15 port (`jstars/`, toolkit v0.15.0) is kept in the git tag `legacy-v15`.

## SMAA

Toolkit patch `installer/port/patches/2511-d3d12-edge-smoothing-fxaa-smaa.patch` adds four files from SMAA (Enhanced Subpixel Morphological Antialiasing) by Jorge
Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro and Diego Gutierrez, <https://github.com/iryoku/smaa>,
licensed under the MIT licence. `AreaTex.h`, `SearchTex.h` and `SMAA.hlsl` are the upstream files with their
copyright and licence header (it names the authors), unchanged. `SMAA_hlsl.inc` is generated from `SMAA.hlsl` and
carries a one-line attribution. The patch puts them into the patched toolkit, where the
patched video library uses them for the "SMAA" edge smoothing option. Keep the header with any copy of these files.

## GekkoNet

The experimental rollback netcode (off unless `JSP_ROLLBACK=1`) is built on [GekkoNet](https://github.com/HeatXD/GekkoNet)
by Jamie Meyer, licensed under the BSD 2-Clause licence. `installer/port/jsp/gekkonet/` is a copy of its library
sources at commit `45dac7e5` with two small local additions, each marked "jsp-vs-ex local addition" in the code
(`installer/port/jsp/gekkonet/PIN.md` lists what was taken and what was added), with its `LICENSE`. It includes
[zpp_bits](https://github.com/eyalz800/zpp_bits) by Eyal Z (MIT, `installer/port/jsp/gekkonet/thirdparty/zpp/LICENSE`). Both
licence texts travel with the sources into the installer package (`port\gekkonet\`) and are compiled into the game exe on the
player's PC. Keep both licence texts with any copy of these files.

## The J-Stars reader for Spindle (GPL-3.0)

`godot/fighters/spindle-jstars/` is this project's J-Stars reader for [Spindle](https://github.com/undecuple/spindle). It is under Spindle's licence,
GPL-3.0, not under this repository's MIT licence; the licence text is `godot/fighters/spindle-jstars/LICENSE`. The scripts in `godot/` that load it are
MIT, but whoever passes on the reader together with them follows GPL-3.0 for that combination. The game, its installer and the packages do not contain it.

## rpcs3_locate

`installer/tools/rpcs3_locate.py` and its test `installer/tools/test_rpcs3_locate.py` are a helper shared between several unofficial ports of PS3 games,
among them undecuple's Project Pyrrhus (see below), under the same MIT licence, vendored from the shared copy of 2026-11-03 (sha256 of the module then
5f98c82632f1e8d6837171080afd62057db2431a1153554f429678d5c0003703), with one change since: a games.yml entry that is an .iso file is recognised (`is_iso`) instead of refused as "not a folder", and is never searched for an EBOOT.elf. It only reads an RPCS3 install's configuration and game folders; its one write is the
save copy that the installer asks the player to confirm. `installer/tools/rpcs3_wizard.py` is this repository's glue around it.

## Project Pyrrhus, Project Helghast and Qwark's Awakening

Parts of the installer, the tools and the fan site started from three other unofficial PS3 ports by undecuple, all under
the MIT licence (Copyright (c) 2026 undecuple): [Project Pyrrhus](https://github.com/undecuple/project-pyrrhus)
(Killzone 2), [Project Helghast](https://github.com/undecuple/project-helghast) (Killzone 3), from which Project Pyrrhus's
installer was made, and [Qwark's Awakening](https://github.com/undecuple/qwarks-awakening) (Ratchet & Clank).

- From Project Pyrrhus's installer: the layout of `installer/jsp.iss`, `installer/launcher/launcher.c`,
  `installer/tools/firstrun.py`, `assemble_payload.py`, `assemble_portable.py`, `fetch_toolchain.py`, `installer_art.py`
  and `llvm-mingw.cmake`. The game-specific parts are this repository's.
- From Qwark's Awakening, which took them from Project Helghast: `tools/site/site.js` (the section switching, the menu
  keys and the game pad polling of the fan site) and `tools/site/check_site.py` (the page parser, the rules that the menu
  page and the plain page agree, the script checks and the class-to-selector rule). The page itself, its drawings, the
  palette and the other site tools are this repository's.
- From Project Helghast: `tools/features.py`. Also the approach of the pinned Inno Setup step in
  `.github/workflows/installer.yml` and of `installer/tools/support_bundle.py`, with no code copied for these two.

Each of these files names its source in a comment.

## RPCS3

[RPCS3](https://rpcs3.net) is a separate tool (GPL-2.0). The notes mention it for reference runs and
comparison screenshots, and the port reads files from an RPCS3 installation at run time. No RPCS3 code is
included in this tree.

## Installer

`installer/` builds a Windows installer with [Inno Setup](https://jrsoftware.org/isinfo.php) (Jordan Russell and Martijn
Laan; its licence allows installers made with it to be distributed). Nothing of Inno Setup is in this tree.
The installer package carries, besides this repository's own files, the embeddable Windows package of
[Python](https://www.python.org) (Python Software Foundation licence, text kept in the package as `toolchain\python\LICENSE.txt`),
which whoever builds the installer downloads from python.org; a pinned build of
[llvm-mingw](https://github.com/mstorsjo/llvm-mingw) (Martin Storsjö; LLVM: Apache-2.0 with LLVM exception; MinGW-w64: ZPL-2.1 and
public-domain parts, some headers derived from Wine under LGPL-2.1 or later; winpthreads: MIT and BSD-3-Clause),
[CMake](https://cmake.org) (Kitware, BSD-3-Clause) and [Ninja](https://ninja-build.org) (Apache-2.0), which whoever builds the
installer downloads with `installer/tools/fetch_toolchain.py` (versions and SHA-256 in `installer/tools/toolchain.json`;
their licence texts go into the package under `licenses\`, and `installer/licenses/LGPL-2.1.txt` is the one text kept in this
tree); the ps3recomp toolkit with `installer/port/patches/`
applied (MIT, see above; SMAA as above); and the licence texts of this repository. The wizard images and icons are drawn at build
time from the project's ASCII star mark and polygon lettering (`installer/tools/installer_art.py`, no font). The Port Settings menu labels and glyphs are drawn at build time in Fira Sans Heavy Italic 4.301
(bBoxType/FiraSans, SIL Open Font License 1.1); the font file is not included here or in the package, and the art contains
only the rendered text.
The two-page Main Menu pictures (row labels, page title and help-bar watermark in English, Spanish, French, German and Italian, `installer/port/jsp/mp_pic_<lang>.inc`, made by `installer/tools/mp_label_langs.py`) are rendered from the same font (Fira Sans Heavy Italic 4.301, SIL OFL 1.1, file SHA-256 a30804a1...faee); the files hold only the rendered text, no font data.

## Installer music

The installer has an "Enable Music?" box (off by default). The six tracks are bytebeat and floatbeat formulas in
`installer/music/`, taken from the [bytebeat-composer](https://github.com/SthephanShinkufag/bytebeat-composer) library
(Copyright (c) 2021 SthephanShi, MIT licence, text below). `installer/tools/installer_music.py` renders them to sound
files at build time; no sound file is stored here. Mode, rate and source of each are in `installer/music/tracks.tsv`.

- "true phonk indeed" by eSlashMachine, https://dollchan.net/btb/res/6946.html#11537 (the library's code is a close
  but not identical version of the formula kept here)
- "difficult level" by computerman113, https://www.reddit.com/r/bytebeat/comments/1hfy2uj/difficult_level/
- "Changsha wip" by D3nschøt, https://www.reddit.com/r/bytebeat/comments/1df4gxo/idk/
- "a new adventure" by Demari Smith, https://dollchan.net/btb/res/3.html#5895
- "generator" by eSlashMachine, https://dollchan.net/btb/res/6946.html#14913
- "dystopia" by eSlashMachine, https://dollchan.net/btb/res/6946.html#12004

```
MIT License

Copyright (c) 2021 SthephanShi

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## open-net desktop app, formerly re-psn (optional installer task)

The installer has an unticked task for the [open-net](https://github.com/undecuple/open-net) desktop app (open-net was called
re-psn), a pre-release. When it is ticked, setup copies the folder `open-net-app-v0.18.1-windows-amd64` from the public open-net v0.18.1
release, unchanged but for two files left out, into the install folder: `open-net-app.exe`, `open-net-host.exe`, `README.md`, and the
app's own `LICENSE`, `LICENSE-MIT`, `NOTICE.md` and `THIRD-PARTY-GO.txt`, which stay in that folder. The release's native window program
`open-net-window.exe` and `THIRD-PARTY-WINDOW.txt` (the licence texts of its crates) are not shipped: this port has not hand-checked Play
inside the app's window, so the app opens your web browser. Nothing of it is in this tree: whoever builds the installer downloads the
release zip with `installer/tools/fetch_toolchain.py` (version and SHA-256 in `installer/tools/toolchain.json`, checked against the
release's `SHA256SUMS` too).

**Licence: AGPL-3.0-or-later, not MIT.** From 2026-12-15 the open-net server and desktop app are licensed under the GNU Affero General
Public License, version 3 or later (the folder's `LICENSE`); only open-net's C client stays MIT, and code from upstream psnr keeps its MIT
licence and copyright line in the folder's `LICENSE-MIT`:

```
Copyright (c) 2026 sp00nz
Copyright (c) 2026 undecuple
```

The app is a separate program that only you start; this project's own code is not linked with it and does not change it. The
corresponding source of the shipped version is the tag v0.18.1 of https://github.com/undecuple/open-net. The app's `NOTICE.md` lists its
third-party parts: the Go standard library
(BSD-3-Clause); [Bubble Tea](https://github.com/charmbracelet/bubbletea), [Lip Gloss](https://github.com/charmbracelet/lipgloss),
`github.com/charmbracelet/x/term` and the modules they need (MIT, Charmbracelet, Inc. and the authors of each module);
`golang.org/x/sync` and `golang.org/x/sys` (BSD-3-Clause, Go); and the light colours of
[gruvbox-material](https://github.com/sainnhe/gruvbox-material) (MIT, Copyright (c) 2020 sainnhe). open-net began as a fork of
[psnr](https://github.com/sp00nznet/psnr) by sp00nz (MIT).

From the first release after v0.9.0 the release archive carries the licence texts of the Go modules linked into the Windows programs `open-net-app.exe` and
`open-net-host.exe` itself, in `THIRD-PARTY-GO.txt` (the Go standard library and 17 modules per its own header, with the full licence and notice text of each).
This project copies that file unchanged and adds no licence file of its own.

## Other software used at build or run time (not included)

- For a hand build: Visual Studio Build Tools, clang-cl, CMake and Ninja. The installer uses the bundled llvm-mingw, CMake and Ninja instead.
- FFmpeg libraries are loaded at run time from DLLs that you supply. None are included here.

## Images and fonts of the README and the site

The PNG files in `assets/` (banner, social preview, logo mark, divider strips and the README's menu buttons) are the
project's own drawings, made by `tools/site/repo_art.py`: the project mark is the project's own ASCII art of a star with
a J (`tools/site/ascii_logo.py`), its characters drawn as strokes, and the lettering is the project's own polygon
alphabet (`tools/site/wordmark.py`), not a font. The installer images and icons are drawn the same way. Nothing in them comes from the game. The fan site uses the visitor's
system fonts and loads no font, script or image from anywhere else.

## The game

J-Stars Victory VS+ and its data belong to their rights holders. No game data is included here.
This is an unofficial fan project; trademarks belong to their owners.

## Licence of this repository's own files

MIT, see `LICENSE`. This matches the licence of ps3recomp.
