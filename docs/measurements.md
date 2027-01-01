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
and 15 of 25 with retries. Three separate single-fault tests raise the
clean scene by 2.1 dB through the first comparison. All three recovered
at the next marker with retries. None did with the default. Independent
noise took an extra 160 ms and lost its return altogether with only
one marker. A gap of 2.1 dB that persisted never passed. Inversion and
a 9 kHz replacement failed the extra checks. Both policies accepted
a 750 Hz replacement for 500 Hz. These are deliberate counterexamples
to the idea that a level test can establish integrity.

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
cover 20,608 calls, 5,549 rejected calls and 186 returns, including 62
later returns. A second instance sees only accepted calls. Its samples
and status must agree with the original through the drain. The
[option tests](../tests/options.c) compare aligned runs to randomly split
ones with delayed rendering on all 24 layouts. See
[Contributing](../CONTRIBUTING.md) for the commands.

Run `sh tools/coverage.sh` with Clang, llvm-profdata and llvm-cov.
For `bedhold.c` alone, the default and option suites with Apple LLVM 21
covered 283/283 lines, 15/15 functions and 249/252 branch outcomes (98.81%).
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

Vespertine `13fac353` reproduced the original set of 37 damaged copies.
The player and Bedhold with both options off gave **identical output bits
on all 37**. The player tests fitted one gain to a separate channel
decode. The largest residuals were 3.57 × 10⁻⁹ of full scale for TrueHD
and 4.00 × 10⁻⁷ for DD+. The outgoing fades were within 10⁻⁶ of the
expected blend. The 25 return fades and tails had zero reported error.

Each cell gives **returns / seconds of full object output**, including
the clean opening. The 37 copies total 50 seconds.

| Source | Off | Retry | Follow | Both |
| --- | ---: | ---: | ---: | ---: |
| TrueHD, 17 copies | 12 / 28.643 | 12 / 28.643 | 12 / 28.643 | 12 / 28.643 |
| DD+ 7.1.4, 10 | 6 / 5.357 | 6 / 4.717 | 6 / 5.357 | 6 / 4.717 |
| DD+ 9.1.6, 10 | 7 / 5.513 | 4 / 4.150 | 7 / 5.513 | 4 / 4.150 |
| All | 25 / 39.513 | 22 / 37.510 | 25 / 39.513 | 22 / 37.510 |

Counting only full object output **after** a return gives 17.966 s for
off and follow, 15.963 s for retry and both. Every accepted return
matched the clean samples. Each of off and follow passed 10,797,440
post-fade sample comparisons, each of retry and both 9,382,016.
Retry delayed four returns per DD+ layout by 7,680 frames (160 ms).
It lost two returns at packet 10 and one at packet 14 in DD+ 9.1.6.
The two flips in packet 10 were in different bytes. Retry changes the
evidence needed even on the initial attempt.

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

The off column below is Bedhold's default. The Swift player returned once
per track at the same positions. Its peak errors in TrueHD, DD+ 7.1.4
and DD+ 9.1.6 were 0.093222, 0.617570 and 0.379234 LU.

| Source | Options | Returns | Full object seconds | Mean absolute LU | Peak absolute LU |
| --- | --- | ---: | ---: | ---: | ---: |
| TrueHD | Off | 1 | 53.650 | 0.065459 | 0.093220 |
| | Retry | 3 | 130.759 | 0.025845 | 0.094179 |
| | Follow | 1 | 53.650 | 0.065367 | 0.093089 |
| | Both | 3 | 130.759 | 0.025826 | 0.094113 |
| DD+ 7.1.4 | Off | 1 | 53.712 | 0.433602 | 0.617609 |
| | Retry | 3 | 130.524 | 0.172208 | 0.617457 |
| | Follow | 1 | 53.712 | 0.433605 | 0.617609 |
| | Both | 3 | 130.524 | 0.172267 | 0.617623 |
| DD+ 9.1.6 | Off | 1 | 53.712 | 0.263679 | 0.379249 |
| | Retry | 3 | 130.364 | 0.104162 | 0.379416 |
| | Follow | 1 | 53.712 | 0.263676 | 0.379249 |
| | Both | 3 | 130.364 | 0.104476 | 0.380557 |

Retry used all three attempts on each track. The last two faults got
no return. Mean error fell on all three tracks, while peak error rose
slightly in TrueHD and DD+ 9.1.6. Follow alone changed each mean by
less than 0.0001 LU. Adding it to retry raised the DD+ 9.1.6 peak by
0.00114 LU. These differences describe the repeated fixtures only.

