# API reference

[Header](../Sources/CBedhold/include/bedhold.h) · [Swift wrapper](../Sources/Bedhold/Bedhold.swift) · [Player loop](integration.md) · [Method](method.md)

## Units and limits

One frame contains one interleaved `float` per speaker, in the caller’s
channel order. Frame zero starts the timeline. Both inputs use that order,
origin and sample rate. Use finite samples with absolute value at most 64.
Bedhold does no clipping. Leave headroom downstream for a gain of two.

| Name | Value | Meaning |
| --- | ---: | --- |
| `BH_RATE` | 48,000 | Frames per second |
| `BH_MAX_CHANNELS` | 24 | Maximum width of a frame |
| `BH_MAX_BLOCK` | 4,096 | Maximum frames in **each** input per call |
| `BH_FADE` | 240 | Normal hold and fade length |
| `BH_DWELL` | 6,144 | Fresh aligned pairs needed before a restart can count |
| `BH_WINDOW` | 6,624 | Pairs checked from a restart, including both reserves |
| `BH_MAX_LAG` | 4,096 | Maximum bed frames awaiting a render |
| `BH_MAX_OUTPUT` | 14,816 | Safe output capacity in frames for any call |
| `BH_NONE` | `UINT64_MAX` | Absent handoff, reserved even on a very long timeline |

## Ownership

```c
typedef struct bh bh;
bh_error bh_create(bh **instance, int channels, int lfe);
void bh_destroy(bh *instance);
```

`bh_create` writes a new opaque handle to `*instance` on success. Supply
1–24 channels. Pass the zero-based index of the low-frequency effects
channel, or −1 if absent. Its samples contribute to gain estimation and
playback, and are left out of the return energy sums. Creation allocates
all storage once. On failure the destination is unchanged.

Use each handle serially, including queries. Separate timelines can run
independently. Call `bh_destroy` once when finished, even after `BH_END`.
It accepts `NULL` and discards any pending output.

### Multiple LFE feeds

```c
bh_error bh_create_with_lfe_mask(bh **instance, int channels, uint32_t mask);
bh_error bh_set_lfe_mask(bh *instance, uint32_t mask);
```

Set bit `i` for each discrete LFE column after routing. A zero mask
clears the selection. Bits outside the layout return `BH_RANGE`.
Each marked column still plays, contributes to gain estimation and
fades with the mix. The return checks skip all marked columns. If all
columns are marked, every check sees a quiet window and the bed keeps
playing after a fault. Count the feeds in the audio even if a receiver
sends one feed to several subwoofers.

Use `bh_create_with_lfe_mask` for the default policy. To preserve other
creation options, call `bh_set_lfe_mask` on a newly created handle.
It replaces the initial LFE index or previous mask. After the first bed
frame, fault or end event, it returns `BH_STATE`. Failed calls leave
the selection unchanged.

Swift provides `try Bedhold(channels: 24, lfeMask: 3)` for feeds in
columns 0 and 1, and `try timeline.setLFEMask(3)` for a new timeline.

## Processing

```c
bh_error bh_process(bh *instance, bh_event event,
                    const float *bed, size_t bed_frames,
                    const float *scene, size_t scene_frames,
                    float *output, size_t capacity, size_t *written);
```

- Supply a live handle and a writable `written`. A sample pointer may be
  `NULL` only for a count or capacity of zero. All buffers must be valid
  for their stated size. Keep `output` and `written` separate from each
  other and from both inputs. Input storage is borrowed for this call.
- **Every count is in frames.** Reserve at least
  `received - released + bed_frames` using the status before this call,
  even if you expect no output. A reusable array of
  `BH_MAX_OUTPUT * channels` floats always suffices. Pass `BH_MAX_OUTPUT`
  as its capacity.
- `BH_OK` consumes all input. Use exactly `*written` output frames, possibly
  zero or more than this call’s bed count. Their source positions start at
  the previous `released`. Errors leave the timeline, output and `*written`
  unchanged. A rejected candidate can be a successful call that emits bed.
- The next scene frame pairs with the oldest unmatched bed frame. Scene
  may catch up with zero new bed frames. It may never run ahead, even if
  the current mode would discard it. Pending frames include held **pairs**
  as well as unmatched bed, so pending and lag can differ.

### Events (`bh_event`)

Events take effect before the call’s samples. Split at the exact boundary.
All six allow empty input. Only `BH_END` requires it. No event is valid
after a successful end.

