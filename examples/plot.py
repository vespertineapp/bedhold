# SPDX-License-Identifier: GPL-3.0-or-later
"""Plot the WAV example's measured stereo levels and fitted fade coefficients."""
from math import log10
from pathlib import Path
from struct import iter_unpack
import sys
import tempfile
import wave

from demo import FAULT, RATE, RETURN, render


def read(path):
    with wave.open(str(path), 'rb') as wav:
        assert wav.getparams()[:4] == (2, 2, RATE, 4 * RATE)
        samples = list(iter_unpack('<hh', wav.readframes(4 * RATE)))
    assert len(samples) == 4 * RATE
    return samples


def levels(pcm, channel):
    step = RATE // 100  # 10 ms, five cycles
    for i in range(0, len(pcm), step):
        power = sum(pair[channel] ** 2 for pair in pcm[i:i + step])
        yield 10 * log10(power / step / 32768**2)


def weights(scene, bed, out, gain, start):
    # Solve the two channel equations. The centered bed cancels in L minus R.
    for i in range(start, start + 240):
        left, right = scene[i]
        x, y = out[i]
        a = (x - y) / (left - right)
        b = (x - a * left) / (gain * bed[i][0])
        t = (i - start + 1) / 240
        target = t if start == RETURN else 1 - t
        # PCM16 rounding is most visible near zero crossings.
        assert abs(a - target) < 0.005 and abs(b - (1 - target)) < 0.005
        yield a, b


def trace(style, points):
    path = ' '.join(f'{x:.1f},{y:.1f}' for x, y in points)
    return f'<polyline class="{style}" points="{path}"/>'


def plot(scene, bed, out, gain):
    lines = []
    for c, style in enumerate(('left', 'right')):
        lines.append(trace(style, ((80 + (i + 0.5) * 2.2, 96 + (-d - 10) * 9)
                                   for i, d in enumerate(levels(out, c)))))
    for x, start in [(80, FAULT - 240), (560, RETURN)]:
        pair = list(weights(scene, bed, out, gain, start))
        for c, style in enumerate(('scene', 'bed')):
            lines.append(trace(style, ((x + (i + 1) * 400 / 240, 536 - v[c] * 120)
                                       for i, v in enumerate(pair))))
    return HEADER + '\n'.join(lines) + '\n</g>\n</svg>\n'


HEADER = """<svg xmlns="http://www.w3.org/2000/svg" width="1000" height="610" viewBox="0 0 1000 610" role="img" aria-labelledby="title desc">
<title id="title">Four seconds through Bedhold</title>
<desc id="desc">The left channel grows louder until the scene fails at one second. Both output levels coincide on the centered bed. At three seconds the scene returns on the right. Two close views show the measured linear fades across 240 frames each.</desc>
<style>
  text { font: 18px Arial, sans-serif; fill: #47566c }
  .title { font-size: 23px; font-weight: bold; fill: #17273e }
  .paper { fill: #f4f7fa }
  .grid { stroke: #c1cedc }
  .guide { stroke: #667b94; stroke-dasharray: 5 5 }
  .left { stroke: #315abb }
  .right { stroke: #bb3467; stroke-dasharray: 8 6 }
  .scene { stroke: #00776f }
  .bed { stroke: #b55311; stroke-dasharray: 8 6 }
  @media (prefers-color-scheme: dark) {
    text { fill: #bdcce0 }
    .title { fill: #f0f5fc }
    .paper { fill: #101925 }
    .grid { stroke: #344760 }
    .guide { stroke: #869eba }
    .left { stroke: #8aafff }
    .right { stroke: #ff92bc }
    .scene { stroke: #55d9c0 }
    .bed { stroke: #ffb566 }
  }
</style>
<rect width="1000" height="610" rx="22" class="paper"/>
<text x="34" y="44" class="title">Output level</text>
<text x="210" y="44">10 ms RMS · dBFS</text>
<text x="796" y="44">Left</text><text x="913" y="44">Right</text>
<text x="34" y="365" class="title">Crossfade weights</text>
<text x="693" y="365">Scene</text><text x="863" y="365">Scaled bed</text>
<g fill="none" stroke-width="4">
  <path class="left" d="M744 38h40"/><path class="right" d="M861 38h40"/>
  <path class="scene" d="M641 359h40"/><path class="bed" d="M811 359h40"/>
</g>
<g fill="none" stroke-width="1.5">
  <path class="grid" d="M80 96H960 M80 141H960 M80 186H960 M80 231H960 M80 276H960 M80 416H480 M80 476H480 M80 536H480 M560 416H960 M560 476H960 M560 536H960"/>
  <path class="guide" d="M300 90V276 M740 90V276"/>
</g>
<g text-anchor="end">
  <text x="67" y="102">−10</text><text x="67" y="147">−15</text><text x="67" y="192">−20</text>
  <text x="67" y="237">−25</text><text x="67" y="282">−30</text>
  <text x="67" y="422">1</text><text x="67" y="482">½</text><text x="67" y="542">0</text>
  <text x="547" y="422">1</text><text x="547" y="482">½</text><text x="547" y="542">0</text>
</g>
<g text-anchor="middle">
  <text x="300" y="80">Fault</text><text x="740" y="80">Return</text>
  <text x="80" y="304">0 s</text><text x="300" y="304">1 s</text><text x="520" y="304">2 s</text>
  <text x="740" y="304">3 s</text><text x="960" y="304">4 s</text>
  <text x="80" y="573">−5 ms</text><text x="280" y="573">Into channels</text><text x="480" y="573">Fault</text>
  <text x="560" y="573">Return</text><text x="760" y="573">Back to objects</text><text x="960" y="573">+5 ms</text>
</g>
<g fill="none" stroke-width="3.5" stroke-linejoin="round">
"""


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        result = dict(field.split('=') for field in render(root, Path(sys.argv[1])).split())
        assert int(result['bed_start']) == FAULT and int(result['object_start']) == RETURN
        gain = float(result['gain'])
        assert abs(gain - 1.25) < 0.0001
        scene, bed, out = (read(root / f'{name}.wav') for name in ('scene', 'bed', 'out'))
        assert scene[:FAULT - 240] == out[:FAULT - 240] and scene[RETURN + 240:] == out[RETURN + 240:]
        for i in range(FAULT, RETURN):
            assert out[i][0] == out[i][1] and abs(out[i][0] - gain * bed[i][0]) < 0.51
        sys.stdout.write(plot(scene, bed, out, gain))
