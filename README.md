# sunshineVRbridge

Pose bridge for the phone-as-HMD VR mode on top of Sunshine / Apollo / Vibeshine. It receives
head rotation from **moonlightVRmod** (the VR fork of Moonlight for Android) or any client that
speaks the SlimeVR UDP protocol (OwoTrack, SlimeVR trackers) and hands it to SteamVR.

Status: bridge **phases P1–P3** and OpenVR driver **phases D0–D1**
(see the [roadmap](https://claude.ai/artifact/9C6QLAKD6fd1xt5P6yhnG7)). Windows first; Linux
builds and runs everything except the driver's direct mode (see [docs/linux.md](docs/linux.md)).
Nothing has been tried with SteamVR or a real phone yet.

| Piece | Phase | What works |
|---|---|---|
| `sunshinevrbridge` | P1–P3 | SlimeVR protocol server with the extensions, one active pose source with failover, recenter, clock sync (min-RTT filter), optional One Euro filter, angular velocity and prediction, per-client stats (rate, loss, latency, jitter, RTT), DISPLAY_INFO, shared memory for the driver, OpenTrack UDP output for VRto3D, INI config, control commands |
| `driver_sunshinevr` | D1 | SteamVR HMD driver: reads poses from the shared memory, direct mode on Windows (D3D11: draws both eyes on the virtual monitor and stamps the pose ID of each frame), extended mode elsewhere. C core + thin C++ layer |
| `svb_posemark` | D0 | Pose mark prototype window and frame decoder for the M3 measurement |
| `svb_simclient` | tool | Fake moonlightVRmod / OwoTrack client |
| `svb_shmdump` | tool | Prints what the bridge publishes in the shared memory |
| `svbcore` | shared | Protocol codec, quaternion math, orientation, clock sync, pose tracker, shared memory, pose mark. Plain C17, no dependencies |

## How it fits

```
M1:  phone --UDP 6970--> sunshinevrbridge --UDP 4242, OpenTrack--> VRto3D (SteamVR driver)
M4:  phone --UDP 6970--> sunshinevrbridge --shared memory--> driver_sunshinevr (SteamVR driver)
     <---------- video from Sunshine/Apollo/Vibeshine (virtual monitor), unchanged -----------
```

Both outputs can run at the same time. VRto3D needs `"use_open_track": true` and
`"open_track_port": 4242`. Our driver is described in [docs/driver.md](docs/driver.md).

## Setting it up

**[docs/setup.md](docs/setup.md)** is the step-by-step guide for Apollo, Vibepollo, Vibeshine,
Sunshine and other forks, phone included. In short: extract the package and run
`setup.cmd` (Windows) or `scripts/setup.sh` (Linux). It installs the bridge, registers the
SteamVR driver, opens the firewall port and adds a **VR (SteamVR)** app to every streaming host
it finds; `-Check` / `--check` reports what is missing.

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

Fuzzing (clang): `cmake --preset linux-fuzz && cmake --build --preset linux-fuzz`, then run
`build/linux-fuzz/fuzz/fuzz_protocol` (also `fuzz_session`, `fuzz_pose_mark`).

## Running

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
[docs/setup.md](docs/setup.md) to add it by hand.

### Orientation

The client sends the raw Android rotation vector (ENU world). The bridge turns it into an
OpenVR head pose using `[orientation] mount` (how the phone sits in the viewer;
`landscape_left` is the usual Cardboard way, phone top to the left) and recenters yaw on the
first sample, on `--recenter` and on the client's reset-yaw action. If the view turns the wrong
way in VRto3D, flip `[opentrack] invert_yaw`, `invert_pitch` or `invert_roll`: the OpenTrack
sign convention still has to be checked against VRto3D on a real setup.

### Testing without a phone

```sh
sunshinevrbridge &
svb_simclient --seconds 10 --rate 250        # head turning +-45 deg, with extensions
svb_simclient --seconds 10 --owo             # OwoTrack-style packets
svb_shmdump --seconds 5                      # what the driver would read
```

## Layout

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
docs/       setup.md, protocol.md, pose-mark.md, driver.md, linux.md
scripts/    setup and session scripts (windows/: PowerShell, linux/: bash)
config/     sample configuration
```

## Code rules

C17, warnings as errors (`-Wall -Wextra -Wpedantic -Wconversion ...`, `/W4`), ASan/UBSan in
debug builds, clang-format and clang-tidy (configs in the repo), no hidden state (each module has a
context struct with `init`/`destroy`; the only globals are the log sink and the stop flag), errors as `svb_status` return codes, every
network input treated as untrusted and fuzzed. Platform code stays behind small interfaces
(`net.c`, `clock.c`, `shm_platform.c`, the driver presenter) so every other file builds
unchanged on Windows and Linux; CI builds and tests both on every push. C++ only where an
API demands it (the OpenVR interfaces), with all logic in C.

## License

MIT, see [LICENSE](LICENSE). `third_party/openvr/openvr_driver.h` is BSD-3-Clause.