| Event | When to send it | Effect |
| --- | --- | --- |
| `BH_AUDIO` | Ordinary continuation | Pair available input. On channels, send bed alone. Any accompanying scene is validated and discarded. |
| `BH_WAIT` | Bed only, rendering delayed | Queue unmatched frames in objects or verification. On channels, emit the bed immediately. |
| `BH_FAULT` | Bed only, next unrendered frame lost | Fade held objects to bed and release queued bed. During verification abandon the candidate. On channels continue there. |
| `BH_FRESH` | On channels with fewer than three charged attempts and no previous return | Start a candidate at the next bed frame. This call may supply its opening samples. |
| `BH_SYNC` | During verification at an intact restart in the scene | Start a check if already warm. An early marker is ignored. Another marker during a check leaves the current window in place. |
| `BH_END` | Once, after draining the renderer | Emit a fully paired scene tail unchanged. Treat missing scene as a fault, or release an incomplete candidate on the bed. Enter finished mode. |

### Status

```c
bh_error bh_get_status(const bh *instance, bh_status *status);
```

Copies a snapshot to a non-null destination, even after end. The four
`bh_mode` values are `BH_OBJECTS` (initial or returned scene),
`BH_CHANNELS` (bed), `BH_VERIFYING` (warming, waiting for a restart or
checking) and `BH_FINISHED` (drained). A decoder can be well ahead of the
speakers. Use positions for a [listener display](../examples/playhead.cpp).

| `bh_status` field | Type | Meaning |
| --- | --- | --- |
| `mode` | `bh_mode` | Current processing mode |
| `received`, `released` | `uint64_t` | Total bed frames accepted and output frames emitted. Equal after end. |
| `bed_start` | `uint64_t` | Fault position just after the fade to channels, possibly zero |
| `object_start` | `uint64_t` | Start of the fade back, set only after the full check succeeds |
| `final_bed` | `uint64_t` | Fault position after a return, just past the later fade to channels |
| `gain` | `float` | Linear multiplier for bed samples. Starts at 1, stays within 0.5–2. |
| `attempts` | `int` | Charged candidates including one in progress, 0–3. A timeout after an inconclusive quiet check refunds one. |

All three positions start at `BH_NONE`. A forward fade can finish at the
end of input, so its marker may equal the stream length.

### Results (`bh_error`)

| Value | Meaning |
| --- | --- |
| `BH_OK` | Success (zero) |
| `BH_ARGUMENT` | Missing required pointer, scene with wait or fault, or input with end |
| `BH_RANGE` | Invalid channel count, LFE index, event, input length, allocation size or a received count that would reach or exceed `BH_NONE` |
| `BH_MEMORY` | Creation could not allocate storage |
| `BH_STATE` | Fresh or sync unavailable, or processing after end |
| `BH_ALIGNMENT` | Scene ahead of available bed, or an active scene would lag by more than 4,096 frames without a fault |
| `BH_CAPACITY` | Output cannot hold pending and incoming bed frames |
| `BH_SAMPLE` | Nonfinite sample or magnitude greater than 64 in either input |

## Swift

Import the `Bedhold` product. The final class `Bedhold` owns and releases
the handle. Use the same serial access and disjoint buffers as in C.

```swift
public init(channels: Int, lfe: Int? = nil) throws
public let channels: Int
public static let maxBlockFrames: Int
public static let maxOutputFrames: Int
public var status: Status { get }
@discardableResult
public func process(_ event: Event,
                    bed: UnsafeBufferPointer<Float> = .init(start: nil, count: 0),
                    scene: UnsafeBufferPointer<Float> = .init(start: nil, count: 0),
                    into output: UnsafeMutableBufferPointer<Float>) throws -> Int
```

Buffer lengths count **samples** and must divide evenly by `channels`.
The result counts **frames**. Pass `nil` for an absent LFE. Omitting an
input supplies an empty buffer. The two static limits mirror
`BH_MAX_BLOCK` and `BH_MAX_OUTPUT`.

- `Event` has `.audio`, `.wait`, `.fault`, `.fresh`, `.sync` and `.end`.
- `Mode` has `.objects`, `.channels`, `.verifying` and `.finished`.
- `Status` exposes `mode: Mode`, `received` and `released` as `UInt64`,
  `bedStart`, `objectStart` and `finalBed` as `UInt64?` (`nil` when absent),
  `gain: Float` and `attempts: Int`.
- `Failure` conforms to `Error`. Its cases follow the C errors in order,
  `.argument`, `.range`, `.memory`, `.state`, `.alignment`, `.capacity`
  and `.sample`. Partial frames also throw `.alignment`.
