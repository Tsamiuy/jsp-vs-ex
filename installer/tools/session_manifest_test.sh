#!/usr/bin/env bash
# Host test for the host-controlled session settings of the experimental rollback netcode (installer/port/jsp/jsp_session_{digest,
# registry,effective,manifest,handshake}.h): manifest encoding, strict decode, digests, the host/client handshake under loss, restore rules.
# No game, no GPU: needs only g++ (C++20).
#   bash installer/tools/session_manifest_test.sh
# Also runs the binary twice with --epoch: the first join epoch of a process is random, so two runs must differ.
set -e
d=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp "${TMPDIR:-/tmp}/jsp_session_manifest_test.XXXXXX")
trap 'rm -f "$out"' EXIT
g++ -std=c++20 -Wall -Wextra -o "$out" "$d/session_manifest_test.cpp"
"$out"
e1=$("$out" --epoch | grep '^first-epoch')
e2=$("$out" --epoch | grep '^first-epoch')
if [ -z "$e1" ] || [ "$e1" = "$e2" ]; then echo "FAIL epoch start repeats across runs: $e1 / $e2"; exit 1; fi
echo "epoch start differs between runs: ok"
# Every key adapt_settings (jsp_net_game.cpp) reads is listed in kLocalPacing (per PC, pacing only) or is a gated test switch (jsp_net_debug_gate.h), and every
# listed key is read there: a new pacing key must say it is local, and a simulation-changing one belongs in the registry or behind the gate instead.
python3 - "$d/../port/jsp" <<'PY'
import pathlib, re, sys
p = pathlib.Path(sys.argv[1])
reg = (p / "jsp_session_registry.h").read_text(encoding="utf-8")
body = reg[reg.index("kLocalPacing[]"):]
body = body[:body.index("};")]
listed = set(re.findall(r'\{ "(JSP_[A-Z0-9_]+)",', body))
gate = (p / "jsp_net_debug_gate.h").read_text(encoding="utf-8")
gated = set(re.findall(r'^\s+"(JSP_[A-Z0-9_]+)",', gate[gate.index("kGated[]"):gate.index("};", gate.index("kGated[]"))], re.M))
src = (p / "jsp_net_game.cpp").read_text(encoding="utf-8")
i = src.index("void adapt_settings()")
fn = src[i:src.index("\n}\n", i)]
read = set(re.findall(r'(?:num|jsp_setting_get|gated_get)\("(JSP_[A-Z0-9_]+)"', fn))
bad = []
for k in sorted(read - listed - gated): bad.append(f"adapt_settings reads {k}: not in kLocalPacing (jsp_session_registry.h) and not a gated test switch")
for k in sorted(listed - read): bad.append(f"kLocalPacing lists {k}: adapt_settings does not read it")
for k in sorted(listed & gated): bad.append(f"{k} is both gated and in kLocalPacing")
for b in bad: print("FAIL", b)
if bad or len(listed) < 20: sys.exit(1)
print(f"local pacing keys: {len(listed)} listed, all read by adapt_settings, none synchronized; {len(read & gated)} gated test switch read there")
PY
