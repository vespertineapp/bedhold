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

[The generator](../examples/demo.py) pans a 500 Hz test tone with equal
power across stereo. It puts the same tone in the center of the bed at
80% of the scene’s amplitude. The bed gain measured by Bedhold is about
1.25. At one second the left-heavy scene fails. At three seconds, after
the level check, the scene returns on the right.

[The plot script](../examples/plot.py) runs the same executable in a
temporary directory. It reads the actual PCM16 output and computes
`10 log₁₀(mean(sample²) / 32768²)` for each channel every 480 frames.
Each 10 ms interval contains five tone cycles. The centered channels
coincide between fades.

For each fade frame, solve `out = a × scene + b × gain × bed` in stereo.
The bed cancels in the difference, so
`a = (outL − outR) / (sceneL − sceneR)`. Substitute that value in the
left equation to recover `b`. The tone’s half-sample phase offset and pan
keep the divisors nonzero in both fades. The script checks **every fitted
weight** against the ramp within 0.005, allowing for PCM16 rounding.
It also checks both handoff positions, the scaled bed and the unchanged
scene outside the fades. This fit depends on this particular signal.

## Synthetic comparison

[All results](comparison.md) · [PCM and scoring](../bench/recovery.c) · [Report](../tools/compare.py)

Run `make -s CC=clang compare` and compare `build/comparison.md` with
the checked-in report. The same stereo inputs run through the original
constructor, each option alone and both together. The report checks the
aggregate improvements and that the two options isolate as expected on
these signals. This is a development set. The cases helped select the
policies and do not predict the success rate on other tracks.

With the original commit available locally, also build that version in
isolation. The report checks its rows, including a checksum over every
output sample, against the current default on the same host. All 25 rows
matched on arm64 macOS with Apple Clang 21 and contraction disabled.

```sh
mkdir -p build/baseline
git show be9a1f0:Sources/CBedhold/bedhold.c > build/baseline/bedhold.c
git show be9a1f0:Sources/CBedhold/include/bedhold.h > build/baseline/bedhold.h
clang -O2 -std=c11 -ffp-contract=off -DORIGINAL -Ibuild/baseline \
    bench/recovery.c build/baseline/bedhold.c -lm -o build/baseline/run
make -s CC=clang compare ORIGINAL=build/baseline/run
cmp build/comparison.md docs/comparison.md
```

### Return opportunities

Start each track with a second of healthy pairs. Offer one fresh renderer
50 ms after each fault. Mark a restart at 178 ms and every 160 ms after
that, except in the single-marker test. Five tracks have faults three
seconds apart, five per track. The second and third returns start no
sooner than 1.138 seconds after loss on this grid. The budget prevents a
fourth or fifth return. The full scene count excludes both fades.

Across these tracks, 5 of 25 losses recovered with the default policy
and 15 of 25 with retries. All single-fault cases got one renderer.
A 2.1 dB mismatch ended that attempt for both policies, even if local
to the opening check. Independent noise returned at 178 ms with either
policy, even with only one marker. Both accepted inversion and 9 kHz and
750 Hz replacements for 500 Hz. These deliberate counterexamples show
why packet integrity must be checked separately. The stricter checks
are exercised on later attempts in [the boundary tests](../tests/options.c).

### Bed-only level error

Train on two five-second sections, A and B, then lose the scene at ten
seconds and supply only the bed for thirty seconds. Repeat the sections
in the order B, B, A, A, B, B. The fast case alternates every 250 ms.
The nominal scene gains relative to the bed are −0.65 and +0.65 dB.
One control stays at +1 dB and another swaps the two gains after loss.
The moving source pans with equal power. The speech-like source uses a
voiced harmonic sum and a changing envelope. The independent noise
streams share amplitude changes but use separate samples.

