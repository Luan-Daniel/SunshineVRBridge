# Pose protocol v0

The protocol between moonlightVRmod (the Android client) and sunshineVRbridge is the
[SlimeVR](https://github.com/SlimeVR/SlimeVR-Server) tracker UDP protocol, plus a few
extension packets. Anything that speaks the SlimeVR protocol (OwoTrack, SlimeVR firmware)
can feed the bridge, and moonlightVRmod can feed a SlimeVR-Server, which ignores the
extensions.

The C definitions are in [`core/include/svb/pose_protocol.h`](../core/include/svb/pose_protocol.h).
Byte-exact examples are in [`protocol/test-vectors.txt`](../protocol/test-vectors.txt).

## Transport

- UDP. The bridge listens on port **6970** by default (SlimeVR-Server keeps 6969, so both can
  run on the same PC). The client sends to the PC it is streaming from.
- **Every multi-byte field is big-endian.** Floats are IEEE-754 binary32.
- Header of a normal packet: `int32 type`, `int64 packet number`, then the body.
- The client's packet numbers grow by at least 1 per datagram on each connection.
  The bridge drops a datagram whose number is not greater than the last one it accepted
  (0 is always accepted). A new handshake resets the count.
- Every packet the bridge sends has packet number 0.

## Connection

1. **Client → bridge: handshake** (type 3). Fields after the header, all optional from the
   end (old OwoTrack sends fewer):

   | Field | Type | moonlightVRmod value |
   |---|---|---|
   | board type | int32 | 4 (CUSTOM) |
   | IMU type | int32 | 0 (UNKNOWN) |
   | MCU type | int32 | 3 (OWOTRACK_ANDROID) |
   | IMU info | 3 × int32 | 0, 0, 0 |
   | protocol version | int32 | 22 |
   | firmware length | uint8 | length of the next field |
   | firmware | ASCII, no NUL | `moonlightVRmod/<version>` |
   | MAC | 6 bytes | stable, locally administered, derived from the device |

   The firmware prefix `moonlightVRmod/` tells the bridge that the client speaks the extensions.

2. **Bridge → client: handshake reply.** A raw 64-byte datagram with no header:
   byte 0 = `3`, then the ASCII text `Hey OVR =D 5`, then zeros. Same as SlimeVR-Server.

3. **Client → bridge: sensor info** (type 15): `uint8 sensor id` (0), `uint8 status` (1 = OK),
   `uint8 IMU type` (0). The client resends it every second until acknowledged.

4. **Bridge → client: sensor info ack.** No packet number: `int32 15`, `uint8 sensor id`,
   `uint8 status` (6 bytes in total). Same as SlimeVR-Server.

## Keepalive and clock sync

- Every 500 ms the bridge sends each client a **heartbeat** (type 1 with an empty body, 12 bytes)
  and a **ping** (type 10, `int32 ping id`).
- The client answers a ping with a **bundle** that holds the **pong** (type 10, same id) and a
  **TIME_SYNC** extension (`int32 ping id`, `int64 client time µs` at the moment of the reply).
  The bridge estimates `offset = client time − (ping sent + RTT / 2)`; phase P2 filters this.
- The client sends a **heartbeat** (type 0, empty body) after 1 s without samples. If it hears
  nothing from the bridge for 3 s it handshakes again.
- The bridge forgets a client after 10 s of silence (configurable).

## Pose samples

Each sample is one **bundle** (type 100). The bundle's packet number is the **pose ID**, which
later travels through the driver and comes back in the video frame as the pose mark.

Bundle body: repeated `uint16 length`, then `length` bytes holding `int32 type` + body.
Nested bundles and handshakes inside bundles are rejected.

| Inner packet | Type | Body |
|---|---|---|
| Rotation | 17 | `uint8 sensor id`, `uint8 data type` (1), `float x, y, z, w`, `uint8 calibration info` (0) |
| Acceleration (optional) | 4 | `float x, y, z` (m/s², gravity removed), `uint8 sensor id` |
| POSE_TIMESTAMP | 0x564D0001 | `uint8 sensor id`, `int64 sensor timestamp µs`, `int64 send timestamp µs` |

- The quaternion is the raw Android rotation vector: device frame relative to an ENU world
  (X east, Y north, Z up), the same frame as OwoTrack. The bridge does all the axis conversion.
- Both timestamps use the client clock (`CLOCK_BOOTTIME`, `SensorEvent.timestamp / 1000`).
- The bridge also accepts rotation type 23 (Q15 quaternion + acceleration) and the legacy
  type 1 (`float x, y, z, w`) sent by OwoTrack. Without POSE_TIMESTAMP the bridge uses the
  receive time.

## Other messages

- **User action** (type 21, `uint8 action`): 2 (reset full) or 3 (reset yaw) make the bridge
  recenter yaw. moonlightVRmod sends 3 on the recenter button.

## Extension packet types

| Type | Name | Direction | Version |
|---|---|---|---|
| 0x564D0001 | POSE_TIMESTAMP | client → bridge | v0 |
| 0x564D0002 | TIME_SYNC | client → bridge | v0 |
| 0x564D0003 | DISPLAY_INFO | client → bridge | v1 |
| 0x564D0004 | POSITION_FEEDBACK | bridge → client | v2 (reserved) |

Extensions only travel inside normal bundles (type 100): compact bundles (type 101) carry
1-byte types.

### DISPLAY_INFO (v1)

What the phone shows, so the SteamVR driver can match it. 28-byte body:

| Field | Type | Meaning |
|---|---|---|
| width | u16 | stream width in pixels, both eyes side by side (even) |
| height | u16 | stream height in pixels |
| refresh_hz | f32 | display refresh rate |
| ipd_m | f32 | lens / eye distance in metres |
| tan_left | f32 | left eye: tangent of the half angle to the outer edge |
| tan_right | f32 | left eye: tangent of the half angle to the inner (nose) edge |
| tan_up | f32 | tangent of the half angle up |
| tan_down | f32 | tangent of the half angle down |

All tangents are positive; the right eye mirrors left and right. The bridge rejects the
bundle as malformed if a value is out of range: sizes 64–8192, refresh 20–500 Hz, IPD
0.04–0.09 m, tangents 0.1–10.

The client sends it once a second in any bundle (a pose bundle is fine) and again when
something changes. The bridge copies it into the shared memory; the driver reads it when
SteamVR starts the HMD (SteamVR cannot change the render size of a running HMD) and it
overrides the size, refresh, IPD and FOV in the driver settings. The driver's FOV is
symmetric for now: it takes the wider of the two horizontal (and vertical) sides.

## Test vectors

`protocol/test-vectors.txt` has one datagram per line (`name hex`). Expected values:

| Vector | Decodes to |
|---|---|
| `handshake_client` | number 1, board 4, IMU 0, MCU 3, protocol 22, firmware `moonlightVRmod/0.1`, MAC 02:53:56:42:00:01 |
| `handshake_reply` | the 64-byte reply |
| `pose_bundle` | number 42: rotation (sensor 0, x = y = z = w = 0.5), acceleration (1.0, −2.0, 0.5), POSE_TIMESTAMP (sensor 0, 1234567890123, 1234567892000) |
| `pong_time_sync` | number 43: pong 0x12345678, TIME_SYNC (0x12345678, 1234567900000) |
| `heartbeat_bridge` | type 1, number 0, empty |
| `heartbeat_client` | type 0, number 44 |
| `ping_bridge` | type 10, number 0, id 0x12345678 |
| `sensor_info_client` | number 2, sensor 0, status 1, IMU 0 |
| `sensor_info_ack` | sensor 0, status 1 (no packet number) |
| `rotation_owotrack` | type 1, number 7, x = y = z = w = 0.5 |
| `rotation_and_accel` | type 23, number 9, sensor 0, quaternion (0, 0, 0.7071, 0.7071) as x, y, z, w, acceleration (1.0, 0, −2.0) |
| `user_action_reset_yaw` | type 21, number 10, action 3 |
| `display_info` | number 44: DISPLAY_INFO 2400 × 1080, 60 Hz, IPD 0.0625, tangents 1.25, 1.0, 1.5, 1.5 |
