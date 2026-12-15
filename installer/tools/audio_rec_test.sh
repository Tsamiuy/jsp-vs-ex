#!/usr/bin/env bash
# Host test of toolkit patch 3013 (AUDIO_REC, the recorder of the WASAPI submissions; no game, no audio device). It cuts the
# recorder block out of the exported libs/audio/cellAudio.c (from the patch's marker to audio_backend_submit) and builds it into
# audio_rec_test.c as a Windows exe, one process per case (the recorder starts once per process):
#   - off: AUDIO_REC unset or empty starts no writer, queues nothing and creates no file;
#   - record: three 20000-frame bursts through the 32768-frame ring (one wraps) end up in the file in order; after the stop nothing more is taken;
#   - exists: an existing file is left as it is;
#   - full: a submission that does not fit is dropped and counted without waiting, and later ones are recorded.
# Needs a Windows C compiler and a way to run the .exe: MINGW_CC (e.g. llvm-mingw's x86_64-w64-mingw32-clang), else x86_64-w64-mingw32-gcc or
# x86_64-w64-mingw32-clang on PATH; on Linux the exe runs under wine when it is installed. With no compiler it says SKIP and passes, unless CI=1.
#   bash installer/tools/audio_rec_test.sh TOOLKIT_DIR [SCRATCH_DIR]      (TOOLKIT_DIR: installer/tools/export_toolkit.py --out DIR)
set -euo pipefail
tk="${1:?usage: audio_rec_test.sh TOOLKIT_DIR [SCRATCH_DIR]}"
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
src="$tk/libs/audio/cellAudio.c"
[[ -f "$src" ]] || { echo "no $src" >&2; exit 3; }
grep -q 'J-Stars patch 3013' "$src" || { echo "patch 3013 is not applied to $src" >&2; exit 3; }
out="${2:-}"
if [[ -z "$out" ]]; then out=$(mktemp -d "${TMPDIR:-/tmp}/jsp_audio_rec_test.XXXXXX"); trap 'rm -rf "$out"' EXIT; fi
mkdir -p "$out"
cc="${MINGW_CC:-$(command -v x86_64-w64-mingw32-gcc || command -v x86_64-w64-mingw32-clang || true)}"
if [[ -z "$cc" ]]; then
    [[ "${CI:-}" == 1 ]] && { echo "no Windows C compiler (set MINGW_CC)" >&2; exit 2; }
    echo "SKIP audio_rec_test: no Windows C compiler (set MINGW_CC)"; exit 0
fi
winpath() { if [[ "$cc" == *.exe ]] && command -v wslpath >/dev/null; then wslpath -w "$1"; else printf '%s' "$1"; fi; }
# the recorder block: from the patch's comment to the line before audio_backend_submit
block="$out/audio_rec_block.inc"
awk '/J-Stars patch 3013: one mix producer/ {on=1} /^static void audio_backend_submit/ {on=0} on' "$src" > "$block"
[[ $(wc -l < "$block") -gt 100 ]] || { echo "could not cut the recorder block out of $src" >&2; exit 3; }
exe="$out/audio_rec_test.exe"
"$cc" -std=gnu11 -O2 -Wall -Wextra -Werror "-DAUDIO_REC_BLOCK=\"$(winpath "$block")\"" "$(winpath "$here/audio_rec_test.c")" -o "$(winpath "$exe")"
bindir=$(dirname "$cc")
for d in "$bindir/../x86_64-w64-mingw32/bin" "$bindir"; do
    for f in "$d"/libunwind.dll "$d"/libc++.dll "$d"/libwinpthread-1.dll; do [[ -f "$f" ]] && cp -f "$f" "$out/"; done
done
run() { if [[ "$(uname -s)" == Linux ]] && ! grep -qi microsoft /proc/version 2>/dev/null && command -v wine >/dev/null; then wine "$@"; else "$@"; fi; }
cd "$out"
(unset AUDIO_REC; run "$exe" off off.raw)               # AUDIO_REC not in the environment
AUDIO_REC= run "$exe" off off.raw                       # and empty
AUDIO_REC=record.raw run "$exe" record record.raw
printf KEEP > exists.raw
AUDIO_REC=exists.raw run "$exe" exists exists.raw
AUDIO_REC=full.raw run "$exe" full full.raw
