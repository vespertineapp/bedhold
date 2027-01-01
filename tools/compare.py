# SPDX-License-Identifier: Apache-2.0
"""Compare synthetic returns, optionally checking a separate 0.1.0 binary."""
import csv
import subprocess
import sys


def run(exe):
    result = subprocess.run([exe], check=True, text=True, stdout=subprocess.PIPE, timeout=180)
    return list(csv.reader(result.stdout.splitlines()))


rows = run(sys.argv[1])
if len(sys.argv) == 3 and run(sys.argv[2]) != [row for row in rows if row[0] == '0']:
    sys.exit("The old binary and the default path differ")

cases = {}
for policy, test, name, faults, count, wait, frames, digest in rows:
    pair = cases.setdefault(name, {})
    if test != 'return' or policy not in ('0', '1') or policy in pair:
        sys.exit(f"Unexpected result for {name}")
    pair[policy] = int(faults), int(count), int(wait), int(frames), digest

if not cases or any(set(pair) != {'0', '1'} for pair in cases.values()):
    sys.exit("Expected a default and retry result for each signal")

print("""# Synthetic comparison

[Method and results](measurements.md#synthetic-comparison) · [Generator](../bench/recovery.c)

Each fault gets one fresh renderer. Wait is the time from the initial
fault to the start of the return fade. A dash means the bed kept playing.
The inverted signal and wrong tones show why a level check alone cannot
verify a render.

| Signal | Faults | Default returns | Retry returns | Wait in either mode (ms) |
| --- | ---: | ---: | ---: | ---: |""")
for name, pair in cases.items():
    faults, before, wait, frames, _ = pair['0']
    hits, after, new_wait, restored, _ = pair['1']
    if hits != faults or new_wait != wait or (faults == 1 and pair['0'] != pair['1']):
        sys.exit(f"Initial recovery changed on {name}")
    if faults > 1 and (before != 1 or after != 3 or restored <= frames):
        sys.exit(f"Unexpected repeated recovery on {name}")
    delay = '—' if wait < 0 else f'{wait / 48:.0f}'
    print(f'| {name} | {faults} | {before} | {after} | {delay} |')