Filter the actual output and the clean scene continuously from frame
zero with the 48 kHz K-weighting filters in
[ITU-R BS.1770-5, Annex 1, Tables 1 and 2](https://www.itu.int/rec/R-REC-BS.1770-5-202311-I/).
Check the meter with a 997 Hz full-scale sine on one channel, within
0.01 of −3.01 LKFS. For ten-second windows starting every second from
10 through 30 seconds, sum the filtered squares over time and both
channels. Report `abs(10 log10(output energy / clean energy))` in LU.
This is an ungated level difference. No integrated loudness gate or
speaker layout assumptions beyond stereo enter the calculation. The
189 windows overlap and are not independent observations.

Mean absolute error fell from 0.281 to 0.200 LU and peak error from
1.244 to 0.987 LU across all nine cases. There was no useful change
for indistinguishable bed sections. Reversing the relationship made the
peak worse, from 0.698 to 0.987 LU. The bed alone contained no warning.

**Rejected design.** Aiming at the full learned ratio with a 1 dB cap
and the same 0.5 dB/s slew gave a mean of 0.242 LU and a peak of
1.260 LU. The reversal made that peak larger than the frozen baseline,
and fast changes raised the peak from 0.268 to 0.286 LU. The midpoint
and a narrower 0.75 dB cap reduced this risk. The [method](method.md#following-the-bed)
explains the remaining limit.

## Cost and storage

The 0.1.0 release was measured on a Mac mini with Apple M5 Pro, 64 GB, arm64 macOS 27.2.1,
Apple Clang 21.0.0 (clang-2100.3.34.2), `-O2 -ffp-contract=off`. Run
`make -j 4 CC=clang bench` to repeat the [benchmark](../bench/bench.c).
Use a clean build when changing compilers.

| Channels | Objects, CPU ms per audio s | Bed, CPU ms per audio s | Requested bytes | Allocated bytes |
| ---: | ---: | ---: | ---: | ---: |
| 2 | 0.340 | 0.258 | 171,656 | 180,224 |
| 8 | 0.720 | 0.556 | 686,216 | 688,128 |
| 12 | 1.017 | 0.648 | 1,029,256 | 1,032,192 |
| 16 | 1.278 | 0.849 | 1,372,296 | 1,376,256 |

One instance, 480 frames per call, repeating synthetic buffers. Each mode
gets one second of warm-up. The table reports the median of seven passes
of 30 seconds of audio each, using process CPU time from `clock()`. In
object mode the benchmark supplies both mixes. After a fault it supplies
only the bed. Timing
includes argument checks and output writes. Creation, the fault, verification,
decoding, routing, device I/O and queueing are outside the timed loops.
These are steady costs on one shared Mac. They say little about the worst
call, particularly when a check releases thousands of frames at once.

The single allocation requests `sizeof(bh) + 2 × 10720 × channels × sizeof(float)`.
In 0.1.0 the handle occupied 136 bytes and each sample four. The program prints
ring bytes on every platform and the allocator’s rounded `malloc_size` on
macOS. These figures exclude caller buffers, allocator bookkeeping and the
rest of the process. At 12 channels, a separate full-size output buffer
takes another 711,168 bytes.

The current handle occupies 432 bytes on arm64, including 296 bytes for
the level estimator even with both options off. The rings and public
status size are unchanged. Run `build/bench` and `build/bench --both`
after `make bench`. Here are process CPU milliseconds per second of audio
in a separate run on a shared arm64 Mac, Apple Clang 21, same flags.
Each cell is the median of three invocations of the benchmark above,
in the order original, current default, both. Timing varies with load.
These loops do not exercise the extra work at a verification decision.

| Channels | Original objects / bed | Default objects / bed | Both objects / bed |
| ---: | ---: | ---: | ---: |
| 2 | 0.591 / 0.365 | 0.625 / 0.377 | 0.850 / 0.665 |
| 8 | 1.198 / 0.894 | 1.159 / 0.900 | 1.980 / 1.584 |
| 12 | 1.644 / 1.207 | 1.650 / 1.079 | 2.824 / 2.127 |
| 16 | 2.009 / 1.352 | 1.996 / 1.389 | 3.549 / 2.586 |

## Library tests

The standalone tests use synthetic PCM. The
[C suite](../tests/test.c) ran 4,825 timelines. It covers all 4,096 allowed
nonempty block sizes in mono and eight block sizes on each other layout
through 24 channels for the same fault, return and later fault. The
[WAV checks](../tests/wav.py) cover 39 cases. The [stateful test](../tests/fuzz.c)
uses 512 repeatable seeds, 41,472 calls, 12,362 rejected calls and 424
returns with the default policy. Another 128 seeds with both options
cover 20,608 calls, 5,537 rejected calls and 187 returns, including 67
later returns. A second instance sees only accepted calls. Its samples
and status must agree with the original through the drain. The
[option tests](../tests/options.c) compare aligned runs to randomly split
ones with delayed rendering on all 24 layouts. See
[Contributing](../CONTRIBUTING.md) for the commands.

Run `sh tools/coverage.sh` with Clang, llvm-profdata and llvm-cov.
For `bedhold.c` alone, the default and option suites with Apple LLVM 21
covered 290/290 lines, 17/17 functions and 255/258 branch outcomes (98.84%).
`build/coverage/branches.txt` shows each outcome. The unexercised paths
are the allocation-size overflow guard (unreachable for a valid layout
on this machine), allocation failure (no forced failure), and reaching
the reserved 64-bit frame count (over 12 million years of audio).
Line coverage includes partially exercised lines.

A separate comparison with Vespertine’s PCM recovery logic at revision
`10da9ce` used the same synthetic inputs on 12 and 16 channels. It replaced
packet decoding and routing with PCM injection. All **68 timelines and
14,165,004 interleaved float samples** matched bit for bit, including
lengths and handoff positions. The harness depends on the player source
and is outside this repository. This result covers those timelines only.

The player finishes the packet when a check reaches 6,624 pairs.
Bedhold stops at exactly 6,624. Extra samples can change a borderline
decision or a later gain calculation. Bedhold can also start on channels
before any scene has rendered. The reviewed player reports an error there.

## Measurements in Vespertine

### Short inputs

We tested the C library against Vespertine `a9e9de3a`. Both the default
and retry alone matched **every output bit** from the player on the
same 37 damaged copies, including the two fades. All four option sets
had the same fault positions, return positions and object time. Follow
changed samples on channels. Each setting passed 10,797,440 post-fade
sample comparisons against the clean object render.

| Source | Copies | Returns | Full object frames including the opening | Seconds |
| --- | ---: | ---: | ---: | ---: |
| TrueHD | 17 | 12 | 1,374,840 | 28.643 |
| DD+ 7.1.4 | 10 | 6 | 257,152 | 5.357 |
| DD+ 9.1.6 | 10 | 7 | 264,624 | 5.513 |
| All | 37 | 25 | 1,896,616 | 39.513 of 50 |

After the return fades alone, the total was 862,384 frames (17.966 s).

The 12 player runs that stayed on channels are below. Packet numbers
start at zero. Count a missing restart when no fresh audio ever began,
then check the time available after that audio started. This gives
two missing restarts, nine short endings, one quiet window and zero
failed level checks.

| Source | Damaged packet | Copies | Observation |
| --- | --- | ---: | --- |
| TrueHD | 2380 | 1 | No later major sync. |
| TrueHD | 2229 | 1 | The renderer opened at 2289, the last major sync. No restart produced audio. |
| TrueHD | 2124 | 1 | Audio began at 2289 with only 4,440 frames left to warm up. |
| TrueHD | 1967, 2006 | 2 | Audio began at 2169 with 9,240 frames left. The last sync was only 4,800 frames later, before the 6,144-frame warm-up ended. |
| Both DD+ layouts | 20 | 2 | Only 6,144 frames remained from the fresh packet. |
| Both DD+ layouts | 17 | 2 | The check got 3,104 of 6,624 required frames. |
| Both DD+ layouts | 15 | 2 | The check got 6,176 of 6,624 frames. |
| DD+ 7.1.4 | 14 | 1 | The final 7,712-frame player check measured −103.37 dBFS on the scaled bed. Too quiet to decide. |

### Five faults in 180 seconds

Each row represents one run. Object time excludes both fades. The errors
are the mean and maximum absolute loudness differences across 18 consecutive
ten-second windows against the clean object render.

| Source | Options | Returns | Full object seconds | Mean absolute LU | Peak absolute LU |
| --- | --- | ---: | ---: | ---: | ---: |
| TrueHD | Off | 1 | 53.650 | 0.065459 | 0.093220 |
|  | Retry | 3 | 130.408 | 0.026019 | 0.094171 |
|  | Follow | 1 | 53.650 | 0.065367 | 0.093089 |
|  | Both | 3 | 130.408 | 0.026000 | 0.094106 |
| DD+ 7.1.4 | Off | 1 | 53.712 | 0.433602 | 0.617609 |
|  | Retry | 3 | 130.620 | 0.170985 | 0.617521 |
|  | Follow | 1 | 53.712 | 0.433605 | 0.617609 |
|  | Both | 3 | 130.620 | 0.170988 | 0.617521 |
| DD+ 9.1.6 | Off | 1 | 53.712 | 0.263679 | 0.379249 |
|  | Retry | 3 | 130.460 | 0.105071 | 0.379383 |
|  | Follow | 1 | 53.712 | 0.263676 | 0.379249 |
|  | Both | 3 | 130.460 | 0.099298 | 0.357762 |

Retry spent all three attempts on returns. Losses four and five got no
return. The final channel intervals lasted 46.800–46.849 seconds. Mean
error fell in every layout, while peaks rose slightly in TrueHD and
DD+ 9.1.6. Follow alone moved each mean by less than 0.0001 LU.

### Faults during cooldown

After a return, the adapter waits at least 41,856 frames into the new
channel interval before opening a fresh renderer. Even the shortest
warm-up takes another 6,144 pairs. The extra hit 250 ms (TrueHD) or
256 ms (DD+) after the second fault occurred during that wait. It spent
no slot. The fourth hit caused the third return. Channels then played
the last 12.600–12.641 seconds after hit five.

| Source | Options | Returns | Full object seconds | Mean absolute LU | Peak absolute LU |
| --- | --- | ---: | ---: | ---: | ---: |
| TrueHD | Off | 1 | 53.650 | 0.065459 | 0.093220 |
|  | Retry | 3 | 164.629 | 0.008046 | 0.094305 |
|  | Follow | 1 | 53.650 | 0.065367 | 0.093089 |
|  | Both | 3 | 164.629 | 0.008040 | 0.094252 |
| DD+ 7.1.4 | Off | 1 | 53.712 | 0.433602 | 0.617609 |
|  | Retry | 3 | 164.988 | 0.052650 | 0.617219 |
|  | Follow | 1 | 53.712 | 0.433605 | 0.617609 |
|  | Both | 3 | 164.988 | 0.052653 | 0.617219 |
| DD+ 9.1.6 | Off | 1 | 53.712 | 0.263679 | 0.379249 |
|  | Retry | 3 | 164.668 | 0.035766 | 0.379243 |
|  | Follow | 1 | 53.712 | 0.263676 | 0.379249 |
|  | Both | 3 | 164.668 | 0.035019 | 0.369861 |

### Interrupted verification

Hit two discarded a pending check with 3,200 pairs in TrueHD and 3,072
in each DD+ layout. None of that candidate reached the output. Its
charge remained, so retry got two returns. From the fourth hit through
the end, 86.400–86.433 seconds played on channels.

| Source | Options | Returns | Full object seconds | Mean absolute LU | Peak absolute LU |
| --- | --- | ---: | ---: | ---: | ---: |
| TrueHD | Off | 1 | 53.298 | 0.065631 | 0.093206 |
|  | Retry | 2 | 91.283 | 0.046297 | 0.093866 |
|  | Follow | 1 | 53.298 | 0.065542 | 0.093082 |
|  | Both | 2 | 91.283 | 0.046255 | 0.093785 |
| DD+ 7.1.4 | Off | 1 | 53.424 | 0.436168 | 0.617263 |
|  | Retry | 2 | 91.270 | 0.306722 | 0.617476 |
|  | Follow | 1 | 53.424 | 0.436180 | 0.617263 |
|  | Both | 2 | 91.270 | 0.306749 | 0.617476 |
| DD+ 9.1.6 | Off | 1 | 53.424 | 0.262716 | 0.379118 |
|  | Retry | 2 | 91.110 | 0.184338 | 0.379438 |
|  | Follow | 1 | 53.424 | 0.261501 | 0.377368 |
|  | Both | 2 | 91.110 | 0.180220 | 0.371063 |

Across all three layouts and the short copies, **0 of 166** accepted
Bedhold returns differed from clean in either the raw candidate or the
full object output. All 24 clean comparisons matched the player bit for
bit. These counts cover the repeated fixtures only. The synthetic wrong
tones above still pass the initial level check.

We counted uninterrupted full object time between a return fade and
the next fade to channels. No interval reached 120 seconds. Only the
clustered plan reached 60 seconds, once per format (77.974–78.134 s).
A credit after a minute would have allowed one more attempt on that
plan. Whether it would have passed is untested. We kept the three
charges and did not add a refill.

### Cost on the spaced tracks

Thread CPU for the C call and the enclosing decoder refill is in
milliseconds per second of track. The object codec column is total
thread CPU milliseconds per track for opening, replacing and feeding
renderers while on channels, including verification. These timers
overlap. The refill includes reads, decoding, routing, copies and test
instrumentation. Scoring and device I/O are outside the timers.

| Format | Options | Bedhold CPU ms/s | Refill CPU ms/s | Object codec ms on channels | Longest Bedhold CPU / wall ms | Longest refill wall ms |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| TrueHD | Off | 1.654 | 16.965 | 5.073 | 0.153 / 0.329 | 4.170 |
|  | Retry | 2.181 | 25.452 | 14.790 | 0.205 / 0.972 | 12.652 |
|  | Follow | 2.911 | 20.006 | 6.004 | 0.168 / 2.210 | 5.371 |
|  | Both | 3.374 | 27.347 | 11.572 | 0.210 / 1.684 | 9.526 |
| DD+ 7.1.4 | Off | 0.721 | 21.164 | 20.709 | 0.117 / 0.211 | 10.745 |
|  | Retry | 0.890 | 48.485 | 73.651 | 0.142 / 0.142 | 10.952 |
|  | Follow | 1.261 | 21.774 | 20.284 | 0.131 / 0.200 | 10.380 |
|  | Both | 1.413 | 48.925 | 74.737 | 0.212 / 0.212 | 11.246 |
| DD+ 9.1.6 | Off | 0.929 | 24.374 | 23.847 | 0.174 / 0.173 | 12.233 |
|  | Retry | 1.230 | 58.624 | 99.733 | 0.201 / 79.899 | 539.317 |
|  | Follow | 2.030 | 32.689 | 30.059 | 0.235 / 1.333 | 28.692 |
|  | Both | 2.880 | 99.967 | 210.627 | 0.678 / 5.530 | 61.629 |

Across all short and long runs the largest Bedhold call used 0.678 ms
of thread CPU. The longest elapsed Bedhold call took 229.385 ms and the
longest elapsed refill took 1,885.637 ms. Elapsed time includes time off
CPU. This single pass on a shared Mac gives no latency bound.

### Reproduce the stream tests

Use a disposable Vespertine checkout at `a9e9de3a` named `vt` alongside
`bedhold`. This run used Swift 6.4 on arm64 macOS. Supply the player's
local codec frameworks, its two JOC fixtures and the separate 546,456-byte
TrueHD scene. The trial fails if the scene is missing or its digest differs
from `TrueHDScene.swift`. Keep the scene outside both repositories.

Run in a shell already isolated from audio devices. The environment
variables alone do not block device access. The isolation test must
report an empty device list. The commands below use the same release
configuration and separate standard output from compiler diagnostics.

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

[The staging script](../bench/vespertine/stage.py) temporarily adds a C
target and a test target to the package and restores the manifest on
exit. It compiles the private packet loops from that checkout, including
integrity checks, fresh decoder creation, delayed JOC output and the
final drain. [The test](../bench/vespertine/StreamTests.swift) uses the
player's own channel decoder and speaker routing. The Swift recovery
control is checked against a separate read through the player's normal
decoders. The four other runs link the C source directly so they test
the actual options and exact 6,624-frame decisions. In TrueHD, units
consumed before the fresh renderer can produce audio play on channels.
The test marks `BH_FRESH` at the start of renderable audio and checks the
two-second limit from opening the renderer. This adapter covers these
intact beds and continuous clocks only.

`BedholdStreamTests.short` repeats the byte flips in
`SceneRecoveryTests.trueHD` and `.joc`, including the evolution fields
and distinct flips in the same packet. `BedholdStreamTests.long` uses
`SceneLongTests.long` and the combined five-fault plan from `.damage`.
It concatenates 90 TrueHD scenes or 225 copies of each DD+ fixture.
Flip bit zero of the last byte of the packet at each of 8%, 30%, 52%,
74% and 93% of the packet count, rounding the index down. That is `long1`.
For `long2`, replace the 52% hit with a hit 300 TrueHD units or eight
DD+ packets after the 30% hit. For `long3`, replace the 93% hit with
one at packet 17,762 for TrueHD or 459 for DD+. Packet numbers start
at zero. Each track has 8,640,000 frames. The loudness test uses the player's continuous
K-weighting, speaker weights and loudness gates over 18 consecutive
ten-second windows. It reports absolute differences from the corresponding
clean object render. The synthetic comparison above uses a different meter.

Full object time excludes both 240-frame fades. For each return compare
every interleaved float's bits with the clean render from the end of the
return fade up to the next outgoing fade or the end of the track. Also
check the fresh renderer's samples from the return point through the
decision, including those under the fade. These tests can detect a wrong
return on these inputs. They cannot establish audibility or performance
on a full song with changing dynamics.
