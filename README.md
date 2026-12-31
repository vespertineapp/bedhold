# Bedhold

When the data that places sounds in a room is damaged, the same stream
may still carry a good channel mix. We call that mix the **bed**. Bedhold
fades from the rendered objects to the bed at the same sample position,
using a gain measured while both versions were playing. It can fade back
once, after checking a fresh render.

Alexander Szeremeta created Bedhold for [Vespertine](https://vespertineapp.com).
The library works on interleaved 48 kHz float PCM with 1–24 channels. Your
player decodes the two versions, maps them to the same speaker layout and
reports faults. There are no codecs or third-party dependencies here.

## Try it

A C11 compiler, the standard math library and Make are enough to build.
The example takes two matching 48 kHz, 16-bit PCM WAV files. This command
places a fault at frame 96,000, two seconds in. The output path must be new.

```sh
make -j 4
build/bedhold-wav scene.wav bed.wav 96000 out.wav
```

The example stays on the bed after the fault. It rounds and clips to PCM16
when writing the file. The library does no clipping.

## Use it in a player

Link `build/libbedhold.a` and `-lm`. Include
[`bedhold.h`](Sources/CBedhold/include/bedhold.h). This small example
shows a fault after two good stereo frames. The bed takes half of the
mix at frame zero and all of it at frame one.

```c
#include "bedhold.h"

int main(void)
{
    bh *track;
    if (bh_create(&track, 2, -1) != BH_OK) return 1;
    float scene[] = {1, 0, 0, 1};
    float bed[] = {0, 1, 1, 0, 0.2f, 0.3f};
    float out[6];
    size_t n;
    bh_error e = bh_process(track, BH_AUDIO, bed, 2, scene, 2, out, 3, &n);
    if (e == BH_OK)  /* Both frames are still held. */
        e = bh_process(track, BH_FAULT, bed + 4, 1, NULL, 0, out, 3, &n);
    /* On success, n is 3. Consume out before the next call. */
    if (e == BH_OK)
        e = bh_process(track, BH_END, NULL, 0, NULL, 0, out, 3, &n);
    bh_destroy(track);
    return e != BH_OK;
}
```

Use one instance per timeline, on one thread at a time. The last creation
argument is the zero-based LFE channel, or −1 if absent. Creation reserves
both rings. Processing allocates nothing, takes no locks and uses no files.

Each input can hold 0–4,096 **frames** per call. One frame contains one
sample per channel. Samples must be finite with magnitude at most 64.
Use separate output storage for `BH_MAX_OUTPUT * channels` floats, or allow
the pending frames plus this call's bed frames. Read the number of frames
written on every call, including the final flush. Output can come in bursts,
so put this stage upstream of the playback queue.

| Signal | What to feed |
| --- | --- |
| `BH_AUDIO` | Bed and scene in time order. On channels, bed alone is enough. |
| `BH_WAIT` | Bed only. Later scene frames pair with the oldest unmatched bed frames. The renderer may lag by up to 4,096 frames. |
| `BH_FAULT` | Split at the next missing scene frame. Supply bed only. During verification this cancels the candidate. |
| `BH_FRESH` | Start a fresh renderer on intact data while on channels. Continue with `BH_AUDIO`. |
| `BH_SYNC` | Mark an intact restart at the next scene frame. Send this after at least 6,144 continuous fresh frames, then continue with `BH_AUDIO`. |
| `BH_END` | Supply no more input. Release a clean tail unchanged, treat unmatched bed frames as a fault, or drop an incomplete return. |

Split calls at signal positions. A zero-frame signal is valid. Excess lag
rejects a candidate. For the primary scene, excess lag returns `BH_ALIGNMENT`
so the caller can drain the renderer or report a fault.

`bh_get_status` reports frames received and released, mode, gain, attempts
and three optional positions. `bed_start` and `final_bed` mark the next
frame after the forward fade. `object_start` marks the start of the reverse
fade. All are zero-based, with `BH_NONE` for an absent transition. A player
can show the change when its playhead reaches these positions.

An error consumes nothing. For example, on `BH_SAMPLE` from damaged scene
PCM, discard that render and resubmit the good bed with `BH_FAULT`.
Never skip a missing bed interval. Supply replacement frames on the same
clock or stop. Recreate the timeline and replay its history for an exact seek.

The [Swift package](Sources/Bedhold/Bedhold.swift) wraps the same C code.
`try Bedhold(channels: 2)` creates a stereo timeline. Its
`process(_:bed:scene:into:)` borrows sample buffers and returns a frame
count. The same positions are available through `status`.

## How it works

- **Hold.** Retain the newest 240 good frame pairs, five milliseconds at
  48 kHz. A renderer waiting on another packet has time to catch up.
- **Measure.** Sum the squares of good, aligned samples across all channels.
  At a fault, freeze the bed gain at `sqrt(scene energy / bed energy)`,
  limited to 0.5–2. Use unity before frame 4,800 or when either energy is
  at most 10⁻⁷. A fault at frame zero starts directly on the bed.
- **Fade.** For the N held pairs, mix `scene × (1 − t) + bed × gain × t`
  with t running from 1/N to 1. The last good frame reaches the bed. There
  is no jump forward or backward in the source.
- **Check.** After warm-up and a restart marker, hold 6,624 pairs. Compare
  the fresh render with the bed at its frozen gain, leaving LFE out of both
  sums. The levels must agree within 1.5 dB. If the bed is at or below
  −70 dBFS mean square and the candidate at or below −60 dBFS, play that
  window on channels and wait for another marker. A louder candidate
  against such a quiet bed fails. Both thresholds count all channel slots.
- **Return.** On agreement, fade back over 240 frames. The window includes
  6,144 more verified frames and a 240-frame reserve for another fault.
  Each candidate gets at most two seconds. Three attempts are allowed.
  A timeout after an inconclusive quiet window refunds the attempt. After
  one return, another fault leaves the timeline on channels.

## What was measured

**In Vespertine.** The player was tested on 17 damaged copies of one short
TrueHD scene and 20 damaged copies of two Dolby Digital Plus streams.
After fitting one gain to a separate channel decode, the largest bed errors
were 3.57 × 10⁻⁹ and 4.00 × 10⁻⁷ of full scale respectively. The fades were
within 10⁻⁶ of the expected mix. With the level check, **25 of 37**
returned to objects and matched the clean render exactly after the fade.
The other 12 stayed on channels.

In three-minute tests made by repeating the short inputs, five faults led
to one return and then a long stretch on channels. The frozen gain left
a difference of up to **0.62 LU** from the clean render over ten seconds.
Unweighted power matching cannot track changes in perceived loudness.
Nobody has done a listening test.

**In this library.** Tests use synthetic signals only. Against Vespertine's
PCM recovery logic, 68 synthetic timelines matched sample for sample,
including the handoff positions. The library uses exactly 6,624 frames
for a check. The player can include the rest of a decoder packet, which
can change a decision near a threshold. The library can also start on
channels before any successful render.

```sh
make -j 4 test fuzz      # C tests and WAV checks (Python 3)
make -j 4 CC=clang sanitize
swift test -j 4          # Swift 5.9 or newer
```

## Limits and earlier work

Bedhold cannot detect a bad object update, restore a damaged bed or
verify the placement of objects. Timing and level can agree even when
a renderer has the wrong position or trim. The caller must check packet
integrity and continuity. A system renderer or receiver that hides one
mix cannot supply both inputs.

Backward-compatible channel mixes are established practice. [FFmpeg's
DTS decoder](https://ffmpeg.org/doxygen/trunk/dcadec_8c_source.html)
can fall back to the core when an extension fails. If you know of an
earlier player or paper combining a sample-aligned switch, a gain measured
in advance from the same stream and a visible change for the listener,
please tell us so we can credit it.

## Credit and licence

Please credit **Bedhold, by Alexander Szeremeta (Vespertine)** and link to
[vespertineapp.com](https://vespertineapp.com). See [CITATION.cff](CITATION.cff).

Copyright © 2026 Alexander Szeremeta. Licensed under the
[GNU General Public License, version 3 or later](LICENSE).

Dolby, Dolby Atmos, Dolby TrueHD and Dolby Digital Plus are trademarks of
Dolby Laboratories. Vespertine is independent of Dolby Laboratories.
Bedhold is not a Dolby technology.
