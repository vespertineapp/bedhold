# Synthetic comparison

[Protocol and limitations](measurements.md#synthetic-comparison) · [Generator](../bench/recovery.c)

The baseline uses the original constructor. The comparison enables both options.

## Returns

Wait is the source time from the fault to the start of the first return fade.
A dash means no return. The last seven cases are controls, where returning
can be a mistake.

| Signal | Faults | Before | Both | Wait before (ms) | Wait both (ms) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Tone | 5 | 1 | 3 | 178 | 178 |
| Noise | 5 | 1 | 3 | 178 | 178 |
| Speech envelope | 5 | 1 | 3 | 178 | 178 |
| Moving object | 5 | 1 | 3 | 178 | 178 |
| Independent noise | 5 | 1 | 3 | 178 | 338 |
| Local difference - tone | 1 | 0 | 1 | — | 338 |
| Local difference - speech envelope | 1 | 0 | 1 | — | 338 |
| Local difference - moving object | 1 | 0 | 1 | — | 338 |
| One marker - independent noise | 1 | 1 | 0 | 178 | — |
| Silence | 1 | 0 | 0 | — | — |
| Persistent level difference | 1 | 0 | 0 | — | — |
| Silent scene | 1 | 0 | 0 | — | — |
| Active scene over silence | 1 | 0 | 0 | — | — |
| Inverted samples | 1 | 1 | 0 | 178 | — |
| Wrong tone - 9 kHz | 1 | 1 | 0 | 178 | — |
| Wrong tone - 750 Hz | 1 | 1 | 1 | 178 | 338 |

Across the five repeated-fault tracks, returns went from **5 to 15 of 25**.
Full scene output after the initial faults, excluding fades, went from
14.06 to 32.10 seconds out of 75.

## Bed only

Absolute difference from the clean scene in LU, using ungated K-weighted
energy. Each row has 21 overlapping ten-second windows. The last row
includes every case, including the reversal.

| Signal | Mean before | Mean both | Peak before | Peak both |
| --- | ---: | ---: | ---: | ---: |
| Two tones | 0.360 | 0.200 | 0.698 | 0.400 |
| Tone and noise bursts | 0.392 | 0.216 | 0.732 | 0.416 |
| Speech envelope and noise | 0.387 | 0.214 | 0.687 | 0.393 |
| Moving object | 0.214 | 0.131 | 1.212 | 0.652 |
| Independent noise | 0.190 | 0.132 | 1.244 | 0.669 |
| Fixed ratio | 0.000 | 0.000 | 0.000 | 0.000 |
| Indistinguishable sections | 0.337 | 0.337 | 0.698 | 0.698 |
| Fast changes | 0.268 | 0.019 | 0.268 | 0.068 |
| Reversed relationship | 0.385 | 0.555 | 0.698 | 0.987 |
| All cases | 0.281 | 0.200 | 1.244 | 0.987 |
