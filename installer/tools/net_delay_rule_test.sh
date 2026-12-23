#!/usr/bin/env bash
# Host test of the adaptive input delay decision (installer/port/jsp/jsp_net_delay_rule.h). No game, no GPU: needs g++ (C++20).
#   bash installer/tools/net_delay_rule_test.sh
set -e
d=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp "${TMPDIR:-/tmp}/jsp_net_delay_rule_test.XXXXXX")
trap 'rm -f "$out"' EXIT
g++ -std=c++20 -Wall -Wextra -I"$d/../port/jsp" -o "$out" "$d/net_delay_rule_test.cpp"
"$out"
# The clock's cap, the game's JSP_TIMESYNC_MAX_US clamp and the audio's cap are tied to one number each: the stepper and the game keep no number of their own for the
# stretch cap, and the audio constant is 8 % of a 33333 us tick as patch 3008 defines it.
python3 -I - "$d/../port/jsp" "$d/../port/patches" <<'PY'
import pathlib, re, sys
p = pathlib.Path(sys.argv[1]); pt = pathlib.Path(sys.argv[2]); bad = []
h = (p / "jsp_net_delay_rule.h").read_text(encoding="utf-8")
cap = int(re.search(r"kTimesyncCapUs = (\d+);", h).group(1))
aud = int(re.search(r"kAudioStretchCapUs = (\d+);", h).group(1))
st = (p / "jsp_stepper.cpp").read_text(encoding="utf-8")
m = re.search(r"constexpr uint32_t kStretchMaxUs = ([^;]+);", st)
if not m or m.group(1).split("//")[0].strip() != "jpdr::kTimesyncCapUs": bad.append("jsp_stepper.cpp: kStretchMaxUs is not jpdr::kTimesyncCapUs")
if "jpdr::stretch_pending(" not in st: bad.append("jsp_stepper.cpp: the pending stretch does not use jpdr::stretch_pending")
g = (p / "jsp_net_game.cpp").read_text(encoding="utf-8")
if not re.search(r"g_ts_max_us = std::min\(std::max\(g_ts_max_us, 0\), \(int\)jpdr::kTimesyncCapUs\)", g): bad.append("jsp_net_game.cpp: JSP_TIMESYNC_MAX_US is not clamped to jpdr::kTimesyncCapUs")
if "jpdr::audio_stretch_us(applied)" not in g: bad.append("jsp_net_game.cpp: the audio is not given the applied, clamped stretch")
if "g_ts_peak_us = applied;" not in g: bad.append("jsp_net_game.cpp: the depth trigger's peak is not the applied stretch")
pa = (pt / "3008-audio-lock-stretch-feed-forward.patch").read_text(encoding="utf-8")
pct = int(re.search(r"#define LK_SKEW_MAX_PCT (\d+)", pa).group(1))
if abs(aud - pct * 33333 // 100) > 1: bad.append(f"kAudioStretchCapUs {aud} is not {pct} % of 33333 us")
if cap < 25000: bad.append("kTimesyncCapUs below the default JSP_TIMESYNC_MAX_US")
for b in bad: print("FAIL", b)
if bad: sys.exit(1)
print(f"time sync caps: clock {cap} us = the clamp of JSP_TIMESYNC_MAX_US, audio {aud} us = {pct} % of a tick")
PY
