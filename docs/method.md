# How the handoff works

[Implementation](../Sources/CBedhold/bedhold.c) · [API](api.md) · [Measurements](measurements.md)

The channel mix is already on the same clock as the rendered objects.
Keeping a short run of **both** lets the player start a fade *before* the
missing scene frame, even when it learns of the fault at that frame.

![The fade to channels ends at the fault. A fresh renderer warms for 128 ms or longer. A successful 138 ms check releases a return fade at the restart.](images/timeline.svg)

## Pair and hold

Let `S[f,c]` be the scene sample at source frame `f`, channel `c`, and
`B[f,c]` the corresponding bed sample. The bed advances the source clock.
Scene frames consume unmatched bed in order. A pair stays together even
across a buffer boundary. While playing objects, hold the newest 240 pairs
and release older scene frames unchanged.

At a fault, let `F = released + held`. This is the next unrendered position.
If the renderer is late, `F` precedes `received`. All held frames already
have both versions. Unmatched frames start at `F` and use the bed.

## Freeze the gain

During ordinary object playback, accumulate two sums in double precision,
in frame order and then channel order, including LFE and the held pairs.

```text
E_scene = Σ S[f,c]²
E_bed   = Σ B[f,c]²
```

Start with gain `g = 1`. At a fault in objects, update it only if
`F ≥ 4800`, `E_scene > 10⁻⁷` and `E_bed > 10⁻⁷`.

```text
g = float(min(2, max(0.5, sqrt(E_scene / E_bed))))
R[f,c] = float(g × B[f,c])
```

The square root converts an energy ratio to an amplitude ratio. Both
sums cover the same number of samples, so their mean factors cancel.
The floor here is on **sums**. It is separate from the quiet-window
threshold below. The gain stays fixed on channels and while checking a
return. Following a return, ordinary pairs resume adding to the existing
sums. Bed-only time, warm-up and the whole checked window contribute
nothing. A later fault uses the accumulated history and can update the
gain again. If a guard fails, the existing gain survives.

## Fade on the source clock

For the `N` held pairs, where `0 ≤ N ≤ 240`, use the same weight on
each channel. With zero held pairs, skip this loop. For `i = 0 … N−1`,

```text
f = F − N + i
t = float(i + 1) / float(N)
out[f,c] = S[f,c] × (1 − t) + R[f,c] × t
```

The scaled bed reaches full weight at `F − 1`. Starting with a fault at
zero therefore needs no imaginary lead-in. Emit the supplied bed at unity.
At a clean end, release the held scene without fading. Missing tail frames
trigger the same fault rule if their bed is present.

The weights sum to one. When both versions are identical a linear fade
preserves their level apart from rounding. Correlated mixes can otherwise
get louder with an equal-power fade. Opposite polarities can still cancel
during a linear fade. The products are rounded separately in single
precision, then added. The builds turn off floating-point contraction.
Avoid fast math, which can also invalidate checks for nonfinite input.

## Decide whether to return

1. `BH_FRESH` starts a new attempt on channels. Play the scaled bed while
   pairing at least 6,144 continuous fresh frames. A fault abandons the
   attempt. Only the caller can vouch for packet integrity and continuity.
2. `BH_SYNC` at a valid restart opens a window starting with the next
   scene frame. Call its source position `P`. Keep exactly 6,624 pairs.
   An early sync has no effect. A marker inside the window does not move
   `P`. If the stream ends early, release the bed.
3. Sum in double precision over channels other than LFE, then over the
   frames `P … P + 6623`. Use the already rounded scaled bed. Let `C`
   count **all** channel slots, including LFE.

```text
A = Σ fresh[f,c]²
D = Σ R[f,c]²
Q = 10⁻⁷ × 6624 × C
```

Apply these cases in order.

| Condition | Decision |
| --- | --- |
| `D ≤ Q` and `A ≤ 10Q` | Too quiet. Release the held bed and wait for another sync in this attempt. Warm-up stays complete. |
| `D ≤ Q` or `A = 0` | Reject. A conspicuous render over a quiet bed or silence over an active bed cannot pass. |
| `abs(10 × log10(A / D)) > 1.5` | Reject. Release the bed and end the attempt. |
| Otherwise | Accept, including equality at the 1.5 dB boundary. |

On success set `object_start = P`. Use the same fade formula for
`i = 0 … 239`, with `f = P + i`, `N = 240`, from `R` to the fresh scene.
Emit the following 6,144 scene frames and keep 240 pairs available for a
later fault. The decision thus releases 6,384 frames before any remaining
input in the call. That later fault sets `final_bed` and closes the return
path for this timeline.

## Budgets and design choices

At 48 kHz a millisecond is 48 frames. The timings below are engineering
judgements carried over from the player. No listening test established an
optimal fade, threshold or delay.

| Choice | Reason and trade-off |
| --- | --- |
| 48 kHz, 1–24 channels | One common player clock, room for large speaker layouts, bounded storage. No resampling or channel inference. |
| 240 pairs (5 ms) | Short look-behind for the transition, paid as steady latency. A short opening uses only the available pairs. |
| 4,800 frames (100 ms), sums above 10⁻⁷, gain 0.5–2 | Avoid basing a large correction on a tiny opening or near-zero energy. Clamp either direction to about 6 dB. |
| Sample magnitude ≤ 64 | Reject implausible PCM while leaving room above nominal full scale. This guard does not guarantee unclipped output. |
| 6,144 pairs (128 ms) before and after the return fade | Require continuous evidence on both sides of a restart. The 6,624-pair window adds the 240-frame return and a 240-frame reserve to the later dwell. |
| −70 and −60 dBFS | With a full-scale sample of 1, the mean-square floors are 10⁻⁷ and 10⁻⁶. The wider candidate allowance defers very quiet comparisons while rejecting a much louder result. |
| 1.5 dB | Exact returns in the player’s short tests differed from the frozen reference by 0.04–0.99 dB. The extra margin is a judgement. The test cannot check placement or polarity. |
| 4,096 frames per input and up to 4,096 frames of lag | Bound work and storage while allowing delayed blocks. Lag is tested on the projected balance of the whole call before accepting a return. |
| 96,000 bed frames (2 s), three attempts, one return | Bound each attempt and limit repeated switches. Before accepting bed frame 96,001 of an attempt, abandon it. A timeout after any inconclusive quiet window refunds that attempt. A fault, lag or failed level check gives no refund. |

A refund means three is a limit on **charged** attempts. A long quiet track
can start more renderers. The player can choose to stop trying sooner.
