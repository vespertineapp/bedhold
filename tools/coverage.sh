#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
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
for suite in test options; do
    clang -std=c11 -O0 -ffp-contract=off -fprofile-instr-generate -fcoverage-mapping \
        -ISources/CBedhold/include "$src" "tests/$suite.c" -lm -o "$dir/$suite"
    LLVM_PROFILE_FILE="$dir/$suite.profraw" "$dir/$suite"
done
"$prof" merge -sparse "$dir/test.profraw" "$dir/options.profraw" -o "$dir/test.profdata"
"$cov" show "$dir/test" -instr-profile="$dir/test.profdata" "$src" \
    -show-branches=count > "$dir/branches.txt"
"$cov" report "$dir/test" -instr-profile="$dir/test.profdata" "$src"
