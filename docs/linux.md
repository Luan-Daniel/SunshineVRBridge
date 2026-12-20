# Linux

The project is Windows first (Sunshine/Apollo/Vibeshine + SteamVR on Windows is the main
target), but every piece is written so Linux is a build away, not a port.

## Today

| Piece | Linux |
|---|---|
| `svbcore`, `sunshinevrbridge`, tools | Builds and runs; CI runs all tests under ASan/UBSan and the fuzzers |
| Shared memory | POSIX `shm_open` (`/sunshineVRbridge-pose-v1`), same layout and seqlock as Windows |
| Clock | `CLOCK_MONOTONIC` (Windows: QPC). Both processes on one machine share it |
| `driver_sunshinevr.so` | Builds (in the Linux release package), loads, reports poses. **Extended mode only**: SteamVR's compositor draws into its own window, so no pose mark and no reprojection by pose ID yet |
| OpenTrack output (M1 path) | Works, but VRto3D is Windows only; on Linux use our driver |

## Rules that keep it portable

- Platform code only in `net.c`, `clock.c`, `shm_platform.c` and the driver presenter
  files; everything else is plain C17.
- No Win32 types in headers; handles cross the C/C++ boundary as `uint64_t`.
- CMake presets and CI for both systems; a change that breaks Linux fails CI.
- The driver package lays out `bin/win64` and `bin/linux64` the way SteamVR expects.

## Next steps for full Linux support

1. **Run SteamVR on Linux with extended mode** against a virtual output (Sunshine on Linux
   captures KMS/X11/Wayland; a headless output or `xrandr --setmonitor` gives the
   `2*eye_width x eye_height` monitor). Confirm the compositor window lands there.
2. **Linux presenter.** On Linux SteamVR's compositor is Vulkan, and whether it drives
   `IVRDriverDirectModeComponent` with shareable textures there is not documented. Two
   candidates, to settle with a spike on a real Linux SteamVR install:
   - a Vulkan direct mode presenter (`svbd_presenter_vulkan.c`) behind the same
     `svbd_presenter_*` API as the D3D11 one;
   - the `IVRVirtualDisplay_002` interface (also in `openvr_driver.h`), where the
     compositor hands the finished frame to the driver each vsync; we would then draw it
     and the pose mark into the window on the virtual output.
   Either way the C++ layer and the tracking code stay as they are.
3. **Sunshine capture path**: check that the capture of that output keeps the mark corner
   lossless enough (same x264 test as in docs/pose-mark.md, with the Linux encoder).

Until step 2, Linux works for the M1/M2 milestones (pose, no reprojection by ID); the phone
can still reproject with its own latest pose minus a fixed latency.
