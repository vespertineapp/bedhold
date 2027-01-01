# SPDX-License-Identifier: Apache-2.0
"""Report the paired synthetic runs, optionally checking a separate old binary."""
import csv
import subprocess
import sys


def run(exe):
    result = subprocess.run([exe], check=True, text=True, stdout=subprocess.PIPE, timeout=180)
    return list(csv.reader(result.stdout.splitlines()))


rows = run(sys.argv[1])
if len(sys.argv) == 3:
    if run(sys.argv[2]) != [row for row in rows if row[0] == '0']:
        sys.exit("The old binary and the default path differ")

returns, levels = {}, {}
for policy, test, name, *data, digest in rows:
    if test == 'return':
        returns.setdefault(name, {})[int(policy)] = tuple(map(int, data))
    else:
        levels.setdefault(name, {})[int(policy)] = tuple(map(float, data))

# Isolate the two options. These return fixtures use no large learned shift.
for cases, flag in [(returns, 1), (levels, 2)]:
    for name, results in cases.items():
        if results[0] != results[3 - flag] or results[flag] != results[3]:
            sys.exit(f"Unexpected interaction between options on {name}")

print("""# Synthetic comparison

[Protocol and limitations](measurements.md#synthetic-comparison) · [Generator](../bench/recovery.c)

The baseline uses the original constructor. The comparison enables both options.

## Returns

Wait is the source time from the fault to the start of the first return fade.
A dash means no return. The last seven cases are controls, where returning
can be a mistake.

| Signal | Faults | Before | Both | Wait before (ms) | Wait both (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |""")
for name, results in returns.items():
    faults, before, old, _ = results[0]
    _, after, new, _ = results[3]
    waits = ['—' if n < 0 else f'{n / 48:.0f}' for n in (old, new)]
    print(f'| {name} | {faults} | {before} | {after} | {waits[0]} | {waits[1]} |')

repeated = [r for r in returns.values() if r[0][0] == 5]
count, seconds = [], []
for p in [0, 3]:
    count.append(sum(r[p][1] for r in repeated))
    seconds.append(sum(r[p][3] for r in repeated) / 48000)
faults = sum(r[0][0] for r in repeated)
print(f"""
Across the five repeated-fault tracks, returns went from **{count[0]} to {count[1]} of {faults}**.
Full scene output after the initial faults, excluding fades, went from
{seconds[0]:.2f} to {seconds[1]:.2f} seconds out of {3 * faults}.

## Bed only

Absolute difference from the clean scene in LU, using ungated K-weighted
energy. Each row has 21 overlapping ten-second windows. The last row
includes every case, including the reversal.

| Signal | Mean before | Mean both | Peak before | Peak both |
| --- | ---: | ---: | ---: | ---: |""")


def line(name, cases):
    means = [sum(r[p][0] for r in cases) / len(cases) for p in [0, 3]]
    peaks = [max(r[p][1] for r in cases) for p in [0, 3]]
    print(f'| {name} | {means[0]:.3f} | {means[1]:.3f} | {peaks[0]:.3f} | {peaks[1]:.3f} |')
    return means, peaks


for name, results in levels.items():
    line(name, [results])
means, peaks = line('All cases', levels.values())
if count[1] <= count[0] or means[1] >= means[0] or peaks[1] >= peaks[0]:
    sys.exit("The comparison no longer improves both return count and aggregate level errors")
