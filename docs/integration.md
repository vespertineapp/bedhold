# Putting Bedhold in a player

[API](api.md) · [Method](method.md) · [Streaming WAV example](../examples/bedhold-wav.c) · [Listener display](../examples/playhead.cpp)

## Put both mixes on one clock

![The decoder supplies the rendered scene and channel bed to Bedhold, which passes one stream to the speakers.](images/path.svg)

Use the decode worker, after rendering and speaker mapping and before the
playback queue. The device callback consumes that queue. Give the worker
exclusive use of one instance per timeline. Publish a copy of each status
snapshot with the corresponding output. A UI thread should read that copy.

1. Decode a channel mix even when the object renderer is healthy. It must
   survive the fault you plan to handle. If the receiver or OS only gives
   you one presentation, this path is unavailable.
2. Route both versions to the same speaker order at 48 kHz. Align their
   source origins, compensating for decoder priming, trimming and fixed
   processing delays. Tag frames upstream. Equal buffer lengths alone say
   nothing about alignment. Remove duplicates and check for missing frames.
3. Create a timeline with the channel count and optional LFE index. Use a
   separate scratch buffer of `BH_MAX_OUTPUT * channels` floats. Apply
   common volume, room processing and any device rate conversion downstream.

## Size the queue

An aligned scene normally costs 240 frames (5 ms). A late renderer can owe
4,096 more (85.33 ms). On channels the bed can pass straight through.
During warm-up it advances as pairs arrive. At a restart the check can
withhold 6,624 pairs (138 ms) before releasing a burst. Allow for both
the check and lag, **10,720 frames or about 223.3 ms**, plus scheduling
and decoding time. The 128 ms warm-up plays bed and does not add another
128 ms of withheld pairs.

For file playback, prefill ahead of the playhead. Keep enough space to
queue a burst or split it into smaller writes. The scratch capacity of
14,816 frames includes one full incoming block. It is separate from the
queue’s lead. On a tight live budget, stay on channels by omitting
`BH_FRESH`. A full verification window can otherwise exhaust that lead.
Measure underruns in the actual player.

## A decode loop

This example uses aligned blocks while the scene is healthy. The renderer
adapter returns contiguous valid spans, waits, or faults. Split a block at
every event, including a restart inside a packet. Never pass suspect render
samples. The event applies to the **next** frame.

```text
track = create(channels, lfe)
status = snapshot(track)

submit(event, bed, scene):
    start = status.released
    result, n = process(track, event, bed, scene, scratch, BH_MAX_OUTPUT)
    if result != BH_OK:
        return result                         # no counters moved
    status = snapshot(track)
    queue.copy(start, scratch.prefix(n * channels), status)
    return BH_OK

while a bed span is available:
    bed = peek_contiguous_span(up_to = BH_MAX_BLOCK)
    if bed is damaged:
        stop or replace the missing interval on the same clock

    if status.mode == BH_CHANNELS:
        if status.object_start is absent and status.attempts < 3
           and queue has lead and a clean candidate can start here:
            renderer = new_renderer_at(bed.start)
            require submit(BH_FRESH, [], []) == BH_OK
        else:
            require submit(BH_AUDIO, bed, []) == BH_OK
            consume(bed)
            continue

    span = renderer.next_contiguous_span(bed)   # split bed at span boundary
    bed = span.bed
    if span.failed:
        event, scene = BH_FAULT, []
    else if span.delayed:
        event, scene = BH_WAIT, []
    else:
        event = BH_AUDIO
        if status.mode == BH_VERIFYING and span.valid_restart:
            event = BH_SYNC
        scene = span.scene

    result = submit(event, bed, scene)
    if result == BH_SAMPLE and bed is independently known good:
        result = submit(BH_FAULT, bed, [])
    if result == BH_ALIGNMENT and primary lag would exceed the limit:
        result = submit(BH_FAULT, bed, [])     # this player gives up here
    require result == BH_OK
    consume(bed)
    if status.mode == BH_CHANNELS:
        discard renderer and any leftover scene

drain any valid delayed scene in order with empty bed, splitting at syncs
require submit(BH_END, [], []) == BH_OK
destroy(track)
```

The pseudocode chooses a fault on excessive primary lag. A player with
more time can drain valid scene before retrying the unconsumed bed. Never
treat a scene that runs **ahead** as a lag error. Fix the timestamps or
supply the missing bed. When verification lags too far, the library
abandons the candidate and emits the bed in a successful call. Check the
new mode before using any further samples from that renderer.

