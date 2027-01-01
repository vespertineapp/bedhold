# Bedhold

Bedhold keeps audio playing when a renderer loses the data that places
sounds around the room. It fades from rendered objects to the intact
channel mix (the **bed**) at the same source position. The bed keeps
the gain measured before the fault. By default, Bedhold can fade back
to objects once per track. It was built for [Vespertine](https://vespertineapp.com).

![The decoder supplies a rendered scene and the channel bed. Bedhold pairs the two mixes and sends one output to the speakers.](docs/images/path.svg)

<p align="center">
  <strong>C11 · Swift · 48 kHz · 1–24 channels</strong><br>
  <a href="docs/integration.md">Player guide</a> ·
  <a href="docs/api.md">API</a> ·
  <a href="docs/method.md">How it works</a> ·
  <a href="docs/measurements.md">Measurements</a>
</p>

## Checked retries

If objects fail again after a return, your player can start a fresh
renderer and fade back when it passes a new check. Retries are off by
default. Enable them when creating the track.

- C uses `bh_create_with_options(&track, 2, -1, BH_RETRY)`.
- Swift uses `try Bedhold(channels: 2, options: .retry)`.

The initial level check stays the same. After a spent attempt, a return
needs at least one second on channels since the latest loss. Bedhold
also checks correlation and frequency balance. A marginal match needs
another passing window. [Mark each intact restart](docs/integration.md#checked-retries)
while the renderer is being checked.

**The track has three attempts.** A return, rejection, interruption or
excessive lag spends one. A two-second timeout spends one unless the
last completed window was quiet. If the last attempt fails, playback
stays on channels. If it succeeds, objects play until the next loss.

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
build/bedhold-wav build/demo/scene.wav build/demo/bed.wav 48000 build/another-output.wav 137856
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

For longer streams, see the [decode loop](docs/integration.md#a-decode-loop)
and the [C++ playhead example](examples/playhead.cpp).

## Guarantees and tests

| With valid input | Check |
| --- | --- |
| A clean paired stream drains unchanged, even with a delayed renderer. | [Latency and end](tests/test.c#L159) |
| A fault preserves source positions, with up to 5 ms of fade and a bed gain of 0.5–2. | [Fade samples](tests/test.c#L76) · [Gain limits](tests/test.c#L101) |
| Splitting the same aligned timeline into different blocks preserves samples. | [All block sizes in mono](tests/test.c#L231) · [Random splits](tests/options.c#L325) |
| A return requires a complete level check. A quiet comparison can defer it. | [Acceptance boundaries](tests/test.c#L255) · [Quiet windows](tests/test.c#L304) |
| A late candidate cannot slip through. By default a fault after a return stays on channels. A retry requires a new renderer and another full check. | [Full rings](tests/test.c#L364) · [Two faults](tests/test.c#L215) · [Three returns](tests/options.c#L67) |
| Rejected calls leave the timeline unchanged. | [Invalid inputs](tests/test.c#L418) · [Stateful fuzzing](tests/fuzz.c#L38) |

## Limits

The player must check packet integrity and supply aligned audio. Bedhold
cannot repair a damaged bed or verify object positions. An inverted signal
or the wrong tone can pass the initial level check. See the
[synthetic controls](docs/comparison.md) and
[stream measurements](docs/measurements.md#measurements-in-vespertine).

## Credit and license

Please credit **Bedhold, by Alexander Szeremeta (Vespertine)** and link to
[vespertineapp.com](https://vespertineapp.com). [Citation](CITATION.cff)
· [Earlier work and contributions](CONTRIBUTING.md) · [Security](SECURITY.md)

Copyright © 2026 Alexander Szeremeta. Licensed under the
[Apache License, Version 2.0](LICENSE). You can use Bedhold in open and
closed players, and change it. When you ship it, include the license, pass
on the [NOTICE](NOTICE) with your credits, and mark the files you changed.

Dolby, Dolby Atmos, Dolby TrueHD and Dolby Digital Plus are trademarks of
Dolby Laboratories. Vespertine is independent of Dolby Laboratories.
Bedhold is not a Dolby technology.
