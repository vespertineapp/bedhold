#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Run from the project root. Only the library contributes to the totals.
set -eu
cov=llvm-cov
prof=llvm-profdata
if [ "$(uname -s)" = Darwin ]; then
    cov=$(xcrun --find llvm-cov)
    prof=$(xcrun --find llvm-profdata)
fi
dir=build/coverage
src=Sources/CBedhold/bedhold.c
mkdir -p "$dir"
clang -std=c11 -O0 -ffp-contract=off -fprofile-instr-generate -fcoverage-mapping \
    -ISources/CBedhold/include "$src" tests/test.c -lm -o "$dir/test"
LLVM_PROFILE_FILE="$dir/test.profraw" "$dir/test"
"$prof" merge -sparse "$dir/test.profraw" -o "$dir/test.profdata"
"$cov" show "$dir/test" -instr-profile="$dir/test.profdata" "$src" \
    -show-branches=count > "$dir/branches.txt"
"$cov" report "$dir/test" -instr-profile="$dir/test.profdata" "$src"
