# Changelog

## 0.2.2 (2026-12-20)

First release with downloadable packages. No change in the bridge or driver behaviour.

- Release packages on GitHub Releases: `sunshinevrbridge-<version>-windows-x64.zip` and
  `-linux-x64.tar.gz`, built and tested by the new release workflow. Merging a version bump to
  `main` creates and publishes the release by itself.
- New README for users (what it is, how the projects fit, quick start, version table, credits)
  and a developer guide (`docs/development.md`) with building, layout, code rules and the
  release steps.
- Setup guide and driver docs point to the release packages and moonlightVRmod's releases.
- `vcpkg.json` version follows the project version.

## 0.2.1 (2026-12-17)

- The driver draws the pose mark inverted on every other frame (`mark_alternate`, default on),
  so the video encoder can no longer repeat a stale mark during slow head turns.
  moonlightVRmod PR 7 (commit 8dc2ce7 or later) reads both forms.
- `svb_posemark decode` and the core reader accept the inverted mark.
- Prediction and reprojection live on the phone (moonlightVRmod, on by default there); the PC
  side keeps `steamvr_prediction` false and only reports the exact pose of every frame.
- Defaults after Gil's tests: `[render] mark_strip = true` (the app hides the seam) and
  `steamvr_prediction = false` (SteamVR's prediction added jitter in slow turns; the phone's
  reprojection alone was smooth).
- With `steamvr_prediction` on, the pose mark carries the frame index (RENDER_INFO flag bit 1)
  instead of the pose ID, so each frame has a unique key for its FRAME_POSE.
- Every shown frame now gets a FRAME_POSE: when SteamVR's prediction is not a plain
  extrapolation of a reported pose, the driver uses the closest reported pose with an exact
  delta (Gil's test: with prediction on, no frame had one, so the phone could not reproject).
- With `steamvr_prediction` on, the sample age reported to SteamVR is averaged, so network
  jitter no longer becomes pose jitter.

## 0.2.0 (2026-12-17)

Bridge
- `[render]` section: field of view `symmetric` (default, as before), `asymmetric` (the phone's
  lens FOV) or `custom` (per-side angles), plus `overscan` for a reprojection margin and
  `mark_strip` to give the pose mark its own rows above the image.
- New bridge -> phone packets RENDER_INFO (what the driver really renders) and FRAME_POSE (the
  rotation each frame was rendered with), protocol v2 (docs/protocol.md).
- `--port` and `--control-port` override the ini; `--prepare-display` switches Windows to
  Extend before the host starts capturing.

Driver
- No own prediction any more (`prediction_ms` removed): the pose goes to SteamVR with its
  angular velocity and sample age, SteamVR predicts, and the driver tells the phone the exact
  rotation each frame used (`steamvr_prediction`, `vsync_to_photons_ms`).
- Asymmetric FOV, from the bridge or from `fov_outer/inner/up/down_deg`.
- Direct mode draws every layer the compositor submits (scene + overlays) instead of only the
  first, and advances a shared swap texture set once per frame instead of once per eye.
- Layer and frame diagnostics in `vrserver.txt` (docs/driver.md, "Reading the log").
- Render info and frame poses published in a second shared memory block,
  `sunshineVRbridge-frame-v1` (driver -> bridge).

Setup
- The VR app's prep command runs `vr-session prepare` (switch to Extend before capture).
- Ports and FOV documented in docs/setup.md (8.1, 8.2).

## 0.1.0 (2026-12-16)

First test build: bridge P1-P3, driver D0-D1, setup scripts, monitor choice.
