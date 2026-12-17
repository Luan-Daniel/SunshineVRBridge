# SteamVR driver (`driver_sunshinevr`)

Phase D1. Shows the phone as an HMD in SteamVR, with the head rotation that
`sunshinevrbridge` publishes in shared memory. Not tried with SteamVR yet: the
"to check" list at the end is what the first real run has to confirm.

## Layout

```
driver/src/svbd.h                 C core API (no OpenVR, no C++)
driver/src/svbd_core.c            settings, display geometry, matrix -> quaternion
driver/src/svbd_tracking.c        shared memory reader, pose history, pose ID lookup
driver/src/svbd_presenter_d3d11.c direct mode presenter (Windows)
driver/src/svbd_presenter_null.c  no direct mode (Linux for now)
driver/src/svbd_driver.cpp        the OpenVR interfaces, forwarding to the C core
driver/package/                   driver.vrdrivermanifest, default.vrsettings
```

The C core is unit tested (`tests/test_driver_core.c`) on both systems, and
`tests/test_driver_load.c` loads the built module and calls `HmdDriverFactory`
like vrserver does.

## Install

The build lays out the driver folder in `<build>/sunshinevr/` (CI artifact:
`sunshinevr/` in `sunshinevrbridge-windows` / `-linux`). Register it once:

```bat
"C:\Program Files (x86)\Steam\steamapps\common\SteamVR\bin\win64\vrpathreg.exe" adddriver C:\path\to\sunshinevr
```

On Linux: `~/.steam/steam/steamapps/common/SteamVR/bin/vrpathreg.sh adddriver /path/to/sunshinevr`.

If another HMD driver (or VRto3D) is installed, make SteamVR pick this one in
`steamvr.vrsettings`: `"steamvr": { "forcedDriver": "sunshinevr" }`, or disable the other
driver.

## Settings

Section `driver_sunshinevr` (defaults in `package/resources/settings/default.vrsettings`;
override in `steamvr.vrsettings`):

| Key | Default | Meaning |
|---|---|---|
| `eye_width`, `eye_height` | 1200, 1080 | render size per eye; the stream is `2*eye_width x eye_height` |
| `refresh_hz` | 60 | refresh rate of the virtual monitor |
| `fov_h_deg`, `fov_v_deg` | 90, 90 | symmetric field of view per eye |
| `ipd_m` | 0.063 | |
| `display_target` | auto | monitor to draw on: `auto`, `virtual`, `primary`, `secondary`, a number or a name ([setup.md](setup.md) section 3). The bridge's `[display] target` wins while it runs. |
| `monitor_index` | -1 | older form: with `display_target` auto, n >= 0 picks the n-th monitor |
| `extend_desktop` | true | switch Windows from Duplicate to Extend when the target is mirrored (bridge: `[display] extend`) |
| `direct_mode` | true | draw the frames ourselves (Windows); false = SteamVR's own window (extended mode) |
| `pose_mark` | true | stamp the pose ID in the top-left corner of the left eye |
| `mark_cell_px` | 16 | pose mark cell size (12 x 4 cells) |
| `prediction_ms` | 0 | predict the reported rotation this far ahead (see below) |
| `stale_ms` | 100 | poses older than this report "out of range" |

When the bridge already has DISPLAY_INFO from the phone (protocol v1), it overrides size,
refresh, IPD and FOV. SteamVR reads them once, when the HMD starts: start the bridge and
connect the phone before SteamVR.

## How a frame gets its pose ID

1. A pose thread polls the shared memory every millisecond and sends each new sample to
   SteamVR, with **zero velocity** and the newest rotation. The driver remembers the last
   256 reported (pose ID, rotation) pairs.
2. Because the velocity is zero, SteamVR renders the frame with exactly a rotation we
   reported, and passes it back with the layer (`SubmitLayer`, `mHmdPose`).
3. `Present` looks that rotation up in the history (closest match under 0.002 rad,
   newest first) and the presenter stamps that pose ID into the frame.
4. The phone decodes the ID and reprojects from the matching pose to its current one.

`prediction_ms > 0` makes the driver report a predicted rotation instead; the lookup still
works because the predicted rotation is what gets stored. Leave it at 0 when the phone
reprojects: it corrects the whole latency on its side.

## Direct mode (Windows)

`svbd_presenter_d3d11.c`, in C over the D3D11 COM interfaces:

- Allocates the compositor's swap texture sets as shared D3D11 textures (3 per set).
- In `Present` it takes the compositor's sync texture (keyed mutex), draws the first layer's
  two eyes side by side with a small shader (handles texture bounds, MSAA, sRGB and
  supersampled render targets), then copies the pose mark into the left eye's top-left
  corner.
- `PostPresent` flips the swap chain of a borderless, never-activated, topmost window on the
  virtual monitor (waits for its vsync) and reports the vsync to SteamVR.
- The device is created on the first GPU and its LUID is given to SteamVR, so the
  compositor renders on the same GPU.

The monitor is chosen in `svb_display_pick` (core, unit tested) from the list
`svb_display_list` gets from Windows (`EnumDisplayMonitors` plus `QueryDisplayConfig` for the
monitor names, indirect/virtual outputs and mirrored screens). Mirrored screens are switched
to Extend with `SetDisplayConfig(SDC_TOPOLOGY_EXTEND)` before the window opens.

If anything fails (no monitor found is not a failure: it opens a normal window and logs it),
the driver falls back to extended mode.

## To check on the first real run

- SteamVR accepts direct mode from a driver whose display is a normal desktop monitor
  (Prop_IsOnDesktop false) and calls the direct mode component. ALVR does the same.
- The compositor's texture formats and the sRGB handling (colours not too dark or washed
  out).
- The window on the virtual monitor is what Sunshine/Vibeshine captures, at full rate.
- Pose ID match rate: `DebugRequest` (via the SteamVR web console) returns
  `frames N, matched M`; M should be close to N.
- The GPU choice on laptops with two GPUs, and with an IddCx virtual display.
- SudoVDA and Virtual Display Driver report an indirect output technology (so `virtual`
  finds them); switching Duplicate to Extend from inside vrserver works and keeps the
  virtual display's mode.
- Extended mode on Windows (direct_mode = false) as the fallback.
