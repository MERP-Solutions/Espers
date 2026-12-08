#!/usr/bin/env bash
# Build and run the retarget regression test. Run from the repository root
# after building the daemon; extra arguments are passed on to make
# (for example BDB_INCLUDE_PATH=... BDB_LIB_PATH=...).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../../.." && pwd)"
make -C "$root/src" -f makefile/makefile.unix USE_UPNP=- STATIC=1 "$@" test_retarget >/dev/null
out="$(mktemp)"
"$root/src/test_retarget" 2000 > "$out"
if grep -q THROW "$out"; then
    echo "FAIL: the retarget could not produce a target for $(grep -c THROW "$out") chains"
    grep THROW "$out" | head -5
    exit 1
fi
if ! diff -q "$here/expected.txt" "$out" >/dev/null; then
    echo "FAIL: retarget results differ from expected.txt"
    diff "$here/expected.txt" "$out" | head -10
    exit 1
fi
echo "ok: $(($(wc -l < "$out") - 7)) random chains and 6 MainNet-like chains give the expected targets"
