# Changelog

## Unreleased

- Added optional retries after a later fault and extra checks for uncertain
  matches. Three charged attempts still cover the whole track.
- Added an independent option for small, slow bed gain changes using
  ratios learned from healthy pairs. The original C and Swift constructors
  keep their behavior.
- Added a [synthetic comparison](docs/comparison.md), including cases
  where each option does worse.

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
