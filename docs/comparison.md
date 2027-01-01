# Synthetic comparison

[Method and results](measurements.md#synthetic-comparison) · [Generator](../bench/recovery.c)

Each fault gets one fresh renderer. Wait is the time from the initial
fault to the start of the return fade. A dash means the bed kept playing.
The inverted signal and wrong tones show why a level check alone cannot
verify a render.

| Signal | Faults | Default returns | Retry returns | Wait in either mode (ms) |
| --- | ---: | ---: | ---: | ---: |
| Tone | 5 | 1 | 3 | 178 |
| Noise | 5 | 1 | 3 | 178 |
| Speech envelope | 5 | 1 | 3 | 178 |
| Moving object | 5 | 1 | 3 | 178 |
| Independent noise | 5 | 1 | 3 | 178 |
| Local difference - tone | 1 | 0 | 0 | — |
| Local difference - speech envelope | 1 | 0 | 0 | — |
| Local difference - moving object | 1 | 0 | 0 | — |
| One marker - independent noise | 1 | 1 | 1 | 178 |
| Silence | 1 | 0 | 0 | — |
| Persistent level difference | 1 | 0 | 0 | — |
| Silent scene | 1 | 0 | 0 | — |
| Active scene over silence | 1 | 0 | 0 | — |
| Inverted samples | 1 | 1 | 1 | 178 |
| Wrong tone - 9 kHz | 1 | 1 | 1 | 178 |
| Wrong tone - 750 Hz | 1 | 1 | 1 | 178 |
