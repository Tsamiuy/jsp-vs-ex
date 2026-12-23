#!/usr/bin/env bash
# Host test of the rollback frame clock's lost-flip rule (installer/port/jsp/jsp_stall_rule.h). No game, no GPU: needs only g++ (C++20).
#   bash installer/tools/stall_rule_test.sh
set -e
d=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp "${TMPDIR:-/tmp}/jsp_stall_rule_test.XXXXXX")
trap 'rm -f "$out"' EXIT
g++ -std=c++20 -O2 -Wall -Wextra -I "$d/../port/jsp" -o "$out" "$d/stall_rule_test.cpp"
"$out"
# The glue calls the rule where it must: pump_tick asks jsr::stall_cancel_due (guarded by the running phase before the session is asked), start_session clears stall_told.
python3 -I - "$d/../port/jsp/jsp_net_game.cpp" <<'PY'
import re, sys
src = open(sys.argv[1], encoding="utf-8").read()
def body(name):
    i = src.index(name); return src[i:src.index("\n}\n", i)]
pt, ss = body("void pump_tick(uint64_t t)"), body("void start_session(ppu_context* c)")
bad = []
if "jsr::stall_cancel_due(" not in pt: bad.append("pump_tick does not call jsr::stall_cancel_due")
else:
    k = pt.index("jsr::stall_cancel_due(")
    if "Phase::Running" not in pt[:k] or pt.index("Phase::Running") > k or "g.sess.failed()" not in pt[k:k + 200]: bad.append("pump_tick asks the session before checking the running phase")
if "g.stall_told = false;" not in ss: bad.append("start_session does not clear stall_told")
if "stall_told.exchange(true)" not in body("void boundary(ppu_context* c)"): bad.append("boundary's stall end does not share stall_told")
for b in bad: print("FAIL", b)
if bad: sys.exit(1)
print("stall Cancel: pump_tick calls the rule after the phase check, start_session clears the flag, the boundary shares it")
PY
