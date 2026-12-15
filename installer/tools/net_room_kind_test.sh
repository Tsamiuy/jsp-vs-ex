#!/usr/bin/env bash
# Host test of the rollback lobby's room-kind observer (installer/port/jsp/jsp_net_room_kind.h): the switches, the scene targets, the evidence bits and the
# room's kind (Friendly is final). No game, no GPU: needs only g++ (C++20).
#   bash installer/tools/net_room_kind_test.sh
set -e
d=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp "${TMPDIR:-/tmp}/jsp_net_room_kind_test.XXXXXX")
trap 'rm -f "$out" "$out.exe"' EXIT
g++ -std=c++20 -O2 -Wall -Wextra -o "$out" "$d/net_room_kind_test.cpp"
"$out"
