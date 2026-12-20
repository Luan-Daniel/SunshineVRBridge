# SunshineVRBridge

[![CI](https://github.com/Luan-Daniel/SunshineVRBridge/actions/workflows/ci.yml/badge.svg)](https://github.com/Luan-Daniel/SunshineVRBridge/actions/workflows/ci.yml)
[![Latest release](https://img.shields.io/github/v/release/Luan-Daniel/SunshineVRBridge?include_prereleases&sort=semver)](https://github.com/Luan-Daniel/SunshineVRBridge/releases)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

**Use an Android phone in a cheap VR viewer as a SteamVR headset, streamed from your own PC
with open source tools.** SunshineVRBridge is the PC half: it takes the head rotation from the
phone, gives it to SteamVR as a headset, and tells the phone which pose each frame was drawn
with, so the phone can correct the image for your latest head movement (reprojection).

The video itself goes through an ordinary game streaming host (Sunshine, Apollo, Vibeshine),
unchanged. The phone half is **[moonlightVRmod](https://github.com/Luan-Daniel/moonlightVRmod)**,
a VR fork of Moonlight for Android.

> **Status: early test builds (0.x).** First tests on Windows with SteamVR and a real phone
> (direct mode, reprojection on the phone) went well, but only a few setups have been tried, so
> expect rough edges. Linux runs the bridge and the driver in extended mode only. Reports are
> welcome in [Issues](https://github.com/Luan-Daniel/SunshineVRBridge/issues).

**Quick links:** [Download](https://github.com/Luan-Daniel/SunshineVRBridge/releases) ·
[Setup guide](docs/setup.md) · [Troubleshooting](docs/setup.md#9-troubleshooting) ·
[Changelog](CHANGELOG.md) · [Phone app](https://github.com/Luan-Daniel/moonlightVRmod) ·
[Developer guide](docs/development.md)

## How the pieces fit

| Project | Runs on | Role |
|---|---|---|
| [Sunshine](https://github.com/LizardByte/Sunshine), [Apollo](https://github.com/ClassicOldSong/Apollo), [Vibeshine / Vibepollo](https://github.com/Nonary/vibeshine) | PC | Streaming host: captures the monitor where SteamVR draws and streams it as video. Used as is, no changes. |
| **SunshineVRBridge** (this repo) | PC | Receives the head pose, feeds SteamVR through its own driver, starts and stops the VR session as one app of the host. |
| [moonlightVRmod](https://github.com/Luan-Daniel/moonlightVRmod) | Android | Plays the stream split for both lenses, sends the head pose to the bridge, reprojects each frame with the latest pose. |
| [SteamVR](https://store.steampowered.com/app/250820/SteamVR/) | PC | Runs the VR games and sees the phone as a headset. |

```
          head pose (UDP 6970)                    shared memory
  phone ───────────────────────────► bridge ────────────────────► SteamVR driver
moonlightVRmod ◄─ which pose each frame used ─┘                   (draws both eyes on a
    ▲                                                              virtual monitor)
    │                video (Moonlight protocol, unchanged)                │
    └────────────── Sunshine / Apollo / Vibeshine ◄── captures ───────────┘
```

Controllers and body tracking connect to the PC with the tools that already do it well
(SlimeVR, PSMoveServiceEx, ...). The bridge also accepts plain SlimeVR UDP clients such as
OwoTrack, and can feed [VRto3D](https://github.com/oneup03/VRto3D) over OpenTrack instead of
its own driver.

## Get started

1. **PC:** install a streaming host (Apollo, Vibepollo or Vibeshine is easiest on Windows) and
   SteamVR. Start SteamVR once.
2. **PC:** download `sunshinevrbridge-<version>-windows-x64.zip` from
   [Releases](https://github.com/Luan-Daniel/SunshineVRBridge/releases), extract it somewhere
   permanent and double-click **`setup.cmd`**. It installs the bridge, registers the SteamVR
   driver, opens the firewall port and adds a **VR (SteamVR)** app to your host.
   On Linux, extract the `.tar.gz` and run `scripts/setup.sh`.
3. **Phone:** install moonlightVRmod from its
   [releases](https://github.com/Luan-Daniel/moonlightVRmod/releases), pair it with the host,
   long-press the PC and turn on **VR mode**, then import your viewer's QR code in
   **Settings → VR mode**.
4. Start **VR (SteamVR)** from the app and put the phone in the viewer. Volume up recenters.

The [setup guide](docs/setup.md) covers each host, the right monitor setup, the phone settings
and a troubleshooting table. `setup.cmd -Check` (or `scripts/setup.sh --check`) reports what
is missing.

### Which versions go together

| SunshineVRBridge | moonlightVRmod | Protocol |
|---|---|---|
| 0.2.1 and later (0.2.2 recommended) | 0.1.0 and later | v2 (RENDER_INFO, FRAME_POSE, alternating pose mark) |

Older or newer pairs still connect (unknown packets are ignored), but reprojection needs both
sides at protocol v2.

## Documentation

| For | Document |
|---|---|
| Users | [Setup guide](docs/setup.md): install, hosts, monitor, phone, ports, field of view, troubleshooting |
| Users | [SteamVR driver](docs/driver.md): settings, direct mode, reading the SteamVR log |
| Users | [Linux](docs/linux.md): what works on Linux today |
| Users | [Changelog](CHANGELOG.md) |
| Developers | [Developer guide](docs/development.md): building, testing, code layout and rules, releases |
| Developers | [Pose protocol](docs/protocol.md) (shared with moonlightVRmod) and [test vectors](protocol/test-vectors.txt) |
| Developers | [Pose mark](docs/pose-mark.md): how each frame carries its pose ID |
| Phone side | [moonlightVRmod VR mode docs](https://github.com/Luan-Daniel/moonlightVRmod/blob/master/docs/VR.md) (Portuguese) |

**Em português:** a ponte recebe a orientação da cabeça do celular (moonlightVRmod) e a entrega
ao SteamVR como um headset; o vídeo continua indo pelo Sunshine/Apollo/Vibeshine. Baixe o
pacote em [Releases](https://github.com/Luan-Daniel/SunshineVRBridge/releases), rode
`setup.cmd` e siga o [guia de instalação](docs/setup.md) (em inglês). A documentação do app,
em português, está no [moonlightVRmod](https://github.com/Luan-Daniel/moonlightVRmod/blob/master/docs/VR.md).

## What is in the package

| Piece | What it does |
|---|---|
| `sunshinevrbridge` | Pose server (SlimeVR UDP protocol + extensions): picks the active client, recenters, syncs clocks, publishes the pose for the driver, optional OpenTrack output for VRto3D, per-client stats |
| `sunshinevr/` (`driver_sunshinevr`) | SteamVR headset driver: direct mode on Windows (draws both eyes on the streamed monitor and stamps each frame's pose ID), extended mode elsewhere |
| `setup.cmd`, `scripts/` | Installer, checker and the start/stop session script the host runs |
| `svb_simclient`, `svb_shmdump`, `svb_posemark` | Test tools: fake phone client, shared memory dump, pose mark checker |

## Credits

- [Moonlight](https://moonlight-stream.org) by Cameron Gutman and contributors, the client
  moonlightVRmod is built on.
- [Sunshine](https://github.com/LizardByte/Sunshine) (LizardByte),
  [Apollo](https://github.com/ClassicOldSong/Apollo) (ClassicOldSong) and
  [Vibeshine / Vibepollo](https://github.com/Nonary/vibeshine) (Nonary): the streaming hosts.
- [OpenVR](https://github.com/ValveSoftware/openvr) by Valve: the driver API
  (`openvr_driver.h` is vendored).
- [SlimeVR](https://github.com/SlimeVR/SlimeVR-Server) and
  [OwoTrack](https://github.com/abb128/owoTrackVRSyncMobile): the tracker UDP protocol this
  bridge speaks, extended for VR.
- [VRto3D](https://github.com/oneup03/VRto3D) by oneup03: the first SteamVR path (M1).
- [cmocka](https://cmocka.org) for the unit tests; the One Euro filter by Géry Casiez,
  Nicolas Roussel and Daniel Vogel.
- Prior art that showed phone VR streaming works: [ALVR](https://github.com/alvr-org/ALVR),
  [PhoneVR](https://github.com/PhoneVR-Developers/PhoneVR) and the closed source iVRy.

## License

SunshineVRBridge is MIT licensed, see [LICENSE](LICENSE).
`third_party/openvr/openvr_driver.h` keeps its BSD-3-Clause license
([third_party/openvr/LICENSE](third_party/openvr/LICENSE)); cmocka (Apache-2.0) is only used to
build the tests.

The other projects above are separate programs under their own licenses (moonlightVRmod,
Moonlight and the streaming hosts are GPL-3.0, VRto3D is LGPL-3.0). They talk to the bridge only
over the network or shared memory, so the bridge's license does not depend on theirs.
