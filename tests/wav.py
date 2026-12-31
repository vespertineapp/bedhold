# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the executable with temporary synthetic PCM, including bad headers."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import wave


def write(path, values, rate=48000):
    with wave.open(str(path), 'wb') as f:
        f.setparams((2, 2, rate, 0, 'NONE', ''))
        f.writeframes(struct.pack(f'<{len(values)}h', *values))


def check(ok, position, previous=None, fresh=None, back=None):
    global cases
    cases += 1
    args = [] if fresh is None else [str(fresh)]
    run = subprocess.run([sys.argv[1], scene, bed, str(position), dest, *args],
                         capture_output=True, timeout=10)
    assert run.returncode == (0 if ok else 1) or (not ok and run.returncode == 2), run.stderr
    assert b'Sanitizer' not in run.stderr and b'runtime error' not in run.stderr, run.stderr
    if not ok:
        if previous is None:
            assert not dest.exists()
        else:
            assert dest.read_bytes() == previous
        return
    with wave.open(str(dest), 'rb') as f:
        assert f.getparams()[:4] == (2, 2, 48000, frames)
        values = struct.unpack(f'<{2 * frames}h', f.readframes(frames))
    marker = 'none' if back is None else str(back)
    assert run.stdout.decode().strip() == (
        f'bed_start={position} gain={2 if position >= 4800 else 1:.6f} object_start={marker}')
    overlap = min(position, 240)
    for i, actual in enumerate(values):
        t = min(1, max(0, (i // 2 - position + overlap + 1) / max(1, overlap)))
        if back is not None and i // 2 >= back:
            t = max(0, 1 - (i // 2 - back + 1) / 240)
        gain = 2 if position >= 4800 else 1
        expected = objects[i] * (1 - t) + gain * mix[i] * t
        assert abs(actual - expected) <= 0.501, (position, i, actual, expected)
    dest.unlink()


cases = 0
frames = 8011
mix = [i * 251 % 16001 - 8000 for i in range(2 * frames)]
objects = [-2 * x for x in mix]
with tempfile.TemporaryDirectory() as temp:
    scene, bed, dest = [Path(temp) / name for name in ('a.wav', 'b.wav', 'out.wav')]
    write(scene, objects)
    write(bed, mix)
    for at in [0, 1, 75, 240, 1024, 4799, 4800, 5987, frames - 1]:
        check(True, at)
    for bad in ['-1', '', '0x100', '3a', frames, 2**90]:
        check(False, bad)
    dest.write_bytes(b'keep')
    check(False, 17, b'keep')
    dest.unlink()
    original = bed.read_bytes()
    # Skip a padded ancillary chunk.
    bed.write_bytes(b'RIFF' + struct.pack('<I', len(original) + 2) +
                    original[8:12] + b'JUNK\x01\0\0\0x\0' + original[12:])
    check(True, 513)
    for data in [b'', original[:-1], original[:16] + b'\xff' * 4 + original[20:],
                 original[:22] + b'\0\0' + original[24:]]:
        bed.write_bytes(data)
        check(False, 23)
    write(bed, mix, 44100)
    check(False, 23)
    write(bed, mix[:-2])
    check(False, 23)
    write(bed, mix)
    for bad in ['-1', '', 7, 23, frames, '0.8', 2**64]:
        check(False, 23, fresh=bad)
    frames = 23019
    mix = [i * 251 % 16001 - 8000 for i in range(2 * frames)]
    objects = [-2 * x for x in mix]
    write(scene, objects)
    write(bed, mix)
    # Split mid-block, including the shortest successful window.
    for fresh in [5002, 9133, frames - 6144 - 6624]:
        check(True, 5001, fresh=fresh, back=fresh + 6144)
    for fresh in [frames - 6144 - 6623, frames - 6144, frames - 1]:
        check(True, 5001, fresh=fresh)
    check(True, 0, fresh=1)  # Double the reference level, so stay on channels.
    objects[2 * 6200:] = [0] * (2 * (frames - 6200))
    write(scene, objects)
    check(True, 5001, fresh=6200)  # Silent candidate against a healthy bed.
    mix = objects = [0] * (2 * frames)
    write(scene, objects)
    write(bed, mix)
    check(True, 101, fresh=1234)  # Quiet, no subsequent restart marker.
print(f'PASS: {cases} WAV cases')
