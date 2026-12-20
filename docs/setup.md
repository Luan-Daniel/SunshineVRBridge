# Setup guide

How to go from nothing to a VR session: a PC with a Sunshine-family streaming host and SteamVR,
and an Android phone in a VR viewer running **moonlightVRmod**. The setup script does almost
all of it; every step is also described by hand at the end, for hosts the script does not know.

> Status: early test builds. Tested on Windows with SteamVR and a real phone on a few setups
> only (open items in [driver.md](driver.md#to-check-on-the-first-real-run)). Expect rough
> edges and report what you see in the session and bridge logs in
> [Issues](https://github.com/Luan-Daniel/SunshineVRBridge/issues).

## 1. What you need

| Where | What |
|---|---|
| PC | Windows 10/11 (main target) or Linux (bridge and extended mode only, see [linux.md](linux.md)) |
| PC | [Steam](https://store.steampowered.com/) with **SteamVR** installed and started once |
| PC | A streaming host: Apollo, Vibepollo, Vibeshine or Sunshine (table below) |
| PC | The SunshineVRBridge package from [Releases](https://github.com/Luan-Daniel/SunshineVRBridge/releases) (`sunshinevrbridge-<version>-windows-x64.zip` or `-linux-x64.tar.gz`), or build it (section 8) |
| Phone | Android with a gyroscope, **[moonlightVRmod](https://github.com/Luan-Daniel/moonlightVRmod)** installed (APK from its [Releases](https://github.com/Luan-Daniel/moonlightVRmod/releases)) |
| Phone | A VR viewer (Cardboard or similar); its QR code helps |
| Network | Phone and PC on the same local network (5 GHz Wi-Fi or better) |

### Which streaming host

SteamVR is drawn on one monitor of the PC and the host streams that monitor to the phone.
That monitor should have exactly the stream size (both eyes side by side), so the best one is
a virtual monitor made for the stream. Hosts with a built-in virtual display make it for you.

| Host | Virtual display | Notes for VR |
|---|---|---|
| [Apollo](https://github.com/ClassicOldSong/Apollo) (Windows) | built in (SudoVDA), follows the client's resolution and frame rate | Easiest on Windows (section 3.1). |
| [Vibepollo](https://github.com/Nonary/Vibepollo) (Windows) | built in | Same as Apollo. |
| [Vibeshine](https://github.com/Nonary/vibeshine) (Windows; Linux beta) | built in, one per client | Same as Apollo. |
| [Sunshine](https://github.com/LizardByte/Sunshine) (Windows, Linux) | none | Needs a virtual display driver, a dummy plug or a spare monitor (section 3.2). |
| Other Sunshine forks | depends | Works if it runs `prep-cmd` / `detached` commands like Sunshine. The script finds it when it keeps the `<name>\config\apps.json` layout; otherwise add the app by hand (section 7). |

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
  (backup of `apps.json` next to it) and restarts the host's service. With the default display
  target the app has Apollo's **Always use Virtual Display** (and Vibeshine's virtual screen,
  extended) turned on, so the host makes the virtual display for it.

Run it again after every update: it is safe to repeat. Useful options (from a PowerShell
window in the package folder: `powershell -ExecutionPolicy Bypass -File scripts\setup.ps1 ...`,
or append them to `setup.cmd`):

| Option | Effect |
|---|---|
| `-Check` | Only report what is installed and what is missing (no administrator rights needed). |
| `-ForceDriver` | Make SteamVR use this driver even when another headset driver is registered. |
| `-Display <target>` | The monitor SteamVR is shown on: `auto` (default), `virtual`, `primary`, `secondary`, a number or a name (section 3). |
| `-ConfigureVRto3D` | Turn on VRto3D's OpenTrack input, for the VRto3D path (section 6). |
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

## 3. Which monitor shows SteamVR

The driver opens a borderless window with both eyes on one monitor and the host streams that
monitor. Two things must agree: the monitor the driver picks (`[display] target` in
`sunshinevrbridge.ini`, or `setup -Display`) and the monitor the host captures.

| `[display] target` | Monitor | Use it with |
|---|---|---|
| `auto` (default) | a monitor of the stream size, preferring a virtual one; else any virtual one | Apollo-family hosts; Sunshine with a virtual display driver or dummy plug |
| `virtual` | only a virtual monitor (Apollo/SudoVDA, Virtual Display Driver, Parsec...) | same, when a real monitor has the stream size too |
| `primary` | the Windows main display; it is covered by SteamVR while VR runs | Sunshine on a PC with one screen and nothing else |
| `secondary` | a real monitor that is not the main one | a second screen or a dummy plug you keep for streaming |
| `0`, `1`, `2`... | the n-th monitor, in Windows' order | anything `--list-displays` shows |
| `DISPLAY2`, `DELL`... | that Windows display name, or part of the monitor's name | same |

`sunshinevrbridge --list-displays --config <ini>` (or `setup -Check`) lists the monitors and
shows which one the target picks. The driver also writes the list and its choice in the
SteamVR log (`vrserver.txt`, lines starting with `sunshinevr`).

When Windows mirrors the screens (**Duplicate** in Win+P) the virtual display is only a copy
of the main one, so SteamVR cannot get its own monitor. The driver then switches Windows to
**Extend**, like Win+P would (`[display] extend = false` turns that off). Windows remembers
it for that set of screens, so it happens once.

If the chosen monitor does not have the stream size the host scales it: it still works, but
the image is softer and the phone may not read the pose mark (no reprojection). Set that
monitor to the stream size when you can.

### 3.1 Apollo, Vibepollo, Vibeshine (Windows)

1. Run the setup script (section 2). It adds **VR (SteamVR)** with **Always use Virtual
   Display** on. Nothing else to change in the host.
2. Check once, in the host's web UI, **Applications → VR (SteamVR)**: "Always use Virtual
   Display" (Apollo) or "Virtual screen" (Vibeshine) is on. If you added the app by hand,
   turn it on there: without it Apollo streams your normal screen and SteamVR is not shown
   on the stream, because Moonlight (unlike Artemis) does not ask for a virtual display.
3. Leave the host's display options as they are. If you changed **Audio/Video → Advanced
   display device options → Device configuration** to "Deactivate other displays", that also
   works: the virtual display becomes the only one.
4. Start the app from moonlightVRmod. Apollo makes a virtual display of the phone's
   resolution, the bridge starts, SteamVR starts once the phone sends poses, and the driver
   finds the virtual display by itself.

### 3.2 Sunshine (Windows)

Sunshine streams one existing monitor (`output_name`). Pick one of these:

**A. Virtual display driver (recommended).**

1. Install [Virtual Display Driver](https://github.com/VirtualDrivers/Virtual-Display-Driver)
   (IddCx, free). In its control app add a mode with the stream size, for example 2400 x 1080
   at 60 Hz (the phone's own screen size is a good start), and enable one monitor.
2. Win+P → **Extend** (the driver also does this when VR starts).
3. In Sunshine's web UI, **Configuration → Audio/Video**:
   - **Display device id** (`output_name`): the virtual monitor. Sunshine's log lists the
     monitors and their ids at start; pick the one named like the driver ("Virtual Display").
   - **Device configuration**: "Activate the display automatically"; **Resolution**: "Use the
     client's", with "Optimize game settings" on in moonlightVRmod, so Sunshine sets the
     virtual monitor to the phone's stream size.
4. Keep `[display] target = auto` (or `virtual`).

This changes what Sunshine streams for every app. To stream your normal screen for the other
apps, use a fork with a per-app display (Vibeshine) or switch `output_name` back by hand.

**B. Dummy HDMI/DP plug or a spare monitor.** Plug it in, set it to the stream size, choose
**Extend**, point `output_name` at it and set `[display] target = secondary` (or its name).

**C. Only one screen.** Leave `output_name` empty (Sunshine streams the main display) and set
`[display] target = primary`. SteamVR covers your screen while VR runs. Set the screen to the
stream size, or accept a scaled image without reprojection.

### 3.3 Linux

The driver runs in extended mode (SteamVR's own window, see [linux.md](linux.md)), so
`[display] target` is not used yet. Put SteamVR's window on the monitor the host captures.

## 4. Set up the phone

1. Install moonlightVRmod from its [Releases](https://github.com/Luan-Daniel/moonlightVRmod/releases)
   (it installs next to the official Moonlight, as **Moonlight VR**).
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

## 5. Start a session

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

## 6. Our driver or VRto3D

- **Our driver** (`driver_sunshinevr`, default): shows the phone as the headset, draws both eyes
  on the monitor of section 3 and stamps the pose ID for reprojection on the phone (direct mode,
  Windows). Settings in [driver.md](driver.md).
- **VRto3D** (milestone M1 path, no reprojection): install
  [VRto3D](https://github.com/oneup03/VRto3D), run setup with `-ConfigureVRto3D`, and make
  SteamVR pick VRto3D (`"forcedDriver": "vrto3d"` in `steamvr.vrsettings`, or disable
  `sunshinevr` in SteamVR's Startup / Manage Add-ons). The bridge feeds it over OpenTrack UDP
  4242.

With both installed, SteamVR uses whichever it finds first: choose with `-ForceDriver` (ours)
or the setting above (VRto3D).

## 7. Manual setup (any host, no script)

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
   | Always use Virtual Display (Apollo, Vibepollo) / Virtual screen (Vibeshine) | on, unless `[display] target` is a real monitor (section 3) |

   On Linux use `"<package>/scripts/vr-session.sh" start` and `... stop` (prefix
   `flatpak-spawn --host` for a Flatpak host). `setup -PrintAppJson` prints the same entry as
   JSON for hosts that take `apps.json` directly.

Without any host app, run it yourself: `sunshinevrbridge --config <ini>`, then start SteamVR
after the phone connects; `sunshinevrbridge --stop` at the end.

## 8. Build the package yourself

```sh
cmake --preset linux-release && cmake --build --preset linux-release
cmake --install build/linux-release --prefix dist        # dist/ is the package
```

Windows: `cmake --preset windows-msvc`, `cmake --build --preset windows-msvc-release`,
`cmake --install build/windows-msvc --config Release --prefix dist`.

## 8.1 Ports

| Port | Default | What | Change it with |
|---|---|---|---|
| UDP pose port | 6970 | the phone sends poses here (LAN) | `[network] listen_port` in the ini, or `sunshinevrbridge --port N`; the same number in moonlightVRmod's VR settings; `setup -Port N` (Windows) also writes the ini and the firewall rule |
| UDP control port | 6971 | `--recenter`, `--status`, `--stop` (loopback only) | `[network] control_port`, or `--control-port N`; 0 turns it off. The session script reads it from the same ini |

The ini is `C:\ProgramData\sunshineVRbridge\sunshinevrbridge.ini` on Windows and
`~/.config/sunshinevrbridge/sunshinevrbridge.ini` on Linux. SlimeVR-Server keeps 6969.

## 8.2 Field of view

`[render]` in the ini decides what SteamVR renders for each eye (read when SteamVR starts):

| `fov` | Renders |
|---|---|
| `symmetric` (default) | the phone's lens FOV, the wider side of each axis |
| `asymmetric` | the phone's lens FOV as it is (less wasted image towards the nose) |
| `custom` | `fov_outer_deg`, `fov_inner_deg`, `fov_up_deg`, `fov_down_deg`: half angles of the left eye (the right eye mirrors), for viewers whose QR profile is off |

`overscan` (1.0 to 2.0) renders a margin past the lens edge, which the phone's reprojection
shows when you turn your head quickly. `asymmetric`, `custom` and `overscan` need a
moonlightVRmod that reads RENDER_INFO (it then maps the image with the FOV actually rendered).

## 9. Troubleshooting

| Symptom | Check |
|---|---|
| `session.log` says "no pose from the phone" | VR mode on for this PC in moonlightVRmod; same network; firewall rule (`setup -Check`); bridge port matches on both sides. |
| SteamVR shows the wrong size or refresh rate | SteamVR started before the phone connected: quit and start the app again. |
| SteamVR says no headset / uses another driver | `setup -Check` lists the registered drivers; use `-ForceDriver`. |
| The view turns the wrong way | `[orientation] mount` in the ini (`landscape_left` / `landscape_right`); for VRto3D also `[opentrack] invert_*`. |
| SteamVR does not start | Steam must be running and signed in on the PC. |
| Apollo: the stream shows the normal desktop, not SteamVR | "Always use Virtual Display" is off for the VR app (run setup again, or turn it on in Applications). |
| The stream shows SteamVR twice, or the desktop is mirrored | Windows is in **Duplicate**: Win+P → **Extend** (the driver does it unless `[display] extend = false`). |
| SteamVR opens in a normal window on the main screen | No monitor fits `[display] target`: `sunshinevrbridge --list-displays --config <ini>` shows the monitors and what the target picks; the SteamVR log (`vrserver.txt`, `sunshinevr` lines) says why. |
| Black or wrong screen in the stream | The host captures another monitor than the driver draws on: with Sunshine point `output_name` at the monitor `--list-displays` picks, or set the target to the one Sunshine streams. |
| Blurry image, no reprojection | The monitor is not the stream size and the host scales it (the SteamVR log says so): set that monitor to the stream size. |
| A small black-and-white block in the top-left corner of the left eye | The pose mark (pose ID for reprojection, [pose-mark.md](pose-mark.md)). A moonlightVRmod with reprojection hides it; `[render] mark_strip = true` moves it above the image. Without reprojection you can turn it off: `"pose_mark": false` in the `driver_sunshinevr` section of `steamvr.vrsettings`. |
| First stream of the day shows the wrong screen | Windows was mirroring (Duplicate) and switched to Extend after the host had started capturing. The VR app's prep command (`vr-session prepare`) now switches before the capture starts: run setup again so the app gets it. |
| The new app is not listed | Restart the host (service) or its web UI page; with a host in another folder use `-HostConfigDir`. |
| UDP 6970 already in use | Another bridge or SlimeVR-Server: `setup -Check` names the program. |

## Licences

sunshineVRbridge is MIT licensed ([LICENSE](../LICENSE)); `third_party/openvr` keeps its
BSD-3-Clause licence. The other pieces are separate programs under their own licences:
moonlightVRmod and the streaming hosts are GPL-3.0, VRto3D is LGPL-3.0. They only talk to the
bridge over the network or shared memory, so the bridge's licence is independent of theirs.
