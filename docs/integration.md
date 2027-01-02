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
3. Create a timeline with the channel count and optional LFE index.
   For multiple discrete LFE feeds, call `bh_create_with_lfe_mask` using
   **post-routing** column indices. For example, if routing moves the two
   LFE feeds to columns 3 and 11, the mask is `(1u << 3) | (1u << 11)`.
   Use a separate scratch buffer of `BH_MAX_OUTPUT * channels` floats. Apply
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

1. Split input at faults and intact restarts. Each event applies to the
   next frame. Keep both inputs within `BH_MAX_BLOCK`.
2. While rendering, send aligned spans with `BH_AUDIO`. For a delay,
   send bed alone with `BH_WAIT`, then supply the owed scene in order.
   At a failure, send `BH_FAULT` with bed alone. Never pass suspect samples.
3. On channels, send bed with `BH_AUDIO`. If the queue has enough lead,
   a new renderer can start with `BH_FRESH` when `attempts < 3` and
   `object_start == BH_NONE` under the default policy.
4. While verifying, keep feeding pairs. Use `BH_SYNC` at every intact
   restart. Discard the candidate if the mode goes back to `BH_CHANNELS`.
5. After each successful call, queue the returned frames starting at the
   previous `released` position and save the new status. On error no
   input was consumed. Fix a scene that runs ahead. For excessive primary
   lag, drain valid scene or report a fault with the unconsumed bed.
6. Drain any remaining valid scene with empty bed, splitting at restarts.
   Send an empty `BH_END`, queue its output and destroy the handle.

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

## Checked retries

Create the track with `BH_RETRY` in C or `options: .retry` in Swift.
On channels, keep the `attempts < 3` check and omit the test for a
previous return. Each attempt needs a new renderer. Keep marking
intact restarts even after a complete window. A marginal pass may
need confirmation at another restart.

After a spent attempt, the next check needs 48,000 released frames
since the latest loss and 6,144 pairs from the new renderer. A failed
check does not reset the loss position. You can save decoding work by
waiting until Bedhold has released 41,856 bed frames before
starting warm-up. Starting earlier is allowed. A fault during verification
spends the attempt. See the [decision rules](method.md#checked-retries).

For a listener display, compare the previous snapshot with the new one
after every successful call. Queue changes to `bed_start` and `final_bed`
as channel markers at those frames. Queue each changed `object_start` as
an object marker 240 frames later. A later return replaces the previous
return position in the snapshot. The final snapshot alone cannot recover
the history. A player that needs just one return can omit `BH_RETRY`.

## Seeking and the display

A seek changes the decoding history. For the same samples as uninterrupted
playback, flush the player queue, discard stale status, recreate both decoders
and Bedhold with the same options, and replay the events from the source
origin. Drop output whose **released frame positions** precede the target.
Keep any suffix of a burst that crosses it. A fast start creates a new
timeline with a new gain history, warm-up and return budget. Do the same
on a change of speaker layout. Never join unrelated tracks in one instance
unless you intend to share the attempt budget and gain history.

With the default policy, use the position reaching the speakers. Switch to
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
