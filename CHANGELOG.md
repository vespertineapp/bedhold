# Changelog

## 0.2.0 (unreleased)

- C and Swift players can enable checked retries with `BH_RETRY` or
  `.retry`. After a spent attempt, a return needs a second on channels
  and a stricter check. Three charged attempts cover the whole track.
- The default still allows one return. Existing constructors are unchanged.
- Layouts with several discrete LFE feeds can mark each one with
  `bh_create_with_lfe_mask`, `bh_set_lfe_mask` or `lfeMask:` in Swift.
  The return checks skip every marked channel.
- Added [synthetic comparisons](docs/comparison.md) and
  [stream measurements](docs/measurements.md#measurements-in-vespertine).

## 0.1.0 (2026-12-31)

- Added the 48 kHz C11 library for one to 24 channels, with a five-millisecond
  hold, power matching, and sample-aligned fades between objects and the bed.
- Added a return check for a fresh renderer, a limit of one return per
  timeline, and frame positions for the player to display.
- Added a Swift package, a PCM16 WAV example, synthetic tests and sanitizer runs.
- Added a four-second synthetic demo, an optional return in the WAV example
  and a C++ example that follows the playhead.
- Added CMake installation, pkg-config metadata, a benchmark, a coverage
  script and a plot measured from the demo output.
