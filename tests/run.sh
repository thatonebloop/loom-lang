#!/bin/sh
# Usage: sh tests/run.sh ./loom
#  tests/cases/*.loom   stdout+stderr must equal the matching .out file
#  tests/errors/*.loom  first line is "# expect: <text>"; must exit non-zero and mention <text>
BIN=${1:-./loom}
pass=0
fail=0

for f in tests/cases/*.loom; do
    got=$("$BIN" "$f" 2>&1)
    if [ "$got" = "$(cat "${f%.loom}.out")" ]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL $f"
        echo "$got" | diff - "${f%.loom}.out" | head -10
    fi
done

for f in tests/errors/*.loom; do
    want=$(sed -n '1s/^# expect: //p' "$f")
    out=$("$BIN" "$f" 2>&1)
    code=$?
    case "$out" in
        *"$want"*) if [ "$code" -ne 0 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); echo "FAIL $f (exit 0)"; fi ;;
        *) fail=$((fail + 1)); echo "FAIL $f: wanted '$want', got '$out'" ;;
    esac
done

echo "passed: $pass  failed: $fail"
[ "$fail" -eq 0 ]
