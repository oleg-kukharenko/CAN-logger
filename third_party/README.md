# Third-party code

The sources are kept in the repository with pinned versions. To update: replace the file,
fix the table row, run CI.

| Directory | What | Version | License | Source | SHA-256 |
| --- | --- | --- | --- | --- | --- |
| `doctest/` | C++ unit tests, single header | 2.4.12 | MIT | `github.com/doctest/doctest`, tag `v2.4.12`, `doctest/doctest.h` | `94029a7d32da24a56249658147dbd2b33ff0b9ed665295cbbaf19aafff5b0ced` |
| `httplib/` | logger HTTP server (cpp-httplib) | 0.18.3 | MIT | `github.com/yhirose/cpp-httplib`, tag `v0.18.3`, `httplib.h`, split by its own `split.py` into `httplib.h` + `httplib.cc` | original `httplib.h`: `a0a0c13dc086663863dbe6730a19716f7d3744904b6205496e8301750814dbd5`; after the split `httplib.h`: `2dfa5acdb244f9ab299c064f52aefcbe2285c4ff440147817a6e76f203e9dddd`, `httplib.cc`: `8ef185d10c9ada5cb2ace4b4362b6101d7f261ca1f4edfe1468fce54a1e721ce` |
| `json/` | JSON (nlohmann/json), single header | 3.11.3 | MIT | `github.com/nlohmann/json`, release `v3.11.3`, `json.hpp` | `9bea4c8066ef4a1c206b2be5a36302f8926f7fdc6087af5d20b417d0cf103ea6` |

Why `httplib` is split: on the Pi, compiling a file that includes the whole `httplib.h` takes 2 min and 333 MB of 426;
after the split the file with `httplib.h` takes 18 s and 151 MB, and `httplib.cc` is compiled once (the build directory
on the Pi is kept). To update: download `httplib.h` and `split.py` of the new tag, run `python3 -I split.py -o OUTPUT`,
replace both files, fix the hashes.

Libraries from system packages (host and Pi): `yaml-cpp`, `zstd`, `libsocketcan`.
