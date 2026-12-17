/*
 * pose_protocol.h - pose protocol v0 shared by sunshineVRbridge, its
 * OpenVR driver and (re-implemented in Java) moonlightVRmod.
 *
 * The wire protocol is the SlimeVR tracker UDP protocol, plus extension
 * packets in the 0x564D00xx range ("VM"), which SlimeVR-Server ignores.
 * Every multi-byte field is big-endian. See docs/protocol.md.
 */
#ifndef SVB_POSE_PROTOCOL_H
#define SVB_POSE_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "svb/quat.h"
#include "svb/status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Ports ------------------------------------------------------------ */

enum {
    SVB_PORT_SLIMEVR = 6969, /* SlimeVR-Server default, for reference */
    SVB_PORT_BRIDGE = 6970,  /* sunshineVRbridge default */
};

/* ---- Packet types ------------------------------------------------------ */

enum svb_packet_type {
    SVB_PKT_HEARTBEAT = 0,
    SVB_PKT_ROTATION = 1, /* client->server: legacy rotation (OwoTrack);
                             server->client: heartbeat with no payload */
    SVB_PKT_HANDSHAKE = 3,
    SVB_PKT_ACCEL = 4,
    SVB_PKT_PING_PONG = 10,
    SVB_PKT_SENSOR_INFO = 15,
    SVB_PKT_ROTATION_DATA = 17,
    SVB_PKT_USER_ACTION = 21,
    SVB_PKT_ROTATION_AND_ACCEL = 23,
    SVB_PKT_BUNDLE = 100,
    SVB_PKT_BUNDLE_COMPACT = 101,

    /* Extensions ("VM" namespace). Ignored by SlimeVR-Server. */
    SVB_PKT_EXT_POSE_TIMESTAMP = 0x564D0001,    /* v0, client->bridge */
    SVB_PKT_EXT_TIME_SYNC = 0x564D0002,         /* v0, client->bridge */
    SVB_PKT_EXT_DISPLAY_INFO = 0x564D0003,      /* v1, client->bridge */
    SVB_PKT_EXT_POSITION_FEEDBACK = 0x564D0004, /* v2, reserved */
    SVB_PKT_EXT_RENDER_INFO = 0x564D0005,       /* v2, bridge->client */
    SVB_PKT_EXT_FRAME_POSE = 0x564D0006         /* v2, bridge->client */
};

enum svb_user_action {
    SVB_ACTION_RESET_FULL = 2,
    SVB_ACTION_RESET_YAW = 3,
    SVB_ACTION_RESET_MOUNTING = 4,
    SVB_ACTION_PAUSE_TRACKING = 5,
};

enum {
    SVB_HEADER_SIZE = 12,          /* int32 type + int64 packet number */
    SVB_HANDSHAKE_REPLY_SIZE = 64, /* raw, no header */
    SVB_MAX_DATAGRAM = 1500,
    SVB_FIRMWARE_MAX = 64,
};

/* Firmware string prefix of clients that speak the extensions. */
#define SVB_CLIENT_FIRMWARE_PREFIX "moonlightVRmod/"
/* Text after byte 3 in the handshake reply, as sent by SlimeVR-Server. */
#define SVB_HANDSHAKE_REPLY_TEXT "Hey OVR =D 5"

/* ---- Decoded packets --------------------------------------------------- */

typedef struct svb_handshake {
    int32_t board_type;
    int32_t imu_type;
    int32_t mcu_type;
    int32_t protocol_version;
    char firmware[SVB_FIRMWARE_MAX]; /* NUL-terminated, may be empty */
    uint8_t mac[6];
    bool has_mac;
} svb_handshake;

typedef struct svb_rotation {
    uint8_t sensor_id;
    svb_quat q; /* device -> world, as sent by the client */
    bool has_accel;
    svb_vec3 accel; /* m/s^2, only with SVB_PKT_ROTATION_AND_ACCEL */
} svb_rotation;

typedef struct svb_accel {
    uint8_t sensor_id;
    svb_vec3 accel;
} svb_accel;

typedef struct svb_sensor_info {
    uint8_t sensor_id;
    uint8_t status;
    uint8_t imu_type;
} svb_sensor_info;

typedef struct svb_pose_timestamp {
    uint8_t sensor_id;
    int64_t sensor_time_us; /* sensor sample time, client clock */
    int64_t send_time_us;   /* time the datagram was sent, client clock */
} svb_pose_timestamp;

typedef struct svb_time_sync {
    int32_t ping_id;
    int64_t client_time_us; /* client clock when the pong was sent */
} svb_time_sync;

/* What the phone shows: stream size (both eyes side by side), refresh and
 * the lens field of view of the left eye as tangents of the half angles, all
 * positive. The right eye mirrors left/right. */
typedef struct svb_display_info {
    uint16_t width;
    uint16_t height;
    float refresh_hz;
    float ipd_m;
    float tan_left;  /* outer */
    float tan_right; /* inner (nose side) */
    float tan_up;
    float tan_down;
} svb_display_info;

