# What was measured

[Reproduce the plot](#four-seconds-of-synthetic-pcm) · [Cost and storage](#cost-and-storage) · [Library tests](#library-tests) · [Vespertine](#measurements-in-vespertine)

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

## Cost and storage

Measured on a Mac mini with Apple M5 Pro, 64 GB, arm64 macOS 27.2.1,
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
Here the handle occupies 136 bytes and each sample four. The program prints
ring bytes on every platform and the allocator’s rounded `malloc_size` on
macOS. These figures exclude caller buffers, allocator bookkeeping and the
rest of the process. At 12 channels, a separate full-size output buffer
takes another 711,168 bytes.

## Discrete LFE feeds

The [LFE mask test](../tests/masks.c) compares two ways to configure
the same feeds. One timeline starts with a mask and receives every
call. The other replaces a single LFE index with the mask and replays
only accepted calls. With 256 seeds on x86-64 Linux, 6,177 of 20,736
calls were rejected. All accepted calls produced identical samples and
status. Of 217 returns, 185 used multiple LFE feeds. Run `make fuzz`
to repeat the test alongside the other stateful checks.

## Library tests

Only synthetic PCM was used to test Bedhold. On the Mac above, the
[C suite](../tests/test.c) ran 4,825 timelines. It covers all 4,096 allowed
nonempty block sizes in mono and eight block sizes on each other layout
through 24 channels for the same fault, return and later fault. The
[WAV checks](../tests/wav.py) cover 39 cases. The [stateful test](../tests/fuzz.c)
uses 512 repeatable seeds, 41,472 calls, 12,362 rejected calls and 424
returns. See [Contributing](../CONTRIBUTING.md) for the commands.

Run `sh tools/coverage.sh` with Clang, llvm-profdata and llvm-cov.
For `bedhold.c` alone, the C suite with Apple LLVM 21 covered 182/182
lines, 12/12 functions and 177/180 branch outcomes (98.33%).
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
