#!/usr/bin/env bash
# Host test of the Discord status texts (installer/port/jsp/jsp_discord_state.h). No game, no Discord: needs only g++ (C++17).
#   bash installer/tools/discord_test.sh
set -e
d=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp "${TMPDIR:-/tmp}/jsp_discord_test.XXXXXX")
trap 'rm -f "$out"' EXIT
g++ -std=c++17 -O2 -Wall -Wextra -o "$out" "$d/discord_test.cpp"
"$out"
