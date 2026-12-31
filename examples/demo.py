# SPDX-License-Identifier: GPL-3.0-or-later
"""Write a four-second stereo scene, its centered bed and, optionally, a recovery."""
import argparse
from math import cos, pi, sin
from pathlib import Path
from struct import pack
import subprocess
import wave

RATE = 48000
FAULT = RATE
RETURN = 3 * RATE
FRESH = RETURN - 6144


def generate(directory):
    directory.mkdir(parents=True, exist_ok=True)
    scene, bed = bytearray(), bytearray()
    for i in range(4 * RATE):
        t = i / RATE
        # Equal-power pan, left at 1 s and right at 3 s. Keep phase across mixes.
        pan = pi / 4 - pi / 5 * sin(pi * t / 2)
        tone = 12000 * cos(2 * pi * 500 * (i + 0.5) / RATE)
        scene.extend(pack('<hh', round(tone * cos(pan)), round(tone * sin(pan))))
        center = round(0.8 * tone / 2**0.5)
        bed.extend(pack('<hh', center, center))
    for name, data in [('scene.wav', scene), ('bed.wav', bed)]:
        with (directory / name).open('xb') as file, wave.open(file, 'wb') as wav:
            wav.setparams((2, 2, RATE, 0, 'NONE', ''))
            wav.writeframes(data)


def render(directory, program):
    generate(directory)
    return subprocess.check_output(
        [program.resolve(), directory / 'scene.wav', directory / 'bed.wav',
         str(FAULT), directory / 'out.wav', str(FRESH)], text=True, timeout=30)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('program', nargs='?', type=Path, help='path to bedhold-wav')
    args = parser.parse_args()
    try:
        if args.program:
            print(render(args.directory, args.program), end='')
            print(args.directory / 'out.wav')
        else:
            generate(args.directory)
    except FileExistsError as error:
        parser.error(f'{error.filename} already exists. Choose a new directory.')
