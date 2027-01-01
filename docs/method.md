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

## Optional policies

The rules above describe the original constructors. The two
[options](api.md#ownership) work independently. Neither changes the rings,
the fade lengths or the order in which frames leave the queue.

### Later returns and uncertain comparisons

With `BH_RETRY` the initial attempt uses the same level rule, warm-up,
sync and fade as the default. `BH_FRESH` charges the renderer before it
can produce evidence. During a check, `attempts > 1` therefore means
a previous renderer already spent a slot. Only then use the additional
evidence below and the one-second cooldown.

- A level failure, including a gap just over 1.5 dB, ends the initial
  attempt. So does a fault or excessive lag during verification. Start
  over with a fresh renderer. None of that evidence carries over.
- A quiet window is inconclusive. `defer` releases that bed and keeps
  the renderer warm. The next sync in the same attempt uses the same rule.
  A timeout refunds a slot if the last complete window was quiet. With
  no earlier charge, the next renderer still gets the default rule.
  A timeout without that refund spends the slot.
- A return spends a slot. A fault in a returned scene immediately fades
  to channels. A new `BH_FRESH`, the full warm-up and an intact `BH_SYNC`
  are required before returning again.

On a retry, the restart's source position must be at least 48,000 frames
past the **start of this channel interval** (`final_bed` if set, otherwise
`bed_start`). A rejected renderer does not start a new interval. Time
on the bed before opening the next renderer counts. Unmatched bed received
in advance does not shorten the wait.

This asymmetry limits switching without delaying a fault. Each accepted
check has already secured 6,144 full scene frames between the two possible
fades. After a return and another loss the bed gets at least a second.
The three charged attempts cover the whole timeline. A success always
costs one, so there can be at most three returns. The shortest sequence
that changes the old limit starts with a fault at zero.

```text
FRESH + 6144 pairs, SYNC + 6624 pairs     return at 6144
FAULT at 12768, FRESH + 47999 pairs
SYNC + 1 pair                             too early, still on channels
SYNC + 6624 pairs                         return at 60768
```

**Evidence.** Keep the window length fixed. Shortening it would spend
the dwell or fade reserve. Holding two windows at once would exceed the
queue budget. Instead, vary the number of complete windows and play the
bed for every inconclusive one. Every successful fade starts at the
marker of the window that actually passed. A sync during a window never
restarts the check.

For non-LFE samples, use the scaled bed `R` and fresh scene `S`. Let
`Δ` subtract the previous frame of the same channel, omitting the first
frame of each channel. Use the same energy sums `A`, `D` and floor `Q`
as above.

```text
gap = abs(10 log10(A / D))
rho = Σ(S R) / sqrt(A D)
h(X) = 0.5 sqrt(Σ(ΔX)² / ΣX²)
distance = abs(h(S) - h(R))
```

The normalized dot product can be small for legitimate changes in
panning. Strong negative values warn of cancellation in the fade.
The first difference gives a sinusoid of frequency `f` a relative weight
near `abs(sin(π f / 48000))` after the factor of one half. This measures
a broad shift toward higher frequencies. Many spectra give the same
number. No channel positions can be inferred from it.

Apply these checks in order.

1. Keep the original quiet deferral and the rejection for a quiet reference
   with a conspicuous scene or a silent candidate over an active reference.
2. Reject the attempt if the gap exceeds 3 dB, `rho < −0.5`, or the
   distance exceeds 0.25.
3. If the gap exceeds 1.5 dB or `A ≤ Q`, release the bed and wait for a
   new sync. A local mismatch gets another chance within the same two
   seconds. It can never pass on its own.
4. A pass needs confirmation if the smaller energy is at most `10Q`,
   the gap exceeds 1 dB, `rho < 0.5`, or the distance exceeds 0.10.
   Accept such a pass only if the previous complete comparison in this
   attempt also passed. Otherwise release the bed and wait for a new sync.
   A quiet window or a mismatch clears that evidence.
5. Accept a stronger pass directly.

The original timeout and projected lag checks apply throughout. A timeout
refunds the attempt only if the last complete check was quiet. A later
nonquiet deferral removes the refund. These thresholds are engineering
choices. In the [controls](comparison.md), the initial level test accepted
inversion and both wrong tones. Only the player can establish renderer integrity.

### Following the bed

With `BH_FOLLOW`, the cumulative frozen estimate at each fault remains
the anchor. The extra estimator learns from **ordinary paired** frames
only. It does not train on warm-up, checked windows or bed output.
It discards partial intervals at a transition between objects and bed.

For each 4,800-frame interval compute bed energy and `h(B)` above, omitting
LFE. Divide energy by 4,800 times the full channel count for the level.
Group the bed into six bins by two cuts in `h` (0.08 and 0.4) and one
level cut (mean square 0.001). Equality goes to the higher bin. During
object playback, skip intervals where either mix has mean square at most
10⁻⁶. For the rest, keep the count, running mean and sum of squared
deviations from the mean of the non-LFE energy ratio in dB.

During bed playback, classify each completed interval from the bed alone.
If the bed is too quiet, hold the current gain. If a bin has fewer than
five observations or population standard deviation above 0.35 dB, move
back toward the anchor. Otherwise let `a` be the anchor in dB and `m` the
bin mean. Target the midpoint `(a + m) / 2`, limited to `a ± 0.75 dB`
and to the original linear range 0.5–2. The next frame can start moving
toward this target.

The midpoint minimizes the larger distance to the two estimates. **If**
the required gain in dB lies between them, the unclipped midpoint has
error at most `abs(a − m) / 2`. Clipping and slew add at most their
respective distances from the midpoint and the target. Outside that
assumption there is no bound on error against a missing scene. For the
same history and bed, a renderer could equally well have become louder
or softer. What is bounded is the change from the anchor. Any interval
of unweighted bed energy changes by at most 0.75 dB relative to its
frozen version within one bed run, since each squared multiplier lies
within the corresponding power bounds. This does not bound a filtered
loudness difference from a different signal.

On each emitted bed frame, clamp the target between the previous linear
gain divided and multiplied by 1.00000119926. This is just under 0.5 dB
per second at 48 kHz in double precision. Round to float for playback.
A check uses the gain at the start of its window, constant through a
successful return fade. If it fails, all withheld bed frames advance
the estimator as they leave the queue. A later fault measures a new
anchor and uses the ordinary fault fade. The slew limit applies within
each bed run. No estimator reads the caller's block size.