enum svb_render_info_flags {
    SVB_RENDER_INFO_FRAME_POSES = 1u << 0,      /* FRAME_POSE packets follow for every frame */
    SVB_RENDER_INFO_MARK_FRAME_INDEX = 1u << 1, /* the mark carries frame_index, not pose_id */
};

/* What the SteamVR driver renders (bridge -> client): the eye images are
 * side by side below image_top rows; the pose mark is in the top-left
 * corner of the stream. Tangents are the left eye's, positive. */
typedef struct svb_render_info_pkt {
    uint16_t eye_width;
    uint16_t eye_height;
    uint16_t image_top;
    uint16_t mark_cell_px; /* 0: no pose mark */
    uint32_t flags;        /* SVB_RENDER_INFO_* */
    float tan_outer;
    float tan_inner;
    float tan_up;
    float tan_down;
} svb_render_info_pkt;

/* The rotation a frame was rendered with (bridge -> client):
 * rendered = head(pose_id) * delta, delta in the head frame (OpenVR axes:
 * x right, y up, z back). */
typedef struct svb_frame_pose {
    uint64_t pose_id; /* the ID in the frame's pose mark */
    uint64_t frame_index;
    svb_quat delta;
    float prediction_s; /* how far SteamVR predicted past the sample */
} svb_frame_pose;

typedef struct svb_packet {
    int32_t type; /* enum svb_packet_type, or an unknown value */
    union {
        svb_handshake handshake;
        svb_rotation rotation;
        svb_accel accel;
        int32_t ping_id;
        svb_sensor_info sensor_info;
        uint8_t user_action;
        svb_pose_timestamp pose_timestamp;
        svb_time_sync time_sync;
        svb_display_info display_info;
        svb_render_info_pkt render_info;
        svb_frame_pose frame_pose;
    } u;
} svb_packet;

enum { SVB_MAX_PACKETS_PER_DATAGRAM = 16 };

typedef struct svb_datagram {
    int32_t outer_type;     /* type in the header (SVB_PKT_BUNDLE for bundles) */
    uint64_t packet_number; /* header number; the pose ID for pose bundles */
    size_t count;           /* decoded packets, unknown types included */
    size_t dropped;         /* inner packets past SVB_MAX_PACKETS_PER_DATAGRAM */
    svb_packet packets[SVB_MAX_PACKETS_PER_DATAGRAM];
} svb_datagram;

/*
 * Decode one datagram. Unknown packet types are kept with only `type` set.
 * Never reads past `len`; malformed input returns SVB_ERR_PROTOCOL and
 * leaves `out` in an unspecified but safe state.
 */
svb_status svb_proto_decode(const uint8_t *buf, size_t len, svb_datagram *out);

/* ---- Encoders ------------------------------------------------------------
 * Each writes into buf (capacity cap) and stores the byte count in *written.
 * They return SVB_ERR_NOSPACE if cap is too small.
 */

/* Bridge -> client. */
svb_status svb_proto_write_handshake_reply(uint8_t *buf, size_t cap, size_t *written);
svb_status svb_proto_write_heartbeat(uint8_t *buf, size_t cap, size_t *written);
svb_status svb_proto_write_ping(uint8_t *buf, size_t cap, int32_t ping_id, size_t *written);
svb_status svb_proto_write_sensor_info_ack(uint8_t *buf, size_t cap, uint8_t sensor_id,
                                           uint8_t status, size_t *written);

/* Client -> bridge (used by the simulator and the tests). */
svb_status svb_proto_write_handshake(uint8_t *buf, size_t cap, uint64_t packet_number,
                                     const svb_handshake *hs, size_t *written);

typedef struct svb_bundle_writer {
    uint8_t *buf;
    size_t cap;
    size_t len;
    svb_status status; /* sticky: first error wins */
} svb_bundle_writer;

void svb_bundle_begin(svb_bundle_writer *w, uint8_t *buf, size_t cap, uint64_t packet_number);
void svb_bundle_add_rotation_data(svb_bundle_writer *w, uint8_t sensor_id, svb_quat q);
void svb_bundle_add_accel(svb_bundle_writer *w, uint8_t sensor_id, svb_vec3 accel);
void svb_bundle_add_pose_timestamp(svb_bundle_writer *w, const svb_pose_timestamp *ts);
void svb_bundle_add_pong(svb_bundle_writer *w, int32_t ping_id);
void svb_bundle_add_time_sync(svb_bundle_writer *w, const svb_time_sync *ts);
void svb_bundle_add_display_info(svb_bundle_writer *w, const svb_display_info *di);
void svb_bundle_add_render_info(svb_bundle_writer *w, const svb_render_info_pkt *ri);
void svb_bundle_add_frame_pose(svb_bundle_writer *w, const svb_frame_pose *fp);
svb_status svb_bundle_end(svb_bundle_writer *w, size_t *written);

/* Plausible values: sizes 64..8192 with an even width, 20..500 Hz, IPD
 * 0.04..0.09 m, tangents 0.1..10. */
bool svb_display_info_valid(const svb_display_info *di);

/* True if the handshake comes from a client that speaks the extensions. */
bool svb_handshake_is_extended_client(const svb_handshake *hs);

#ifdef __cplusplus
}
#endif

#endif /* SVB_POSE_PROTOCOL_H */
