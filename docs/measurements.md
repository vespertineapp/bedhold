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

Only synthetic PCM was used to test Bedhold. The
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

The player can finish a whole packet when a check reaches 6,624 pairs.
Bedhold stops at exactly 6,624. Extra samples can change a borderline
decision or a later gain calculation. Bedhold can also start on channels
before any scene has rendered. The reviewed player reports an error there.

## Measurements in Vespertine

These results belong to the player’s tests on damaged streams. They were
not obtained by running this library on recordings.

- The short tests covered 17 damaged copies of one TrueHD scene and 20
  damaged copies of two Dolby Digital Plus streams. After fitting a
  single gain to an independent channel decode, the largest bed residuals
  were 3.57 × 10⁻⁹ and 4.00 × 10⁻⁷ of full scale respectively. Fades
  were within 10⁻⁶ of the expected blend.
- With the level check, **25 of 37 returned to objects**. The samples
  after those return fades matched the clean render exactly. **12 stayed
  on channels**. One remaining window was too quiet to judge at −103 dBFS.
  The figures describe a small collection of deliberately damaged copies.
- The longer tests repeated short inputs to make three-minute tracks.
  With five faults per track, playback returned once, then stayed on
  channels after the next fault. In ten-second windows, loudness drift
  from the clean render reached **0.62 LU** for Dolby Digital Plus 7.1.4,
  0.38 LU for 9.1.6 and 0.09 LU for TrueHD. A frozen unweighted gain can
  drift as the content changes. Repetition limits what we can infer about
  the dynamics of a full song.

Nobody has done a listening test. Timing, level and sample comparisons
cannot establish audibility or prove correct object positions.
