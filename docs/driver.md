# SteamVR driver (`driver_sunshinevr`)

Phase D1. Shows the phone as an HMD in SteamVR, with the head rotation that
`sunshinevrbridge` publishes in shared memory. First tests with SteamVR on Windows went
well; the "to check" list at the end is what still has to be confirmed on more setups.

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

`setup.cmd` / `setup.sh` registers it for you. By hand: the driver folder is `sunshinevr/` in the
release package (the build lays it out in `<build>/sunshinevr/`). Register it once:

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
| `fov_h_deg`, `fov_v_deg` | 90, 90 | symmetric field of view per eye, when the bridge gives none |
| `fov_outer_deg`, `fov_inner_deg`, `fov_up_deg`, `fov_down_deg` | unset | half angles of the left eye (asymmetric, right eye mirrored); all four > 0 replace `fov_h_deg`/`fov_v_deg` |
| `ipd_m` | 0.063 | |
| `display_target` | auto | monitor to draw on: `auto`, `virtual`, `primary`, `secondary`, a number or a name ([setup.md](setup.md) section 3). The bridge's `[display] target` wins while it runs. |
| `monitor_index` | -1 | older form: with `display_target` auto, n >= 0 picks the n-th monitor |
| `extend_desktop` | true | switch Windows from Duplicate to Extend when the target is mirrored (bridge: `[display] extend`) |
| `direct_mode` | true | draw the frames ourselves (Windows); false = SteamVR's own window (extended mode) |
| `pose_mark` | true | stamp the pose ID in the top-left corner of the stream |
| `mark_cell_px` | 16 | pose mark cell size (12 x 4 cells) |
| `mark_alternate` | true | draw the mark inverted on every other frame, so the encoder never repeats a stale mark |
| `mark_strip` | false | keep the top rows for the mark, eyes below ([pose-mark.md](pose-mark.md)); the bridge's `[render] mark_strip` wins |
| `steamvr_prediction` | false | report the angular velocity and the sample's mean age so SteamVR predicts (below); false = zero velocity, the phone's reprojection corrects the latency |
| `vsync_to_photons_ms` | 11 | `Prop_SecondsFromVsyncToPhotons`: how far past vsync SteamVR predicts |
| `stale_ms` | 100 | poses older than this report "out of range" |

When the bridge already has DISPLAY_INFO from the phone (protocol v1), it overrides size,
refresh and IPD; the bridge's `[render]` section ([setup.md](setup.md) 8.2) gives the FOV. SteamVR reads them once, when the HMD starts: start the bridge and
connect the phone before SteamVR.

## Prediction and the pose of each frame

Decision (Gil, 2026-12-17): prediction and reprojection (timewarp) are done on the phone, in
moonlightVRmod, both on by default there. The driver does not predict, and by default SteamVR
does not either (`steamvr_prediction` false since 0.2.1): the phone's reprojection corrects the whole latency,
and Gil's test (2026-12-17) showed SteamVR's prediction adding visible jitter in slow turns,
with or without reprojection, while prediction off + reprojection was smooth. With
`steamvr_prediction` true:

1. A pose thread polls the shared memory every millisecond and sends each new sample to
   SteamVR with its angular velocity (world frame) and `poseTimeOffset` = the mean sample age
   (negative, from the phone's sensor timestamp through the clock sync, averaged over ~32
   samples so network jitter does not move the pose; at most 100 ms).
   SteamVR extrapolates it to the frame's photon time (vsync + `vsync_to_photons_ms`).
2. The driver remembers the last 256 reported poses with their velocities.
3. Each layer comes back with the rotation SteamVR rendered it with (`mHmdPose`). `Present`
   finds the reported pose whose extrapolation gives that rotation (residual under 0.003 rad,
   newest first) and the delta between the two (`svbd_tracking_match`). Both readings of the
   velocity (world or head frame) are tried; the 10 s stats line in `vrserver.txt` says which
   one vrserver uses. If no extrapolation explains it (SteamVR's own filtering), the closest
   recent pose (within 0.5 rad) is used: the delta is exact either way, only larger. The stats
   line counts those as "closest pose".
4. The pose ID goes into the frame's pose mark, and the pose ID with the delta goes to the
   bridge (shared memory `sunshineVRbridge-frame-v1`), which sends it to the phone as
   FRAME_POSE ([protocol.md](protocol.md)). The phone reprojects from the exact rendered
   rotation to its current one (asynchronous timewarp).

With `steamvr_prediction = false` the velocity is zero, SteamVR renders the reported rotation
as it is, and the delta is the identity (the 0.1 behaviour).

The driver also publishes what it renders (eye size, `image_top`, mark cell size, FOV); the
bridge forwards it as RENDER_INFO.

## Direct mode (Windows)

`svbd_presenter_d3d11.c`, in C over the D3D11 COM interfaces:

- Allocates the compositor's swap texture sets as shared D3D11 textures (3 per set). When both
  eyes use one set, its index advances once per frame (before, it advanced once per eye, so
  the eyes could get different textures).
- The compositor calls `SubmitLayer` once per layer: the scene, then each overlay (dashboard,
  SteamVR hub, keyboard). In `Present` it takes the compositor's sync texture (keyed mutex),
  clears the window, draws every layer's two eyes side by side (the first opaque, the others
  alpha blended; handles texture bounds, MSAA, sRGB and supersampled render targets), then
  copies the pose mark into the top-left corner.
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

## Reading the log

`vrserver.txt` lines that start with `[sunshinevr]`:

- `swap set N for pid P: WxH format F (sRGB) xS`: each texture set the compositor asks for.
- `frame F layer i/n: L set a tex k uv ... | R set b tex k uv ... | eyes X deg apart, Y deg
  from layer 0`: the layout of the first 3 frames after the number of layers changes. Two
  different textures per eye, uv ranges that do not cover 0..1, or eyes more than a fraction of
  a degree apart point at a per-eye difference in what the compositor sends.
- `stats: pose matched M of N frames (velocity read as head frame: L), mean SteamVR prediction
  P ms; frames ..., layers max ..., max eye pose diff ..., max layer pose diff ...` every 10 s
  (also the `DebugRequest` answer in the SteamVR web console).

## To check on the first real run

- SteamVR accepts direct mode from a driver whose display is a normal desktop monitor
  (Prop_IsOnDesktop false) and calls the direct mode component. ALVR does the same.
- The compositor's texture formats and the sRGB handling (colours not too dark or washed
  out).
- The window on the virtual monitor is what Sunshine/Vibeshine captures, at full rate.
- Pose match rate with SteamVR's prediction on: the stats line; M should be close to N. If it
  is low, SteamVR may integrate the velocity differently (angular acceleration?): set
  `steamvr_prediction` to false and report it.
- Hub/dashboard: the left and right eye show the same background now that every layer is drawn
  (2026-12-16: the curtain behind the dashboard differed per eye).
- The GPU choice on laptops with two GPUs, and with an IddCx virtual display.
- SudoVDA and Virtual Display Driver report an indirect output technology (so `virtual`
  finds them); switching Duplicate to Extend from inside vrserver works and keeps the
  virtual display's mode.
- Extended mode on Windows (direct_mode = false) as the fallback.