The damaged long outputs differed between the player and Bedhold off.
The player's successful checks took 6,640 pairs for TrueHD and 7,680
for DD+. Bedhold resumes accumulating ordinary pairs after exactly
6,624. The next fault can therefore use a different gain. The two
default runs' absolute errors began to differ in the window containing
the second fault and were within 0.00004 LU in every window.

There were **zero wrong acceptances in 118 Bedhold returns** across the
short and long damaged runs, counting each option set once. Every clean
short input and every clean 180-second track matched the normal player
bit for bit with all four settings (24 comparisons).

### Cost on the five-fault tracks

CPU columns give median thread CPU milliseconds per second of audio
across three passes, with the change from off in parentheses. Longest
calls are maxima in milliseconds across those passes. CPU and elapsed
maxima can come from different calls. The timed Bedhold call is
`bh_process` at the Swift boundary. The enclosing decoder refill includes
packet reads, rendering, routing, Bedhold, buffer copies and test
instrumentation. The two columns overlap. Opening files, scoring the
completed output and device I/O are outside these measurements.

| Format | Options | Bedhold CPU | Refill CPU | Longest Bedhold CPU / wall | Longest refill wall |
| --- | --- | ---: | ---: | ---: | ---: |
| TrueHD | Off | 0.947 | 9.413 | 0.111 / 0.247 | 2.334 |
|  | Retry | 1.118 (+0.171) | 12.943 (+3.530) | 0.108 / 0.240 | 2.329 |
|  | Follow | 1.601 (+0.654) | 10.251 (+0.838) | 0.090 / 0.378 | 2.211 |
|  | Both | 1.660 (+0.713) | 13.027 (+3.614) | 0.104 / 0.253 | 2.392 |
| DD+ 7.1.4 | Off | 0.709 | 22.366 | 0.113 / 5.004 | 49.063 |
|  | Retry | 0.807 (+0.098) | 49.885 (+27.519) | 0.175 / 0.962 | 23.875 |
|  | Follow | 1.242 (+0.533) | 21.911 (-0.455) | 0.174 / 0.406 | 16.415 |
|  | Both | 1.714 (+1.005) | 68.716 (+46.351) | 0.474 / 50.202 | 215.728 |
| DD+ 9.1.6 | Off | 0.929 | 25.228 | 0.192 / 42.510 | 245.591 |
|  | Retry | 1.168 (+0.239) | 59.093 (+33.865) | 0.302 / 0.301 | 21.122 |
|  | Follow | 1.743 (+0.814) | 26.294 (+1.066) | 0.269 / 2.215 | 15.922 |
|  | Both | 1.950 (+1.020) | 60.351 (+35.123) | 0.356 / 3.763 | 19.571 |

For comparison, the Swift control used 8.178, 20.389 and 24.297 CPU
ms/s for refills in the same format order. Retry kept the object
renderer running for about 77 additional seconds per track. Its extra
decoder cost was substantially larger than the cost of the checks.

Across **all** clean and damaged calls, the largest Bedhold CPU time was
0.571 ms on a short DD+ 9.1.6 copy with both options. The longest elapsed
call was 111.736 ms with retry on clean DD+ 9.1.6. In that run no Bedhold
call used more than 0.135 ms of thread CPU. The longest decoder refill
took 320.381 ms elapsed. On damaged inputs the longest elapsed times
were 50.202 ms for Bedhold and 245.591 ms for a refill. Timing includes
clock overhead. Elapsed time includes time off CPU on a shared Mac.
These observations give no upper bound on latency.

### Reproduce the stream tests

Use a disposable Vespertine checkout at `13fac353` named `vt` alongside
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
for suite in CIAudioIsolationTests SceneRecoveryTests TrueHD JOC
do
  swift test "$@" --skip-build --filter "$suite"
done
python3 "$trial/stage.py" "$kit" sh -ec '
  swift build "$@" --build-tests
  swift test "$@" --skip-build --filter BedholdStreamTests/short > short.log
  for pass in 1 2 3
  do
    swift test "$@" --skip-build --filter BedholdStreamTests/long > "long$pass.log"
  done
' trial "$@"
python3 "$trial/report.py" short.log long1.log long2.log long3.log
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
74% and 93% of the packet count, rounding the index down. Each track
has 8,640,000 frames. The loudness test uses the player's continuous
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
