"""Validate a complete layered loopback matrix before publishing any results."""
import os
import platform
import statistics
import subprocess
import sys


LEVELS = ('native', 'PAL', 'View', 'Pool', 'Reactor', 'Engine-fixture')
SIZES = (64, 128, 256, 512, 1024, 1200)


def validate(text):
    lines = text.splitlines()
    expected = [(size, level, r) for size in SIZES for level in range(len(LEVELS))
                for r in range(1, 4)]
    if len(lines) != len(expected):
        raise ValueError('incomplete layer matrix')
    rows = []
    for line, (size, level, r) in zip(lines, expected):
        tag, *fields = line.split()
        length, warmup, rnd, sent, rx, wall, cpu, p50, p99, peak = map(int, fields)
        if not (tag == f'B{level}' and length == size and warmup == 1000 and rnd == r
                and rx == sent == 30000 and 0 < p50 <= p99 <= peak <= wall and cpu > 0):
            raise ValueError(f'invalid layer sample: {line}')
        pps = rx * 1e9 / wall
        rows.append((line, (pps, pps * size * 8e-6, cpu * 100 / wall, cpu / rx, p50, p99)))
    return rows


def report(rows):
    print(platform.system(), platform.release(), platform.machine(),
          'affinity=', sorted(os.sched_getaffinity(0)) if hasattr(os, 'sched_getaffinity') else 'unknown')
    print(' '.join(f'B{i}={name}' for i, name in enumerate(LEVELS)))
    if len(LEVELS) == 7:
        print('B6 = B5 + TX plan generation/limit check and attempt debit only; '
              'no RX plan, setup, refill, switching or relay in timed path')
    else:
        print('SKIP TX plan: path disabled')
    print('IPv4 unconnected UDP loopback, single thread, in-flight=1, no pacing or security')
    print('warmup=1000 per case; rounds=3; packets/round=30000; abort on mismatch')
    print('latency=send path entry to data available (nearest rank); CPU=process, both endpoints')
    print('RAW level bytes warmup round sent verified_rx wall_ns cpu_ns p50_ns p99_ns max_ns '
          'rx_pps mbps cpu_pct cpu_ns_per_rx')
    for line, metrics in rows:
        print('RAW', line, *(f'{x:.6f}' for x in metrics[:4]))
    print('MEDIAN level bytes min_pps rx_pps max_pps mbps cpu_pct cpu_ns_per_rx p50_ns p99_ns '
          'pps_vs_B0_pct loss_pct')
    for index in range(0, len(rows), 3):
        group = rows[index:index + 3]
        tag, length = group[0][0].split()[:2]
        columns = list(zip(*(metrics for _, metrics in group)))
        pps, *other = map(statistics.median, columns)
        if tag == 'B0':
            native = pps
        print('MEDIAN', tag, length, *(f'{x:.3f}' for x in
              (min(columns[0]), pps, max(columns[0]), *other, pps * 100 / native)), '0.000')
    print('PASS layered UDP benchmark')


if __name__ == '__main__':
    if sys.argv[2:] == ['--plan']:
        LEVELS += ('TX-plan-fixture',)
    run = subprocess.run([sys.argv[1]], check=True, stdout=subprocess.PIPE,
                         encoding='ascii', timeout=120)
    report(validate(run.stdout))
