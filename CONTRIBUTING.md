# Contributing to Bedhold

Build from the repository root with a C11 compiler, Make and Python 3.
The playhead example needs C++11. Swift tests need Swift 5.9 or newer.

```sh
make -j 4 all test fuzz cpp
make -j 4 CC=clang sanitize
swift test -j 4
make -j 4 plot
cmp build/output.svg docs/images/output.svg
```

Use synthetic samples. For a timing change, show the shortest failing event
sequence, test the boundary on both sides and check the output samples and
handoff frames across block sizes. Run `sh tools/coverage.sh` with matching
Clang and LLVM tools to see the branches. See [measurements](docs/measurements.md)
for the benchmark and [integration](docs/integration.md) for CMake.

For a [bug](.github/ISSUE_TEMPLATE/bug.md), include a small reproducer.
For a possible vulnerability, use [private reporting](SECURITY.md).

## Earlier examples

A decoder may already switch to a compatible mix when an extension fails.
[FFmpeg’s DTS decoder](https://ffmpeg.org/doxygen/trunk/dcadec_8c_source.html)
is one example. We’d like to credit related work on sample alignment,
gain measured in advance from both mixes and showing the change to the
listener. Choose **Earlier work** when opening an issue and include a
date, a source and [where to look](.github/ISSUE_TEMPLATE/prior-art.md).
A partial match is welcome.
