# Setup guide

How to go from nothing to a VR session: a PC with a Sunshine-family streaming host and SteamVR,
and an Android phone in a VR viewer running **moonlightVRmod**. The setup script does almost
all of it; every step is also described by hand at the end, for hosts the script does not know.

> Status: nothing has been tried with SteamVR or a real phone yet (see [driver.md](driver.md)).
> Expect rough edges and report what you see in the session and bridge logs.

## 1. What you need

| Where | What |
|---|---|
| PC | Windows 10/11 (main target) or Linux (bridge and extended mode only, see [linux.md](linux.md)) |
| PC | [Steam](https://store.steampowered.com/) with **SteamVR** installed and started once |
| PC | A streaming host: Apollo, Vibepollo, Vibeshine or Sunshine (table below) |
| PC | The sunshineVRbridge package (CI artifact `sunshinevrbridge-windows` / `-linux`, or build it, section 7) |
| Phone | Android with a gyroscope, **moonlightVRmod** installed (CI artifact `apks` of the moonlightVRmod repo) |
| Phone | A VR viewer (Cardboard or similar); its QR code helps |
| Network | Phone and PC on the same local network (5 GHz Wi-Fi or better) |

### Which streaming host

The phone needs a desktop with the exact stream size to show SteamVR on. Hosts with a built-in
virtual display make that automatic.

| Host | Virtual display | Notes for VR |
|---|---|---|
| [Apollo](https://github.com/ClassicOldSong/Apollo) (Windows) | built in (SudoVDA), follows the client's resolution and frame rate | Easiest on Windows. |
| [Vibepollo](https://github.com/Nonary/Vibepollo) (Windows) | built in | Apollo plus Vibeshine's features; same setup as Apollo. |
| [Vibeshine](https://github.com/Nonary/vibeshine) (Windows; Linux beta) | built in, one per client | Same setup as Apollo. |
| [Sunshine](https://github.com/LizardByte/Sunshine) (Windows, Linux) | none | Needs a virtual display driver (for example [Virtual Display Driver](https://github.com/VirtualDrivers/Virtual-Display-Driver)) or a dummy HDMI plug set to the stream size, and `output_name` pointing at it. |
| Other Sunshine forks | depends | Works if it runs `prep-cmd` / `detached` commands like Sunshine. The script finds it when it keeps the `<name>\config\apps.json` layout; otherwise add the app by hand (section 6). |

No host needs changes: the VR mode runs as one more app in its list.

## 2. Install on the PC

### Windows

1. Install the streaming host and pair the phone with it once (open the host's web UI, enter
   the PIN shown by moonlightVRmod), as you would for plain Moonlight.
2. Start SteamVR once (it creates its settings files), then close it.
3. Extract the sunshineVRbridge package anywhere and double-click **`setup.cmd`**. Accept the
   administrator prompt.

The script then:

- copies the program to `C:\Program Files\sunshineVRbridge`;
- writes the configuration to `C:\ProgramData\sunshineVRbridge\sunshinevrbridge.ini` (kept on
  later runs, so your edits survive updates), with the log next to it;
- registers the SteamVR driver (`vrpathreg adddriver`);
- allows UDP 6970 through Windows Firewall, only from the local subnet;
- adds an app called **VR (SteamVR)** to every Apollo, Vibepollo, Vibeshine or Sunshine it finds
  (backup of `apps.json` next to it) and restarts the host's service.

Run it again after every update: it is safe to repeat. Useful options (from a PowerShell
window in the package folder: `powershell -ExecutionPolicy Bypass -File scripts\setup.ps1 ...`,
or append them to `setup.cmd`):

| Option | Effect |
|---|---|
| `-Check` | Only report what is installed and what is missing (no administrator rights needed). |
| `-ForceDriver` | Make SteamVR use this driver even when another headset driver is registered. |
| `-ConfigureVRto3D` | Turn on VRto3D's OpenTrack input, for the VRto3D path (section 5). |
| `-HostConfigDir <dir>` | A host installed somewhere else: its `config` folder (the one with `apps.json`). |
| `-AppName <name>` | Another name for the app (default `VR (SteamVR)`). |
| `-InstallDir <dir>` | Another install folder. |
| `-SkipDriver`, `-SkipFirewall`, `-SkipHostApp`, `-NoServiceRestart` | Leave that step out. |
| `-PrintAppJson` | Print the app entry to add it by hand. |
| `-Uninstall` (`-Purge`) | Undo everything (and delete configuration and logs). |

### Linux

```sh
./scripts/setup.sh                 # in the extracted package; no root needed
./scripts/setup.sh --check
./scripts/setup.sh --firewall      # also opens UDP 6970 with ufw or firewalld (uses sudo)
```

Installs to `~/.local/share/sunshinevrbridge`, configuration in
`~/.config/sunshinevrbridge/`, logs in `~/.local/state/sunshinevrbridge/`. It finds Sunshine,
Apollo, Vibeshine and Vibepollo under `~/.config/<name>/` and the Sunshine Flatpak (its
commands go through `flatpak-spawn --host`), and restarts the host's systemd user service.
Same options as on Windows, in `--long-form` (`--help` lists them). Needs `python3`.

## 3. Set up the phone

1. Install moonlightVRmod (debug builds install next to the official Moonlight).
2. Add and pair the PC as usual.
3. Long-press the PC and choose **VR mode**. It is remembered per PC.
4. In **Settings → VR mode**:
   - **VR viewer**: your headset; better, open the viewer's QR code link or scan it to import
     its exact lens profile.
   - **Bridge port**: 6970 unless you changed `listen_port`.
   - **Sensor fusion** and **Sensor rate**: start with the system fusion and 200 Hz.
5. In the normal stream settings, set the **resolution** to the size SteamVR renders, both
   eyes side by side. The phone's own screen size (for example 2400 x 1080) is a good start;
   the frame rate to what the phone shows (60, 90 or 120). The phone also sends this to the
   bridge, which passes it to the driver.

## 4. Start a session

Start **VR (SteamVR)** from moonlightVRmod. Then, by itself:

1. The host runs `vr-session start`, which starts the bridge.
2. It waits (up to 20 s) for the phone's first pose, so the driver knows the phone's display
   before SteamVR asks for it, then starts SteamVR.
3. Put the phone in the viewer. Volume up recenters the view, volume down does a full reset
   (if enabled in the settings).

Quitting the app in moonlightVRmod runs `vr-session stop`: it stops the bridge and closes
SteamVR (edit the app's undo command and add `-KeepSteamVR` / `--keep-steamvr` to keep it open).

Logs: `session.log` (what the start/stop script did) and `bridge.log` (clients, rates,
latency), in `C:\ProgramData\sunshineVRbridge\` or `~/.local/state/sunshinevrbridge/`.

## 5. Our driver or VRto3D

- **Our driver** (`driver_sunshinevr`, default): shows the phone as the headset, draws both eyes
  on the virtual display and stamps the pose ID for reprojection on the phone (direct mode,
  Windows). Settings in [driver.md](driver.md).
- **VRto3D** (milestone M1 path, no reprojection): install
  [VRto3D](https://github.com/oneup03/VRto3D), run setup with `-ConfigureVRto3D`, and make
  SteamVR pick VRto3D (`"forcedDriver": "vrto3d"` in `steamvr.vrsettings`, or disable
  `sunshinevr` in SteamVR's Startup / Manage Add-ons). The bridge feeds it over OpenTrack UDP
  4242.

With both installed, SteamVR uses whichever it finds first: choose with `-ForceDriver` (ours)
or the setting above (VRto3D).

## 6. Manual setup (any host, no script)

1. Put the package somewhere permanent. Copy `etc/sunshinevrbridge.ini` somewhere writable and
   set `[log] file`.
2. Register the driver:
   `"<SteamVR>\bin\win64\vrpathreg.exe" adddriver "<package>\sunshinevr"`
   (Linux: `<SteamVR>/bin/vrpathreg.sh adddriver <package>/sunshinevr`).
3. Let UDP 6970 in from the local network.
4. In the host's web UI, **Applications → Add New**:

   | Field | Value (Windows) |
   |---|---|
   | Application Name | `VR (SteamVR)` |
   | Command | leave empty |
   | Detached Commands | `powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "<package>\scripts\vr-session.ps1" start` |
   | Command Preparations → Undo | `powershell.exe -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File "<package>\scripts\vr-session.ps1" stop` |

   On Linux use `"<package>/scripts/vr-session.sh" start` and `... stop` (prefix
   `flatpak-spawn --host` for a Flatpak host). `setup -PrintAppJson` prints the same entry as
   JSON for hosts that take `apps.json` directly.

Without any host app, run it yourself: `sunshinevrbridge --config <ini>`, then start SteamVR
after the phone connects; `sunshinevrbridge --stop` at the end.

## 7. Build the package yourself

```sh
cmake --preset linux-release && cmake --build --preset linux-release
cmake --install build/linux-release --prefix dist        # dist/ is the package
```

Windows: `cmake --preset windows-msvc`, `cmake --build --preset windows-msvc-release`,
`cmake --install build/windows-msvc --config Release --prefix dist`.

## 8. Troubleshooting

| Symptom | Check |
|---|---|
| `session.log` says "no pose from the phone" | VR mode on for this PC in moonlightVRmod; same network; firewall rule (`setup -Check`); bridge port matches on both sides. |
| SteamVR shows the wrong size or refresh rate | SteamVR started before the phone connected: quit and start the app again. |
| SteamVR says no headset / uses another driver | `setup -Check` lists the registered drivers; use `-ForceDriver`. |
| The view turns the wrong way | `[orientation] mount` in the ini (`landscape_left` / `landscape_right`); for VRto3D also `[opentrack] invert_*`. |
| SteamVR does not start | Steam must be running and signed in on the PC. |
| Black or wrong screen in the stream | The host captures another display: with Sunshine set `output_name` to the virtual display; on Apollo-family hosts make sure the virtual display is on for this app. |
| The new app is not listed | Restart the host (service) or its web UI page; with a host in another folder use `-HostConfigDir`. |
| UDP 6970 already in use | Another bridge or SlimeVR-Server: `setup -Check` names the program. |

## Licences

sunshineVRbridge is MIT licensed ([LICENSE](../LICENSE)); `third_party/openvr` keeps its
BSD-3-Clause licence. The other pieces are separate programs under their own licences:
moonlightVRmod and the streaming hosts are GPL-3.0, VRto3D is LGPL-3.0. They only talk to the
bridge over the network or shared memory, so the bridge's licence is independent of theirs.
