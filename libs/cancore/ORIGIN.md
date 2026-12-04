# Origin

Copied on 2026-11-27 from an earlier project of the author: `include/cancore.h`, `src/cancore.c`, `tests/test_cancore.c`.
C11 code, called from the C++ logger. The code is unchanged; comments were edited for publication.
The project's formatting and `clang-tidy` rules are not applied to these files.

The logger does not link this library: its state is one static object, and the logger detects the
bitrate of every recording port on its own. `logger/src/bitrate_detector.cpp` implements the same
detection per port; this copy stays as the reference of that algorithm, with its tests.
