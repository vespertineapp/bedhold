# What was measured

[Reproduce the plot](#four-seconds-of-synthetic-pcm) · [Synthetic comparison](#synthetic-comparison) · [Cost and storage](#cost-and-storage) · [Library tests](#library-tests) · [Vespertine](#measurements-in-vespertine)

## Four seconds of synthetic PCM

![Left and right RMS levels meet on a centered bed between one and three seconds. Two close views show opposite linear ramps over the measured fades.](images/output.svg)

Run these commands from a clean checkout with a C11 compiler, Make and
Python 3. The example only writes files. It never opens an audio device.

```sh
make -j 4 demo
make -j 4 plot
cmp build/output.svg docs/images/output.svg
```

[The generator](../examples/demo.py) pans a 500 Hz tone across stereo.
The centered bed has 80% of the scene amplitude. The measured gain is
about 1.25. The scene fails at one second and returns at three seconds.
[The plot](../examples/plot.py) reads the PCM16 output, checks each fade
weight within 0.005 and verifies the handoffs and unchanged scene samples.

## Synthetic comparison

[Results by signal](comparison.md) · [Generator](../bench/recovery.c) · [Report](../tools/compare.py)

Five stereo tracks each had five faults three seconds apart. Across 25
faults the default returned **5 times** and retry **15 times**. Full
object audio after the initial losses rose from 14.06 to 32.26 seconds
out of 75, excluding fades.

Each loss got one fresh renderer after 50 ms. Restarts began at 178 ms
and repeated every 160 ms, except in the single-marker case. On this
grid the earliest later return was 1.138 seconds after loss. Both modes
rejected a 2.1 dB difference on the initial check. Both accepted inversion
and replacements of a 500 Hz tone with 750 Hz or 9 kHz. These signals
helped select the thresholds. They cannot predict success on other tracks.

Run `make -s CC=clang compare` to generate the table. To check the
default against 0.1.0, compile its library separately. All 16 rows matched
on arm64 macOS, including the checksums over every output sample.

```sh
mkdir -p build/baseline
git show be9a1f0:Sources/CBedhold/bedhold.c > build/baseline/bedhold.c
git show be9a1f0:Sources/CBedhold/include/bedhold.h > build/baseline/bedhold.h
clang -O2 -std=c11 -ffp-contract=off -DORIGINAL -Ibuild/baseline \
    bench/recovery.c build/baseline/bedhold.c -lm -o build/baseline/run
make -s CC=clang compare ORIGINAL=build/baseline/run
cmp build/comparison.md docs/comparison.md
```

## Cost and storage

Run `make -j 4 CC=clang bench` and `build/bench --retry`. The
[benchmark](../bench/bench.c) reports process CPU milliseconds per
second of steady audio. These medians cover seven 30-second passes
per mode with 480-frame calls on one shared arm64 Mac, Apple Clang 21,
`-O2 -ffp-contract=off`. The loops exclude setup, faults, verification,
decoding and device I/O.

| Channels | Default objects / bed | Retry objects / bed | Ring bytes |
| ---: | ---: | ---: | ---: |
| 2 | 0.382 / 0.219 | 0.406 / 0.343 | 171,520 |
| 8 | 0.775 / 0.528 | 0.766 / 0.516 | 686,080 |
| 12 | 1.034 / 0.660 | 1.014 / 0.732 | 1,029,120 |
| 16 | 1.373 / 0.812 | 1.224 / 0.823 | 1,372,160 |

The allocation holds a 136-byte handle on this Mac and two rings of
10,720 frames each. Caller buffers are separate.

## Discrete LFE feeds

The [LFE mask test](../tests/masks.c) compares two ways to configure
the same feeds. One timeline starts with a mask and receives every
call. The other replaces a single LFE index with the mask and replays
only accepted calls. With 256 seeds on x86-64 Linux, 6,177 of 20,736
calls were rejected. All accepted calls produced identical samples and
status. Of 217 returns, 185 used multiple LFE feeds. Run `make fuzz`
to repeat the test alongside the other stateful checks.

## Library tests

The [C suite](../tests/test.c) ran 4,842 timelines, including every
block size from 1 through 4,096 in mono. The [retry tests](../tests/options.c)
compared aligned input with random splits and delayed rendering on
1–24 channels. The [WAV checks](../tests/wav.py) covered 39 cases.

[Stateful fuzzing](../tests/fuzz.c) replays accepted calls on a second
instance and compares status and output through the drain.

| Mode | Seeds | Calls | Rejected calls | Returns | Later returns |
| --- | ---: | ---: | ---: | ---: | ---: |
| Default | 512 | 41,472 | 12,362 | 424 | 0 |
| Retry | 128 | 20,608 | 5,537 | 187 | 67 |

With Apple LLVM 21, `sh tools/coverage.sh` covered 232/232 lines,
16/16 functions and 219/222 branch outcomes in `bedhold.c`. The missing
outcomes were allocation size overflow, allocation failure and reaching
the reserved frame count. See [Contributing](../CONTRIBUTING.md).

## Measurements in Vespertine

The control was Vespertine's earlier single-return version (`a9e9de3a`).
We compared it with the C library using the same packet loops and
speaker routing. The player finishes the packet containing the end of
a check. Bedhold stops at exactly 6,624 pairs. Extra pairs can change
a later gain estimate even when both return at the same position.

### Short inputs

On 37 damaged copies, both modes matched every player sample, including
the fades. Each returned at the same 25 positions. Of the 12 that stayed
on channels, two lacked a restart, nine ran out of time and one had a
quiet window.

| Source | Copies | Returns | Full object frames including the opening | Seconds |
| --- | ---: | ---: | ---: | ---: |
| TrueHD | 17 | 12 | 1,374,840 | 28.643 |
| DD+ 7.1.4 | 10 | 6 | 257,152 | 5.357 |
| DD+ 9.1.6 | 10 | 7 | 264,624 | 5.513 |
| All | 37 | 25 | 1,896,616 | 39.513 of 50 |

### Five faults in 180 seconds

These results compare the two C modes on repeated fixtures. Full object
time excludes both fades. Mean and peak are absolute loudness differences
from the clean render in 18 consecutive ten-second windows, using the
player's K-weighting, speaker weights and gates.

| Fault pattern | Layout | Returns, default → retry | Object seconds | Mean LU | Peak LU |
| --- | --- | ---: | ---: | ---: | ---: |
| Spaced | TrueHD | 1 → 3 | 53.650 → 130.408 | 0.065459 → 0.026019 | 0.093220 → 0.094171 |
| Spaced | DD+ 7.1.4 | 1 → 3 | 53.712 → 130.620 | 0.433602 → 0.170985 | 0.617609 → 0.617521 |
| Spaced | DD+ 9.1.6 | 1 → 3 | 53.712 → 130.460 | 0.263679 → 0.105071 | 0.379249 → 0.379383 |
| Clustered | TrueHD | 1 → 3 | 53.650 → 164.629 | 0.065459 → 0.008046 | 0.093220 → 0.094305 |
| Clustered | DD+ 7.1.4 | 1 → 3 | 53.712 → 164.988 | 0.433602 → 0.052650 | 0.617609 → 0.617219 |
| Clustered | DD+ 9.1.6 | 1 → 3 | 53.712 → 164.668 | 0.263679 → 0.035766 | 0.379249 → 0.379243 |
| Interrupted | TrueHD | 1 → 2 | 53.298 → 91.283 | 0.065631 → 0.046297 | 0.093206 → 0.093866 |
| Interrupted | DD+ 7.1.4 | 1 → 2 | 53.424 → 91.270 | 0.436168 → 0.306722 | 0.617263 → 0.617476 |
| Interrupted | DD+ 9.1.6 | 1 → 2 | 53.424 → 91.110 | 0.262716 → 0.184338 | 0.379118 → 0.379438 |

- **Spaced.** Retry used all three attempts on returns. The remaining
  losses left the track on channels. Mean error fell on all three layouts.
  Two peaks rose slightly.
- **Clustered.** The adapter waited 41,856 released frames before warming
  a new renderer. An extra hit during that wait spent no attempt.
- **Interrupted.** A fault discarded 3,200 pending pairs in TrueHD or
  3,072 in DD+. The attempt still counted, leaving two possible returns.

Across the short and long runs, all 83 accepted library returns matched
the clean render during the candidate check and throughout full object
output after the fade. All 12 clean library runs matched the player bit
for bit. These tests did not assess audibility.

In the earlier trial, extra rendering increased CPU time during recovery.
The longest elapsed library call was 229 ms and the longest decoder
refill was 1,886 ms. Both include time off CPU on a shared Mac. These
measurements give no latency guarantee.

We dropped a slow gain follower because using it alone changed mean
error by less than 0.0001 LU on each spaced track and made one
synthetic case worse.

### Reproduce the stream tests

Use a disposable copy of the player revision above named `vt` alongside
`bedhold`. The trial needs the local codec frameworks, both DD+ fixtures,
and the 546,456-byte TrueHD scene checked by `TrueHDScene.swift`. Keep
that scene outside both repositories. Run from their parent directory
on macOS in a shell isolated from audio devices. The environment flags
alone do not provide isolation.

```sh
set -eu
export VESPERTINE_TRUEHD_SCENE="$PWD/authored-scene.mlp"
export VT_SIM=1 VESPERTINE_CI_NO_AUDIO=1
kit=vt/Packages/VespertineKit
trial=bedhold/bench/vespertine
set -- --package-path "$kit" -c release -Xswiftc -enable-testing \
  --scratch-path "$PWD/build" -j 4 --build-system native -debug-info-format none --disable-sandbox
swift build "$@" --build-tests
for suite in CIAudioIsolationTests SceneRecoveryTests TrueHD JOC SceneMix
do
  swift test "$@" --skip-build --filter "$suite"
done
python3 "$trial/stage.py" "$kit" sh -ec '
  swift build "$@" --build-tests
  swift test "$@" --skip-build --filter BedholdStreamTests/short > short.log
  swift test "$@" --skip-build --filter BedholdStreamTests/long > long.log
' trial "$@"
python3 "$trial/report.py" short.log long.log
```

[The staging script](../bench/vespertine/stage.py) adds temporary targets
and restores the manifest on exit. [The trial](../bench/vespertine/StreamTests.swift)
runs the player control, default and retry. [The report](../bench/vespertine/report.py)
checks for missing rows, changed short returns and sample differences.

The short cases repeat the player's packet flips. Long tracks concatenate
90 TrueHD scenes or 225 DD+ clips. For spaced faults, flip the low bit of
the last byte of packets at 8%, 30%, 52%, 74% and 93%, rounding down
from zero-based packet counts. For clustered faults, move the 52% hit
to 300 TrueHD units or eight DD+ packets after the 30% hit. To interrupt
a check, move the 93% hit to packet 17,762 in TrueHD or 459 in DD+.
