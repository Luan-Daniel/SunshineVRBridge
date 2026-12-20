# Developer guide

Everything needed to build, test and change SunshineVRBridge. Users want the
[setup guide](setup.md) instead.

## Building

Requirements: CMake 3.25+, a C17 compiler (MSVC 2022, GCC 11+ or Clang 14+), a C++17 compiler
for the driver's OpenVR layer, and [vcpkg](https://github.com/microsoft/vcpkg) with
`VCPKG_ROOT` set. The programs have no third-party dependencies; vcpkg only brings cmocka for
the tests. The driver needs only `openvr_driver.h`, vendored in `third_party/openvr`
(BSD-3-Clause). The SteamVR driver folder is laid out in `<build>/sunshinevr/`.

Windows (Visual Studio 2022):

```bat
cmake --preset windows-msvc
cmake --build --preset windows-msvc-release
ctest --preset windows-msvc
```

Linux:

```sh
cmake --preset linux-debug          # ASan + UBSan
cmake --build --preset linux-debug
ctest --preset linux-debug
```

Without tests or vcpkg: `cmake -B build -DSVB_BUILD_TESTS=OFF`. Without the driver (no C++
compiler): `-DSVB_BUILD_DRIVER=OFF`.

The package users unpack is what `cmake --install` lays out:

```sh
cmake --preset linux-release && cmake --build --preset linux-release
cmake --install build/linux-release --prefix dist        # dist/ is the package
```

Windows: `cmake --install build/windows-msvc --config Release --prefix dist`.

Fuzzing (clang): `cmake --preset linux-fuzz && cmake --build --preset linux-fuzz`, then run
`build/linux-fuzz/fuzz/fuzz_protocol` (also `fuzz_session`, `fuzz_pose_mark`).

## Running by hand

```sh
sunshinevrbridge --print-config > sunshinevrbridge.ini   # every option with its default
sunshinevrbridge --config sunshinevrbridge.ini
```

Control a running bridge (loopback port 6971):

```sh
sunshinevrbridge --recenter     # also sent by the client's recenter button
sunshinevrbridge --status
sunshinevrbridge --stop         # for the Sunshine/Apollo "undo" command
```

The setup script's **VR (SteamVR)** app runs `scripts/vr-session` with `start` as a detached
command (bridge, wait for the phone, SteamVR) and `stop` as its undo command; see
[setup.md](setup.md) section 7 to add it by hand.

### Orientation

The client sends the raw Android rotation vector (ENU world). The bridge turns it into an
OpenVR head pose using `[orientation] mount` (how the phone sits in the viewer;
`landscape_left` is the usual Cardboard way, phone top to the left) and recenters yaw on the
first sample, on `--recenter` and on the client's reset-yaw action. If the view turns the wrong
way in VRto3D, flip `[opentrack] invert_yaw`, `invert_pitch` or `invert_roll`.

### Testing without a phone

```sh
sunshinevrbridge &
svb_simclient --seconds 10 --rate 250        # head turning +-45 deg, with extensions
svb_simclient --seconds 10 --owo             # OwoTrack-style packets
svb_shmdump --seconds 5                      # what the driver would read
```

## Layout

| Piece | Phase | What it is |
|---|---|---|
| `svbcore` | shared | Protocol codec, quaternion math, orientation, clock sync, pose tracker, shared memory, pose mark. Plain C17, no dependencies |
| `sunshinevrbridge` | P1–P3 | SlimeVR protocol server with the extensions, one active pose source with failover, recenter, clock sync (min-RTT filter), optional One Euro filter, per-client stats, DISPLAY_INFO / RENDER_INFO / FRAME_POSE, shared memory for the driver, OpenTrack UDP output for VRto3D, INI config, control commands |
| `driver_sunshinevr` | D1 | SteamVR HMD driver: C core + thin C++ layer; see [driver.md](driver.md) |
| `svb_posemark` | D0 | Pose mark prototype window and frame decoder ([pose-mark.md](pose-mark.md)) |
| `svb_simclient` | tool | Fake moonlightVRmod / OwoTrack client |
| `svb_shmdump` | tool | Prints what the bridge publishes in the shared memory |

```
core/       svbcore: protocol, math, orientation, tracking, shared memory, pose mark
bridge/     sunshinevrbridge
driver/     src/: OpenVR driver (svbd_*.c core, svbd_driver.cpp), package/: SteamVR files,
            posemark/: D0 prototype tool
third_party/openvr_driver.h (vendored)
tools/      client simulator, shared memory dump, x264 pose mark check
tests/      cmocka unit tests
fuzz/       libFuzzer targets
protocol/   test vectors shared with moonlightVRmod
docs/       user and developer documentation
scripts/    setup and session scripts (windows/: PowerShell, linux/: bash)
config/     sample configuration
```

The phases (P bridge, D driver, C client, M milestones) come from the project roadmap; the
client side lives in [moonlightVRmod](https://github.com/Luan-Daniel/moonlightVRmod).

## Code rules

C17, warnings as errors (`-Wall -Wextra -Wpedantic -Wconversion ...`, `/W4`), ASan/UBSan in
debug builds, clang-format and clang-tidy (configs in the repo), no hidden state (each module
has a context struct with `init`/`destroy`; the only globals are the log sink and the stop
flag), errors as `svb_status` return codes, every network input treated as untrusted and
fuzzed. Platform code stays behind small interfaces (`net.c`, `clock.c`, `shm_platform.c`, the
driver presenter) so every other file builds unchanged on Windows and Linux; CI builds and
tests both on every push. C++ only where an API demands it (the OpenVR interfaces), with all
logic in C.

A protocol change goes into [protocol.md](protocol.md), `protocol/pose_protocol.h` and the
test vectors, and has to be matched in moonlightVRmod (`VrProtocol`), which checks the same
vectors in its unit tests.

## Releases

1. Bump `VERSION` in `CMakeLists.txt` and `version` in `vcpkg.json`, and add the entry to
   [CHANGELOG.md](../CHANGELOG.md) (newest first, heading `## X.Y.Z (YYYY-MM-DD)`).
2. Update the version table in the [README](../README.md) if the protocol changed.
3. Merge to `main`. That is all: the [release workflow](../.github/workflows/release.yml) sees
   that there is no release `vX.Y.Z` yet, creates it with the changelog entry as notes (marked
   pre-release while the version is 0.x), builds and tests Windows (MSVC) and Linux, attaches
   `sunshinevrbridge-X.Y.Z-windows-x64.zip` and `sunshinevrbridge-X.Y.Z-linux-x64.tar.gz`, and
   publishes it. Pushes that do not change the version do nothing.

A release can also be published by hand with tag `vX.Y.Z`, or the workflow run by hand
(Actions → Release → Run workflow) for an existing tag: both rebuild and re-attach the packages.
The workflow refuses a tag that disagrees with `CMakeLists.txt`.
