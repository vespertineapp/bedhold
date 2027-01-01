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
input in the call. A later fault sets `final_bed`. By default the rest of
the timeline plays on channels.

## Checked retries

Pass [`BH_RETRY`](api.md#ownership) to allow more than one return.
Both policies charge `BH_FRESH` immediately and share the same limit
of three charged attempts per timeline. An attempt ends on success,
rejection, fault, excessive lag or timeout. The timeout occurs before
bed frame 96,001 of the attempt. Only a timeout with a quiet window as
the latest completed comparison refunds a charge.

Until a charge is spent, use the default test above. With retry enabled,
`attempts > 1` during verification means an earlier renderer spent a
charge. The new renderer still needs 6,144 fresh pairs. A sync can open
a window only once 48,000 frames have been released since the latest
loss (`final_bed` if set, otherwise `bed_start`). A rejection leaves that
clock running. Unmatched bed received in advance does not count.

For example, a fault at frame zero can lead to a return at 6,144.
If the scene fails at 12,768, the earliest retry marker is 60,768.
Each check holds one window. When Bedhold defers, it releases the bed
and waits for another intact restart in the same attempt.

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

In the [controls](comparison.md), the initial level test accepted inversion
and both wrong tones. The player must still check renderer integrity.
