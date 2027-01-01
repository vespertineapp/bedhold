# SPDX-License-Identifier: Apache-2.0
"""Build a local test with the player's packet loops. Run from the trial directory."""
import argparse
from contextlib import ExitStack
from pathlib import Path
import subprocess
import sys

here = Path(__file__).resolve().parent
core = here.parents[1] / "Sources/CBedhold"


def between(source, left, right):
    start = source.index(left)
    return source[start:source.index(right, start)]


def generate(kit):
    # These routines are private. Compile copies into the test, keeping the
    # packet gates, renderer calls, restart markers and drain in one place.
    audio = kit / "Sources/VespertineAudio"
    thd = (audio / "TrueHDObjectDecoder.swift").read_text()
    joc = (audio / "JOCDecoder.swift").read_text()
    thd = thd[thd.index("final class TrueHDTimeline {"):]
    meter = (kit / "Tests/VespertineAudioTests/SceneLongTests.swift").read_text()
    loop = between(meter, "            for i in 0..<n {", "            return n")
    loops = {
        "// INSERT METER": loop.replace("pcm.floatChannelData![c][i]", "pcm[i * channels + c]"),
        "// INSERT TRUEHD": between(thd, "    private func refill()", "    /// Decodes on"),
        "// INSERT CLOCK": thd[thd.index("private struct TrueHDClock {"):],
        "// INSERT JOC": between(joc, "    private func packet()", "    func seek(to frame:"),
    }
    text = (here / "StreamTests.swift").read_text()
    # Time calls in the packet loops only. Leave setup and teardown alone.
    for mark, fragment in loops.items():
        for call in ("vthd_open()", "vthd_close(handle)", "vjoc_open_scene(sceneLayout.wide)", "vjoc_close(handle)",
                     "vthd_push(handle, unit, Int32(unit.count), &objects, 40)",
                     "vjoc_push(handle, $0.baseAddress, Int32($0.count), &objects, 4096)"):
            fragment = fragment.replace(call, f"recovery.render({call})")
        assert text.count(mark) == 1
        text = text.replace(mark, fragment)
    assert text.count("recovery.render(") == 6
    return text.replace("samples = recovery.waiting()", "samples = try recovery.waiting()")


def restore(path, original, staged):
    if path.read_bytes() != staged:
        raise RuntimeError(f"Changed during build, left in place: {path}")
    if original is None:
        path.unlink()
    else:
        path.write_bytes(original)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kit", type=Path)
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    kit = args.kit.resolve()
    if not args.command:
        parser.error("Supply a build or test command after the package path")
    manifest = kit / "Package.swift"
    original = manifest.read_bytes()
    marker = b'.testTarget(name: "VespertineAudioTests", dependencies: ['
    if original.count(marker) != 1:
        raise RuntimeError("Expected the manifest from Vespertine's earlier single-return version")
    added = b''' .target(name: "CBedholdTrial", path: "Tests/CBedholdTrial"),
        .testTarget(name: "BedholdStreamChecks", dependencies: [
            "VespertineAudio", "CBedholdTrial", .product(name: "SFBAudioEngine", package: "SFBAudioEngine")
        ], resources: [.copy("Fixtures")]),
        '''
    staged = original.replace(marker, added + marker)
    trial = kit / "Tests/CBedholdTrial"
    tests = kit / "Tests/BedholdStreamChecks"
    player = kit / "Tests/VespertineAudioTests"
    with ExitStack() as stack:
        def create(path, data):
            with path.open("xb") as out:
                out.write(data)
            stack.callback(restore, path, None, data)

        for directory in (trial, trial / "include", tests, tests / "Fixtures", tests / "Fixtures/Formats"):
            directory.mkdir()
            stack.callback(directory.rmdir)
        create(tests / "BedholdStreamTests.swift", generate(kit).encode())
        for name in ("SceneLongTests.swift", "TrueHDScene.swift",
                     "Fixtures/Formats/joc-714.ec3", "Fixtures/Formats/joc-916.ec3"):
            create(tests / name, (player / name).read_bytes())
        for name in ("include/bedhold.h", "bedhold.c"):
            create(trial / name, (core / name).read_bytes())
        manifest.write_bytes(staged)
        stack.callback(restore, manifest, original, staged)
        return subprocess.run(args.command, check=False).returncode


if __name__ == "__main__":
    sys.exit(main())
