#!/bin/bash
# SPDX-License-Identifier: MPL-2.0
# Builds prep.exe with clang and lld. Needs no Windows SDK. "build_prep.sh x64" makes one for tests on a PC
cd "$(dirname "$0")" || exit 1
case $1 in x64) T=x86_64; M=i386:x86-64; OUT=prep-x64.exe;; *) T=aarch64; M=arm64; OUT=prep.exe;; esac
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
{ echo "LIBRARY kernel32.dll"; echo EXPORTS; grep -oE '^API .*' prep.c | grep -oE '[A-Za-z]+ \(' | tr -d ' ('; } > "$O/k.def"
llvm-dlltool -m $M -d "$O/k.def" -l "$O/k.lib" &&
clang --target=$T-pc-windows-msvc -O2 -Wall -fno-builtin -ffreestanding -fno-stack-protector -mno-stack-arg-probe -c prep.c -o "$O/prep.obj" &&
lld-link /nologo /subsystem:console,6.2 /entry:start /nodefaultlib /out:$OUT "$O/prep.obj" "$O/k.lib" && ls -l $OUT
