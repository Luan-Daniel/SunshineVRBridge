# sunshineVRbridge

Pose bridge for the phone-as-HMD VR mode on top of Sunshine / Apollo / Vibeshine. It receives
head rotation from **moonshineVRmod** (the VR fork of Moonlight for Android) or any client that
speaks the SlimeVR UDP protocol (OwoTrack, SlimeVR trackers) and hands it to SteamVR.

Status: **phase P1** of the bridge and **phase D0** of the OpenVR driver
(see the [roadmap](https://claude.ai/artifact/9C6QLAKD6fd1xt5P6yhnG7)).

| Piece | Phase | What works |
|---|---|---|
| `sunshinevrbridge` | P1 | SlimeVR protocol server with the v0 extensions, one active pose source with automatic failover, recenter, OpenTrack UDP output for VRto3D, INI config, log, control commands |
| `svb_posemark` | D0 | Pose mark prototype: full-screen window that stamps a frame counter every vsync (Windows), mark renderer and frame decoder for the M3 measurement |
| `svb_simclient` | tool | Fake moonshineVRmod / OwoTrack client for testing without a phone |
| `svbcore` | shared | Protocol codec, quaternion math, orientation pipeline, pose mark, clock. Plain C17, no dependencies; the OpenVR driver will link it |

## How it fits (M1)

```
phone (moonshineVRmod) --UDP 6970, SlimeVR protocol--> sunshinevrbridge --UDP 4242, OpenTrack--> VRto3D (SteamVR driver)
                       <------------- video from Sunshine/Apollo, unchanged ----------------------------------------------
```

In M1 the SteamVR driver is [VRto3D](https://github.com/oneup03/VRto3D) with
`"use_open_track": true` and `"open_track_port": 4242`. From M4 on, our own driver reads the
pose from shared memory instead.

## Building

Requirements: CMake 3.25+, a C17 compiler (MSVC 2022, GCC 11+ or Clang 14+), and
[vcpkg](https://github.com/microsoft/vcpkg) with `VCPKG_ROOT` set. The programs have no
third-party dependencies; vcpkg only brings cmocka for the tests.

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

Without tests or vcpkg: `cmake -B build -DSVB_BUILD_TESTS=OFF`.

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

In a Sunshine/Apollo app profile, use `sunshinevrbridge --config ...` as a detached
prep command and `sunshinevrbridge --stop` as its undo command.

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
```

## Layout

```
core/       svbcore: protocol, math, orientation, pose mark (shared with the driver)
bridge/     sunshinevrbridge
driver/     OpenVR driver; D0 = posemark/ prototype tool
tools/      client simulator, x264 pose mark check
tests/      cmocka unit tests
fuzz/       libFuzzer targets
protocol/   test vectors shared with moonshineVRmod
docs/       protocol.md, pose-mark.md
config/     sample configuration
```

## Code rules

C17, warnings as errors (`-Wall -Wextra -Wpedantic -Wconversion ...`, `/W4`), ASan/UBSan in
debug builds, clang-format and clang-tidy (configs in the repo), no hidden state (each module has a
context struct with `init`/`destroy`; the only globals are the log sink and the stop flag), errors as `svb_status` return codes, every
network input treated as untrusted and fuzzed.

## License

Not decided yet (see "Decisões em aberto" in the roadmap).
