# Bedhold

When the data that places sounds around a room is damaged, the same
stream may still carry an intact channel mix, the **bed**.
Bedhold fades to that mix at the same sample position, using a gain
measured before the fault. By default it can fade back once after checking a
fresh render. It was made for [Vespertine](https://vespertineapp.com), the free
Mac music player, where it arrives in version 1.5.

![The decoder supplies a rendered scene and the channel bed. Bedhold pairs the two mixes and sends one output to the speakers.](docs/images/path.svg)

<p align="center">
  <strong>C11 · Swift · 48 kHz · 1–24 channels</strong><br>
  <a href="docs/integration.md">Player guide</a> ·
  <a href="docs/api.md">API</a> ·
  <a href="docs/method.md">How it works</a> ·
  <a href="docs/measurements.md">Measurements</a>
</p>

## Try it in a minute

You need Make, a C11 compiler and Python 3. Run this from a fresh checkout.

```sh
make -j 4 demo
```

Open `build/demo/out.wav` in a waveform viewer. A tone moves left,
centers on the bed at **1 second** and returns to the scene on the right
at **3 seconds**. The [generator](examples/demo.py) leaves `scene.wav` and
`bed.wav` beside it. Nothing plays automatically. The demo refuses to
overwrite files. Use `make -j 4 BUILD=build/another demo` for a new copy.

![Measured stereo levels coincide on the bed for two seconds. The two enlarged fades show the scene and bed trading weight over five milliseconds.](docs/images/output.svg)

[Rebuild the plot](docs/measurements.md#four-seconds-of-synthetic-pcm) or
change the fault. The [WAV example](examples/bedhold-wav.c) takes matching
48 kHz PCM16 files, a zero-based fault frame, a new output path and an
optional frame where fresh rendering begins. Omit the last argument to
stay on channels. A fresh start requests a check, with no guarantee of
return. The example assumes no LFE and clips to PCM16 when writing.

```sh
build/bedhold-wav build/demo/scene.wav build/demo/bed.wav 48000 out.wav 137856
```

## Use it in a player

Feed both mixes as interleaved floats in the same speaker order. Your
player checks integrity and reports faults. Bedhold keeps up to 240 good
pairs so the fade can finish at the missing frame. Put it on the decode
worker before the playback queue. Processing uses no allocation, locks
or files.

![A five-millisecond fade to channels ends at the fault. After warm-up, a checked restart allows a five-millisecond fade back.](docs/images/timeline.svg)

Both examples below hold two stereo frames, then report a fault. The
output is `(0.5, 0.5)` followed by `(1, 0)`. Counts are **frames**. In a
player, consume the output of every successful call, including the drain.

### C

Run `make -j 4`. Include [bedhold.h](Sources/CBedhold/include/bedhold.h)
and link `build/libbedhold.a` and `-lm`. [CMake, pkg-config and SwiftPM](docs/integration.md#build-and-link)
are also supported.

```c
#include "bedhold.h"
#include <stdio.h>

int main(void)
{
    bh *track;
    if (bh_create(&track, 2, -1) != BH_OK) return 1;
    float bed[] = {0, 1, 1, 0}, scene[] = {1, 0, 0, 1}, out[4];
    size_t n;
    bh_error e = bh_process(track, BH_AUDIO, bed, 2, scene, 2, out, 2, &n);
    if (e == BH_OK)
        e = bh_process(track, BH_FAULT, NULL, 0, NULL, 0, out, 2, &n);
    if (e == BH_OK) {
        for (size_t i = 0; i < n; ++i)
            printf("%g %g\n", out[2*i], out[2*i + 1]);
        e = bh_process(track, BH_END, NULL, 0, NULL, 0, out, 2, &n);
    }
    bh_destroy(track);
    return e != BH_OK;
}
```

### Swift

```swift
import Bedhold

let track = try Bedhold(channels: 2)
let bed: [Float] = [0, 1, 1, 0]
let scene: [Float] = [1, 0, 0, 1]
var output = [Float](repeating: 0, count: 4)
try output.withUnsafeMutableBufferPointer { out in
    try bed.withUnsafeBufferPointer { mix in
        try scene.withUnsafeBufferPointer { objects in
            _ = try track.process(.audio, bed: mix, scene: objects, into: out)
        }
    }
    let n = try track.process(.fault, into: out)
    print(Array(out.prefix(n * track.channels)))
    _ = try track.process(.end, into: out)
}
```

For longer streams, see the [worked player loop](docs/integration.md#a-decode-loop)
and the [C++ playhead example](examples/playhead.cpp).

## Optional retries and gain adjustment

Use `bh_create_with_options(&track, 2, -1, BH_RETRY | BH_FOLLOW)` or
`try Bedhold(channels: 2, options: [.retry, .follow])`. You can enable
either option alone. The original constructors keep the original behavior.

- **Retry** preserves the initial level check. After a charged success
  or failure, later checks require at least a second on channels and
  stronger evidence. Some need two complete windows. Three charged
  attempts cover the entire track. A quiet timeout refunds its slot.
- **Follow** learns which gain ratios recur at different bed levels and
  frequencies. It can move up to 0.75 dB from the frozen estimate, at
  most 0.5 dB per second on channels, subject to float rounding.

On five [synthetic tracks](docs/comparison.md), returns rose from 5 to
15 across 25 faults. In nine separate bed-only tests, mean absolute
ten-second level error fell from 0.281 to 0.200 LU. A changed relationship
between the mixes made one test worse. A single restart could also be
insufficient. See the [method](docs/method.md#optional-policies) and
[player changes](docs/integration.md#using-the-options) before opting in.

## Guarantees and tests

| With valid input | Check |
| --- | --- |
| A clean paired stream drains unchanged, even with a delayed renderer. | [Latency and end](tests/test.c#L159) |
| A fault preserves source positions, with up to 5 ms of fade and a bed gain of 0.5–2. | [Fade samples](tests/test.c#L76) · [Gain limits](tests/test.c#L101) |
| Splitting the same aligned timeline into different blocks preserves samples. | [All block sizes in mono](tests/test.c#L231) |
| A return requires a complete level check. A quiet comparison can defer it. | [Acceptance boundaries](tests/test.c#L255) · [Quiet windows](tests/test.c#L304) |
| A late candidate cannot slip through. By default a fault after a return stays on channels. A retry requires a new renderer and another full check. | [Full rings](tests/test.c#L364) · [Two faults](tests/test.c#L231) · [Optional policies](tests/options.c) |
| Rejected calls leave the timeline unchanged. | [Invalid inputs](tests/test.c#L418) · [Stateful fuzzing](tests/fuzz.c) |

## Limits

Bedhold cannot repair a damaged bed, detect a missed update or verify
object positions. It needs access to both mixes. The standalone tests use
synthetic signals.

In the [Vespertine stream tests](docs/measurements.md#measurements-in-vespertine),
retry and the default each matched Vespertine `a9e9de3a` bit for bit on
37 damaged copies. Both returned on **25 of 37** at the same frames,
with 39.513 seconds of full object audio out of 50.

On three 180-second tracks with five spaced faults, retry increased
returns from one to three and full object time from about 54 to 130–131
seconds per track. Mean ten-second loudness error fell on all three.
Two peaks rose slightly. A hit during cooldown cost no attempt in the
test adapter. An interrupted check cost one, leaving two returns.
Losing the scene after spending all three attempts left the rest on
channels.

Across the short inputs and three long fault patterns, all 166 accepted
returns matched the clean samples after the fade. All 24 clean comparisons
matched the player bit for bit. The initial level test also accepted
inversion and wrong tones in synthetic controls. The caller must check
packet integrity. These tests did not assess audibility.

## Credit and licence

Please credit **Bedhold, by Alexander Szeremeta (Vespertine)** and link to
[vespertineapp.com](https://vespertineapp.com). [Citation](CITATION.cff)
· [Earlier work and contributions](CONTRIBUTING.md) · [Security](SECURITY.md)

Copyright © 2026 Alexander Szeremeta. Licensed under the
[Apache License, Version 2.0](LICENSE). You can use Bedhold in open and
closed players, and change it. When you ship it, include the licence, pass
on the [NOTICE](NOTICE) with your credits, and mark the files you changed.

Dolby, Dolby Atmos, Dolby TrueHD and Dolby Digital Plus are trademarks of
Dolby Laboratories. Vespertine is independent of Dolby Laboratories.
Bedhold is not a Dolby technology.