**Example of delay.** Submit 960 pairs. The queue receives 720 scene
frames. Send 480 bed frames with `BH_WAIT` and receive zero. A later
`BH_AUDIO` carrying just the 480 owed scene frames releases 480 and leaves
the newest 240 pairs held. If the render instead fails immediately after
the wait, an empty `BH_FAULT` returns 720 frames. Source frames 720–959
fade, and frames 960–1,439 play on channels. The fault marker is 960 even
though the bed clock has reached 1,440.

**Example of return.** The [demo](../examples/demo.py) supplies a good
scene to frame 47,999, faults at 48,000, starts a fresh scene at 137,856
and marks a restart at 144,000. A successful check needs the pair at
150,623. Only then does Bedhold release the return at 144,000. A second
fault stays on channels. In a real player send a sync only at an intact
restart identified by the renderer. The demo can assume one after exactly
6,144 pairs because it generated the entire signal. Keep flagging valid
restarts during verification so a quiet window can be tried again.

## Using the options

The loop above uses the defaults. With `BH_RETRY`, remove the
`status.object_start is absent` condition. Keep the attempt check. Require
a new renderer after each fault and continue marking every valid restart.
You can start warming immediately. After any spent attempt, allow
one second from the last switch to channels before a restart can count. A delayed
scene must itself reach that point. More checks can release several bursts
in a row. The maximum pending frames and per-call capacity stay the same.

For a listener display, compare the previous snapshot with the new one
after every successful call. Queue changes to `bed_start` and `final_bed`
as channel markers at those frames. Queue each changed `object_start` as
an object marker 240 frames later. A later return replaces the previous
return position in the snapshot. The final snapshot alone cannot recover
the history. A player that needs just one return can omit `BH_RETRY`.

With `BH_FOLLOW`, use the output samples directly. The gain can move during
a call. Applying the last reported gain again would scale them twice.
Leave the option off if the mapping between the two mixes can change
independently of the bed or if you need a fixed reference.

## Seeking and the display

A seek changes the decoding history. For the same samples as uninterrupted
playback, flush the player queue, discard stale status, recreate both decoders
and Bedhold with the same options, and replay the same events from the source origin. Drop output
whose **released frame positions** precede the target. Keep any suffix
of a burst that crosses it. A fast start at the target creates a new
timeline with a new gain history, warm-up and return budget. Do the same
on a change of speaker layout. Never join unrelated tracks in one instance
unless you intend to share the attempt budget and gain history.

With the default policy, drive the label from source positions reaching the speakers. Switch to
**Channels** at `bed_start`, to **Objects** at `object_start + BH_FADE`,
then back to **Channels** at `final_bed`. Test for absent markers before
doing arithmetic. The [C++ example](../examples/playhead.cpp) walks a
finished timeline to demonstrate why the current mode alone is insufficient.

## Build and link

For Make, use `make -j 4`, add `Sources/CBedhold/include` to the include
path and link `build/libbedhold.a` followed by `-lm`. Compile the library as
C. The header provides C linkage to C++ callers. Run `make -j 4 cpp` to
exercise the playhead example.

For CMake, the following installs into a local staging directory. Set
`-DBUILD_TESTING=OFF` for a C-only build. The standalone project builds
the WAV example and installs only the library and development files.

```sh
cmake -S . -B build/cmake -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_LIBDIR=lib
cmake --build build/cmake -j 4
(cd build/cmake && ctest --output-on-failure)
cmake --install build/cmake --prefix "$PWD/build/install"
export PKG_CONFIG_PATH="$PWD/build/install/lib/pkgconfig"
c++ -std=c++11 examples/playhead.cpp $(pkg-config --cflags --libs bedhold) -o build/player
build/player
```

Set `CMAKE_PREFIX_PATH` to that install prefix when configuring a consumer.
Use `find_package(Bedhold CONFIG REQUIRED)` and link `Bedhold::bedhold`,
as in the [consumer test](../tests/installed/CMakeLists.txt). Embedding
with `add_subdirectory` provides the same target.

In Swift Package Manager add a local dependency with
`.package(path: "../bedhold")` and a target dependency with
`.product(name: "Bedhold", package: "bedhold")`. Import `Bedhold`. Borrow
buffers inside their pointer closures, and use the returned frame count
to index the valid output. The [Swift tests](../tests/BedholdTests/BedholdTests.swift)
show both a short fault and a return.
