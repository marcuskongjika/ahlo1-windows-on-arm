#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# Runs gpu.c on a PC against a pretend GPU, with 4 different random orders
cd "$(dirname "$0")" || exit 1; O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
clang -std=gnu11 -O2 -g -fsanitize=undefined,address -fno-sanitize-recover=undefined -Wall -Wextra -Wno-misleading-indentation -I.. pc_test.c ../gpu.c -o "$O/t" || exit 1
for s in 1 2 3 4; do (ASAN_OPTIONS=detect_leaks=0 "$O/t" $s > "$O/$s.out" 2>&1; echo "exit $?" >> "$O/$s.out") & done; wait
for s in 1 2 3 4; do echo "== $s"; tail -n 2 "$O/$s.out"; done
