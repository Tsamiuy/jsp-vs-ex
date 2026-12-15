#!/usr/bin/env bash
# Host test of "Skip opening logos" (installer/port/jsp/jsp_skip_logos.h): the boot screens left out (the four company logos, never the
# copyright notice), the SKIP_LOGOS rule and the boot logo list rebuilt in a fake guest memory. No game, no GPU: needs only g++ (C++20).
#   bash installer/tools/skip_logos_test.sh
set -e
d=$(cd "$(dirname "$0")" && pwd)
out=$(mktemp "${TMPDIR:-/tmp}/jsp_skip_logos_test.XXXXXX")
trap 'rm -f "$out"' EXIT
g++ -std=c++20 -O2 -Wall -Wextra -o "$out" "$d/skip_logos_test.cpp"
"$out"
