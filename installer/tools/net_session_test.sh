#!/usr/bin/env bash
# Host tests of the experimental rollback netcode's session layer (installer/port/jsp/jsp_net_session.cpp over the pinned GekkoNet copy in
# installer/port/jsp/gekkonet/, no game, no GPU; needs g++ (C++20) and python3):
#   net_transport_test   in-memory packet admission plus endpoint wire form, pad encoding, epochs, rendezvous and localhost UDP
#   net_m2_link_test     the real host/client settings handshake (jsp_session_handshake.h) over the session's datagram adapter, 30% loss each way
#   net_session_test.py  two processes (host and client) of net_session_test: a fake deterministic game driven through the real stepper and glue
#                        (jsp_stepper.h, jsp_net_glue.h); scenarios with loss, jitter, blackouts, desync detection, refusals and the tick rate;
#                        record_replay plays both peers' recordings back with net_replay_test
#   net_replay_test      the replay and stress modes in one process (stress below: every update rolls back D ticks; --flaky plants a re-simulation
#                        that differs, which must be reported at exactly that tick)
#   bash installer/tools/net_session_test.sh [SCRATCH_DIR [--admission-only|--offline-only]]
set -euo pipefail
d=$(cd "$(dirname "$0")" && pwd)
port="$d/../port/jsp"
g="$port/gekkonet"
out="${1:-}"
if [[ -z "$out" ]]; then out=$(mktemp -d "${TMPDIR:-/tmp}/jsp_net_session_test.XXXXXX"); trap 'rm -rf "$out"' EXIT; fi
mkdir -p "$out/obj"
common=(-std=c++20 -O2 -Wall -Wextra -Wno-unused-parameter -DGEKKONET_STATIC -DGEKKONET_NO_ASIO -I"$g/include" -I"$port")
for f in "$g"/src/*.cpp; do   # third-party (local changes in gekkonet/PIN.md): compiled without warnings
  g++ "${common[@]}" -I"$g/include/private" -I"$g/thirdparty" -w -c "$f" -o "$out/obj/$(basename "$f" .cpp).o"
done
g++ "${common[@]}" -c "$port/jsp_net_session.cpp" -o "$out/jsp_net_session.o"
g++ "${common[@]}" -I"$g/include/private" -I"$g/thirdparty" "$d/net_transport_test.cpp" "$out/jsp_net_session.o" "$out"/obj/*.o -o "$out/net_transport_test" -pthread
if [[ "${2:-}" == --admission-only || "${2:-}" == --offline-only ]]; then
  "$out/net_transport_test" --admission-only
  if [[ "${2:-}" == --offline-only ]]; then
    g++ "${common[@]}" "$d/net_session_test.cpp" "$out/jsp_net_session.o" "$out"/obj/*.o -o "$out/net_session_test" -pthread
    python3 -I "$d/net_session_test.py" --exe "$out/net_session_test" --tick-modes-only
  fi
  exit
fi
for t in net_m2_link_test net_session_test net_replay_test; do
  g++ "${common[@]}" "$d/$t.cpp" "$out/jsp_net_session.o" "$out"/obj/*.o -o "$out/$t" -pthread
done
"$out/net_transport_test"
"$out/net_m2_link_test"
for a in "--distance 1" "--distance 4" "--distance 10" "--distance 4 --players 4" "--distance 4 --flaky 200" "--distance 9 --flaky 50"; do
  "$out/net_replay_test" --mode stress --ticks 600 $a
done
python3 -I "$d/net_session_test.py" --exe "$out/net_session_test" --replay-exe "$out/net_replay_test"
