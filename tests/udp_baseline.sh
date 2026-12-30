#!/bin/sh
set -eu
bin=$1
for size in 1 64 128 256 512 1024 1200 1400; do
    line=$("$bin" "$size" 10000 2>&1)
    printf '%s\n' "$line"
    printf '%s\n' "$line" | python3 -B -c '
import re, sys
s = sys.stdin.read()
m = re.fullmatch(r"bytes=" + sys.argv[1] + r" rounds=3 sent=30000 received=30000 median_pps=([0-9.]+) median_mbps=([0-9.]+) min_pps=([0-9.]+) max_pps=([0-9.]+)\n", s)
if not m: sys.exit(1)
p, mb, low, high = map(float, m.groups())
if not (0 < low <= p <= high and abs(mb - p * int(sys.argv[1]) * 8e-6) < 0.00001): sys.exit(1)
' "$size"
done
reject() {
    if msg=$("$bin" "$@" 2>&1); then exit 1; else test "$?" = 2; fi
    test "$msg" = 'invalid or over limit: udp_baseline [bytes:1..1400 [packets:1..1000000]]'
}
reject 0
reject 1401
reject 64 0
reject 64 1000001
reject 64 1 extra
reject -1
reject 64x
reject 99999999999999999999999999999
