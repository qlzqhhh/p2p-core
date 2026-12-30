"""Validate instrumented loopback samples and report independent round ranges."""
import math
import re
import subprocess
import sys


def check(ok):
    if not ok:
        raise ValueError('invalid UDP measurement')


ROUND = 'round received wall_ns cpu_ns pps mbps cpu_pct cpu_ns_per_packet p50_ns p99_ns max_ns'
SUMMARY = 'bytes rounds sent received median_pps median_mbps min_pps max_pps'


def parse(line, schema):
    fields = line.split(' ')
    keys = schema.split()
    check(len(fields) == len(keys))
    row = {}
    for key, field in zip(keys, fields):
        name, _, value = field.partition('=')
        places = 3 if key.endswith('_pps') else 6 if key in (
            'pps', 'mbps', 'median_mbps', 'cpu_pct', 'cpu_ns_per_packet') else 0
        pattern = r'[0-9]{1,20}' + (rf'\.[0-9]{{{places}}}' if places else '')
        check(name == key and re.fullmatch(pattern, value))
        row[key] = float(value) if places else int(value)
    return row


def measure(size, count):
    result = subprocess.run([sys.argv[1], str(size), str(count)],
                            capture_output=True, timeout=30)
    check(result.returncode == 0 and not result.stderr)
    lines = result.stdout.decode('ascii').split('\n')
    check(len(lines) == 5 and not lines.pop())
    rows = [parse(line, ROUND) for line in lines[:3]]
    summary = parse(lines[3], SUMMARY)
    check(summary['bytes'] == size and summary['rounds'] == 3 and
          summary['received'] == summary['sent'] == 3 * count)
    for i, r in enumerate(rows, 1):
        check(r['round'] == i and r['received'] == count)
        wall, cpu = r['wall_ns'], r['cpu_ns']
        check(wall > 0 and cpu >= 0 and (count == 1 or cpu > 0))
        check(0 <= r['p50_ns'] <= r['p99_ns'] <= r['max_ns'] <= wall)
        if count == 1:
            check(r['p50_ns'] == r['max_ns'])
        pps = count * 1e9 / wall
        expected = dict(pps=pps, mbps=pps * size * 8e-6,
                        cpu_pct=cpu * 100 / wall, cpu_ns_per_packet=cpu / count)
        for key, value in expected.items():
            check(math.isclose(r[key], value, abs_tol=1e-6))
    stats = []
    for key in ('pps', 'mbps', 'cpu_pct', 'cpu_ns_per_packet', 'p50_ns', 'p99_ns'):
        low, mid, high = sorted(r[key] for r in rows)
        if key == 'pps':
            check(abs(summary['min_pps'] - low) <= 0.000501)
            check(abs(summary['max_pps'] - high) <= 0.000501)
        if key in ('pps', 'mbps'):
            check(abs(summary['median_' + key] - mid) <= (0.000501 if key == 'pps' else 1e-6))
        stats.append(f'{key}={low:.6f}/{mid:.6f}/{high:.6f}')
    if count > 1:
        print(*lines, sep='\n')
        loss = 100 * (summary['sent'] - summary['received']) / summary['sent']
        print('bytes=', size, ' min/median/max ', ' '.join(stats), f' loss_pct={loss:.6f}', sep='')
    else:
        for bad in (lines[0] + ' extra=1', lines[0].replace('round=', 'received='),
                    lines[0].replace('pps=', 'pps=NaN'), lines[0] + '\t'):
            try:
                parse(bad, ROUND)
            except ValueError:
                continue
            raise ValueError('unsafe output accepted')


if sys.argv[2:] == ['--report']:
    limit = subprocess.run([sys.argv[1], '1401'], capture_output=True, timeout=5)
    check(limit.returncode == 2 and not limit.stdout)
    print('Reproduce: make check-udp-report (C99 -O2 UDP_METRICS UDP_REPORT_TEST)')
    print('Experiment only; single thread; payload cap=1400 bytes; 1401 rejected')
    print('PPS=verified receives/wall seconds; Mbps=PPS*payload bytes*8/1000000')
    print('cpu_pct=100*process_ns/wall_ns; loss_pct=100*(sent-received)/sent; abort on mismatch')
    print('Peak memory, allocations, copies and syscalls not measured; no performance claims')
measure(64, 1)
print('native UDP IPv4 loopback only; one-way; in-flight=1; unpaced; security=none')
print('warmup=100 rounds=3 packets/round=10000; verified payload; process CPU (both endpoints)')
print('latency: monotonic send entry to receive return, nearest rank; clocks included in rates')
for length in (1, 64, 128, 256, 512, 1024, 1200, 1400):
    measure(length, 10000)
print('PASS UDP metrics')
