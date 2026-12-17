// svbd_driver.cpp - thin OpenVR layer of the sunshineVRbridge driver.
//
// Only the OpenVR interfaces live here: every decision (settings, tracking,
// display geometry, presenting) is made by the C core in svbd.h. Keep this
// file free of logic so the C parts stay testable without SteamVR.

#include <openvr_driver.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>

#ifdef _WIN32
#include <windows.h>
// after windows.h
#include <timeapi.h>
#endif

#include "svb/clock.h"
#include "svb/pose_protocol.h"
#include "svb/shared_frame.h"
#include "svb/shared_pose.h"
#include "svbd.h"

#if defined(_WIN32)
#define SVBD_EXPORT extern "C" __declspec(dllexport)
#else
#define SVBD_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace
{

constexpr const char *kSection = "driver_sunshinevr";

static_assert(sizeof(svb_shared_pose_entry) == 56, "shared layout differs in C++");

void log_to_steamvr(const char *line)
{
    if (vr::VRDriverLog()) {
        char buf[600];
        std::snprintf(buf, sizeof buf, "[sunshinevr] %s\n", line);
        vr::VRDriverLog()->Log(buf);
    }
}

void read_settings(svbd_settings &s)
{
    svbd_settings_defaults(&s);
    vr::IVRSettings *vs = vr::VRSettings();
    if (!vs) {
        return;
    }
    vr::EVRSettingsError err = vr::VRSettingsError_None;
    auto get_i = [&](const char *key, int32_t def) {
        const int32_t v = vs->GetInt32(kSection, key, &err);
        return err == vr::VRSettingsError_None ? v : def;
    };
    auto get_f = [&](const char *key, float def) {
        const float v = vs->GetFloat(kSection, key, &err);
        return err == vr::VRSettingsError_None ? v : def;
    };
    auto get_b = [&](const char *key, bool def) {
        const bool v = vs->GetBool(kSection, key, &err);
        return err == vr::VRSettingsError_None ? v : def;
    };
    char serial[sizeof s.serial] = {};
    vs->GetString(kSection, "serial", serial, sizeof serial, &err);
    if (err == vr::VRSettingsError_None && serial[0]) {
        std::snprintf(s.serial, sizeof s.serial, "%s", serial);
    }
    const int32_t w = get_i("eye_width", static_cast<int32_t>(s.eye_width));
    const int32_t h = get_i("eye_height", static_cast<int32_t>(s.eye_height));
    if (w >= 64 && w <= 8192 && h >= 64 && h <= 8192) {
        s.eye_width = static_cast<uint32_t>(w);
        s.eye_height = static_cast<uint32_t>(h);
    }
    s.refresh_hz = get_f("refresh_hz", s.refresh_hz);
    s.fov_h_deg = get_f("fov_h_deg", s.fov_h_deg);
    s.fov_v_deg = get_f("fov_v_deg", s.fov_v_deg);
    s.fov_outer_deg = get_f("fov_outer_deg", s.fov_outer_deg);
    s.fov_inner_deg = get_f("fov_inner_deg", s.fov_inner_deg);
    s.fov_up_deg = get_f("fov_up_deg", s.fov_up_deg);
    s.fov_down_deg = get_f("fov_down_deg", s.fov_down_deg);
    s.ipd_m = get_f("ipd_m", s.ipd_m);
    char target[sizeof s.display_target] = {};
    vs->GetString(kSection, "display_target", target, sizeof target, &err);
    if (err == vr::VRSettingsError_None && target[0]) {
        std::snprintf(s.display_target, sizeof s.display_target, "%s", target);
    }
    s.monitor_index = get_i("monitor_index", s.monitor_index);
    s.extend_desktop = get_b("extend_desktop", s.extend_desktop);
    s.direct_mode = get_b("direct_mode", s.direct_mode);
    s.pose_mark = get_b("pose_mark", s.pose_mark);
    const int32_t cell = get_i("mark_cell_px", static_cast<int32_t>(s.mark_cell_px));
    if (cell >= 4 && cell <= 64) {
        s.mark_cell_px = static_cast<uint32_t>(cell);
    }
    s.mark_strip = get_b("mark_strip", s.mark_strip);
    s.mark_alternate = get_b("mark_alternate", s.mark_alternate);
    s.steamvr_prediction = get_b("steamvr_prediction", s.steamvr_prediction);
    const float photons = get_f("vsync_to_photons_ms", s.vsync_to_photons_ms);
    if (photons >= 0.0f && photons <= 200.0f) {
        s.vsync_to_photons_ms = photons;
    }
    s.stale_ms = get_i("stale_ms", s.stale_ms);
    if (get_i("prediction_ms", 0) != 0) {
        svbd_log("prediction_ms is no longer used: SteamVR predicts from the reported velocity "
                 "(steamvr_prediction)");
    }
    svbd_settings_resolve(&s);
}

vr::DriverPose_t make_pose(const svbd_hmd_pose &p, const svbd_settings &s)
{
    const int32_t stale_ms = s.stale_ms;
    vr::DriverPose_t pose = {};
    pose.qWorldFromDriverRotation.w = 1.0;
    pose.qDriverFromHeadRotation.w = 1.0;
    pose.qRotation.w = p.q.w;
    pose.qRotation.x = p.q.x;
    pose.qRotation.y = p.q.y;
    pose.qRotation.z = p.q.z;
    // SteamVR predicts to the frame's photon time from the angular velocity
    // (world frame) and the sample's age. The rotation it renders with is
    // matched back to this pose (svbd_tracking_match) and sent to the phone,
    // so its reprojection starts from the exact rendered rotation. With
    // steamvr_prediction off, the velocity is zero and SteamVR renders the
    // reported rotation as it is.
    if (s.steamvr_prediction && p.valid) {
        pose.vecAngularVelocity[0] = p.omega_world.x;
        pose.vecAngularVelocity[1] = p.omega_world.y;
        pose.vecAngularVelocity[2] = p.omega_world.z;
        // Mean sample age, not this sample's: its jitter would become pose jitter.
        double offset = -static_cast<double>(p.age_smooth_us) * 1e-6;
        if (offset > 0.0) {
            offset = 0.0;
        } else if (offset < -0.1) {
            offset = -0.1; // a stale sample is not worth extrapolating further
        }
        pose.poseTimeOffset = offset;
    }
    pose.poseIsValid = p.valid;
    pose.deviceIsConnected = true; // keep the HMD present while the phone reconnects
    pose.willDriftInYaw = true;
    pose.shouldApplyHeadModel = false;
    const bool ok = p.valid && p.connected && p.age_us < int64_t{stale_ms} * 1000;
    pose.result = !p.valid ? vr::TrackingResult_Uninitialized
                  : ok     ? vr::TrackingResult_Running_OK
                           : vr::TrackingResult_Running_OutOfRange;
    return pose;
}

class Hmd final : public vr::ITrackedDeviceServerDriver,
                  public vr::IVRDisplayComponent,
                  public vr::IVRDriverDirectModeComponent
{
  public:
    explicit Hmd(const svbd_settings &s) : settings_(s)
    {
    }
    ~Hmd()
    {
        Stop();
    }

    const char *Serial() const
    {
        return settings_.serial;
    }

    // ---- ITrackedDeviceServerDriver -------------------------------------
    vr::EVRInitError Activate(uint32_t object_id) override
    {
        object_id_ = object_id;
        tracking_ = svbd_tracking_create(&settings_);
        if (!tracking_) {
            return vr::VRInitError_Driver_Failed;
        }
        // If the bridge already has the phone's display info, it wins over
        // the settings file (SteamVR reads the size only once).
        svbd_hmd_pose first;
        svbd_tracking_poll(tracking_, svb_clock_now_us(), &first);
        if (svbd_settings_apply_display_info(&settings_, svbd_tracking_shared_block(tracking_))) {
            svbd_log("using display info from the phone: %ux%u per eye @ %.1f Hz",
                     settings_.eye_width, settings_.eye_height,
                     static_cast<double>(settings_.refresh_hz));
        }
        if (svbd_settings_apply_display_options(&settings_,
                                                svbd_tracking_shared_block(tracking_))) {
            svbd_log("display target from the bridge: %s (extend %s)", settings_.display_target,
                     settings_.extend_desktop ? "on" : "off");
        }
        const bool fov_from_bridge =
            svbd_settings_apply_render(&settings_, svbd_tracking_shared_block(tracking_));
        svbd_log("fov (%s): left eye tan outer %.3f inner %.3f up %.3f down %.3f; pose mark %s%s; "
                 "SteamVR prediction %s, vsync to photons %.1f ms",
                 fov_from_bridge ? "bridge [render]" : "driver settings",
                 static_cast<double>(settings_.fov.tan_outer),
                 static_cast<double>(settings_.fov.tan_inner),
                 static_cast<double>(settings_.fov.tan_up),
                 static_cast<double>(settings_.fov.tan_down), settings_.pose_mark ? "on" : "off",
                 svbd_image_top(&settings_) ? " in its own strip" : "",
                 settings_.steamvr_prediction ? "on" : "off",
                 static_cast<double>(settings_.vsync_to_photons_ms));

        if (settings_.direct_mode) {
            svb_status st = SVB_OK;
            presenter_ = svbd_presenter_create(&settings_, &st);
            if (!presenter_) {
                svbd_log("direct mode unavailable (%s): using extended mode", svb_status_str(st));
            }
        }

        vr::CVRPropertyHelpers *props = vr::VRProperties();
        const vr::PropertyContainerHandle_t c = props->TrackedDeviceToPropertyContainer(object_id);
        props->SetStringProperty(c, vr::Prop_ModelNumber_String, "sunshineVRbridge HMD");
        props->SetStringProperty(c, vr::Prop_ManufacturerName_String, "sunshineVRbridge");
        props->SetStringProperty(c, vr::Prop_TrackingSystemName_String, "sunshinevr");
        props->SetStringProperty(c, vr::Prop_RenderModelName_String, "generic_hmd");
        props->SetFloatProperty(c, vr::Prop_DisplayFrequency_Float, settings_.refresh_hz);
        props->SetFloatProperty(c, vr::Prop_UserIpdMeters_Float, settings_.ipd_m);
        props->SetFloatProperty(c, vr::Prop_UserHeadToEyeDepthMeters_Float, 0.0f);
        props->SetFloatProperty(c, vr::Prop_SecondsFromVsyncToPhotons_Float,
                                settings_.vsync_to_photons_ms * 0.001f);
        props->SetBoolProperty(c, vr::Prop_IsOnDesktop_Bool, presenter_ == nullptr);
        props->SetBoolProperty(c, vr::Prop_DisplayDebugMode_Bool, presenter_ == nullptr);
        props->SetBoolProperty(c, vr::Prop_HasDisplayComponent_Bool, true);
        props->SetBoolProperty(c, vr::Prop_HasDriverDirectModeComponent_Bool,
                               presenter_ != nullptr);
        if (presenter_) {
            props->SetBoolProperty(c, vr::Prop_DriverDirectModeSendsVsyncEvents_Bool, true);
            props->SetUint64Property(c, vr::Prop_GraphicsAdapterLuid_Uint64,
                                     svbd_presenter_adapter_luid(presenter_));
        }

        OpenFrameChannel();

        running_ = true;
        pose_thread_ = std::thread([this] { PoseLoop(); });
        return vr::VRInitError_None;
    }

    void Deactivate() override
    {
        Stop();
        object_id_ = vr::k_unTrackedDeviceIndexInvalid;
    }

    void EnterStandby() override
    {
    }

    void *GetComponent(const char *name) override
    {
        if (std::strcmp(name, vr::IVRDisplayComponent_Version) == 0) {
            return static_cast<vr::IVRDisplayComponent *>(this);
        }
        if (presenter_ && std::strcmp(name, vr::IVRDriverDirectModeComponent_Version) == 0) {
            return static_cast<vr::IVRDriverDirectModeComponent *>(this);
        }
        return nullptr;
    }

    void DebugRequest(const char *, char *response, uint32_t size) override
    {
        if (size > 0) {
            char stats[768];
            Stats(stats, sizeof stats);
            std::snprintf(response, size, "%s", stats);
        }
    }

    vr::DriverPose_t GetPose() override
    {
        std::lock_guard<std::mutex> g(mutex_);
        return make_pose(last_, settings_);
    }

    // ---- IVRDisplayComponent -------------------------------------------
    void GetWindowBounds(int32_t *x, int32_t *y, uint32_t *w, uint32_t *h) override
    {
        // Extended mode only: the compositor's window. Position 0,0 on the
        // virtual monitor is the usual case; see docs/driver.md.
        *x = 0;
        *y = 0;
        *w = 2u * settings_.eye_width;
        *h = settings_.eye_height;
    }

    bool IsDisplayOnDesktop() override
    {
        return presenter_ == nullptr;
    }
    bool IsDisplayRealDisplay() override
    {
        return false;
    }

    void GetRecommendedRenderTargetSize(uint32_t *w, uint32_t *h) override
    {
        const svbd_viewport v = svbd_eye_viewport(&settings_, 0);
        *w = v.width;
        *h = v.height;
    }

    void GetEyeOutputViewport(vr::EVREye eye, uint32_t *x, uint32_t *y, uint32_t *w,
                              uint32_t *h) override
    {
        const svbd_viewport v = svbd_eye_viewport(&settings_, eye == vr::Eye_Left ? 0 : 1);
        *x = v.x;
        *y = v.y;
        *w = v.width;
        *h = v.height;
    }

    void GetProjectionRaw(vr::EVREye eye, float *l, float *r, float *t, float *b) override
    {
        svbd_projection_raw(&settings_, eye == vr::Eye_Left ? 0 : 1, l, r, t, b);
    }

    vr::DistortionCoordinates_t ComputeDistortion(vr::EVREye, float u, float v) override
    {
        // No lens correction on the PC: the phone does it (moonlightVRmod).
        vr::DistortionCoordinates_t d = {};
        d.rfRed[0] = d.rfGreen[0] = d.rfBlue[0] = u;
        d.rfRed[1] = d.rfGreen[1] = d.rfBlue[1] = v;
        return d;
    }

    bool ComputeInverseDistortion(vr::HmdVector2_t *result, vr::EVREye, uint32_t, float u,
                                  float v) override
    {
        result->v[0] = u;
        result->v[1] = v;
        return true;
    }

    // ---- IVRDriverDirectModeComponent ----------------------------------
    void CreateSwapTextureSet(uint32_t pid, const SwapTextureSetDesc_t *desc,
                              SwapTextureSet_t *out) override
    {
        uint64_t handles[3] = {};
        uint32_t flags = 0;
        (void)svbd_presenter_create_swap_set(presenter_, pid, desc->nWidth, desc->nHeight,
                                             desc->nFormat, desc->nSampleCount, handles, &flags);
        for (int i = 0; i < 3; i++) {
            out->rSharedTextureHandles[i] = handles[i];
        }
        out->unTextureFlags = flags;
    }

    void DestroySwapTextureSet(vr::SharedTextureHandle_t handle) override
    {
        svbd_presenter_destroy_swap_set(presenter_, handle);
    }

    void DestroyAllSwapTextureSets(uint32_t pid) override
    {
        svbd_presenter_destroy_all(presenter_, pid);
    }

    void GetNextSwapTextureSetIndex(vr::SharedTextureHandle_t handles[2],
                                    uint32_t (*indices)[2]) override
    {
        const uint64_t h[2] = {handles[0], handles[1]};
        svbd_presenter_next_index(presenter_, h, *indices);
    }

    void SubmitLayer(const SubmitLayerPerEye_t (&eyes)[2]) override
    {
        const uint64_t tex[2] = {eyes[0].hTexture, eyes[1].hTexture};
        svbd_texture_bounds b[2];
        for (int i = 0; i < 2; i++) {
            b[i] = {eyes[i].bounds.uMin, eyes[i].bounds.vMin, eyes[i].bounds.uMax,
                    eyes[i].bounds.vMax};
        }
        const svb_quat q[2] = {svbd_quat_from_matrix34(&eyes[0].mHmdPose.m[0][0]),
                               svbd_quat_from_matrix34(&eyes[1].mHmdPose.m[0][0])};
        svbd_presenter_submit_layer(presenter_, tex, b, q);
    }

    void Present(vr::SharedTextureHandle_t sync) override
    {
        svbd_pose_match m;
        bool found;
        {
            std::lock_guard<std::mutex> g(mutex_);
            found = svbd_tracking_match(tracking_, svbd_presenter_frame_rotation(presenter_), &m);
        }
        const uint64_t frame = ++frames_;
        if (found) {
            matched_++;
            if (m.local_velocity) {
                matched_local_++;
            }
            if (m.nearest) {
                matched_nearest_++;
            }
            prediction_us_sum_ += static_cast<uint64_t>(m.prediction_s * 1e6f);
        }
        if (frame_shm_.block) {
            const svb_frame_state f = {frame, m.pose_id, svb_clock_now_us(),
                                       found, m.delta,   m.prediction_s};
            svb_frame_write(frame_shm_.block, &f);
        }
        // With SteamVR's prediction several frames share a pose ID, each with
        // its own delta: the mark then carries the frame index, unique per
        // frame, and FRAME_POSE maps it to the pose and delta.
        svbd_presenter_present(presenter_, sync, settings_.steamvr_prediction ? frame : m.pose_id);
        MaybeLogStats();
    }

    void PostPresent(const Throttling_t *) override
    {
        if (svbd_presenter_post_present(presenter_)) {
            vr::VRServerDriverHost()->VsyncEvent(0.0);
        }
    }

    void GetFrameTiming(vr::DriverDirectMode_FrameTiming *timing) override
    {
        timing->m_nReprojectionFlags = 0;
    }

  private:
    void PoseLoop()
    {
#ifdef _WIN32
        timeBeginPeriod(1); // 1 ms sleeps instead of 15.6 ms
#endif
        int64_t last_sent = 0;
        while (running_) {
            const int64_t now = svb_clock_now_us();
            svbd_hmd_pose p;
            {
                std::lock_guard<std::mutex> g(mutex_);
                svbd_tracking_poll(tracking_, now, &p);
                last_ = p;
            }
            // New samples go out at once; without them, a slow keep-alive
            // lets SteamVR see the tracking state change.
            if (p.fresh || now - last_sent > 100000) {
                const vr::DriverPose_t pose = make_pose(p, settings_);
                {
                    // Before SteamVR can render with it: the frame lookup needs it.
                    std::lock_guard<std::mutex> g(mutex_);
                    svbd_tracking_reported(tracking_, &p, settings_.steamvr_prediction);
                }
                vr::VRServerDriverHost()->TrackedDevicePoseUpdated(object_id_, pose,
                                                                   sizeof(vr::DriverPose_t));
                last_sent = now;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
#ifdef _WIN32
        timeEndPeriod(1);
#endif
    }

    // Driver -> bridge: what we render, and the pose of every frame (for the
    // phone's reprojection). Without it everything still works, the phone
    // just falls back to the pose of the mark's ID.
    void OpenFrameChannel()
    {
        if (svb_frame_shm_create(&frame_shm_, SVB_FRAME_SHM_NAME) != SVB_OK) {
            svbd_log("cannot create the frame channel %s: the phone will not get exact frame "
                     "poses",
                     SVB_FRAME_SHM_NAME);
            frame_shm_ = {};
            return;
        }
        // Stream pixels: the window can be another size than the stream (the
        // host then scales); the phone reads the mark in stream pixels.
        const svbd_viewport v = svbd_eye_viewport(&settings_, 0);
        const uint32_t stream_w = 2u * settings_.eye_width;
        uint32_t win_w = 0, win_h = 0;
        if (presenter_) {
            svbd_presenter_window_size(presenter_, &win_w, &win_h);
        }
        uint32_t cell = settings_.pose_mark && presenter_ ? settings_.mark_cell_px : 0u;
        if (cell && win_w && win_w != stream_w) {
            cell = (cell * stream_w + win_w / 2u) / win_w;
        }
        const uint32_t flags =
            settings_.steamvr_prediction ? uint32_t{SVB_RENDER_INFO_MARK_FRAME_INDEX} : 0u;
        const svb_render_info r = {flags, v.width, v.height, v.y, cell, settings_.fov};
        svb_frame_write_render(frame_shm_.block, &r);
    }

    void Stats(char *buf, size_t cap)
    {
        const uint64_t frames = frames_.load();
        const uint64_t matched = matched_.load();
        const uint64_t nearest = matched_nearest_.load();
        const uint64_t extrapolated = matched - nearest;
        char pres[512] = "";
        if (presenter_) {
            svbd_presenter_stats(presenter_, pres, sizeof pres);
        }
        std::snprintf(buf, cap,
                      "pose matched %llu of %llu frames (extrapolation explained %llu, velocity "
                      "read as head frame %llu; closest pose %llu), mean SteamVR prediction "
                      "%.1f ms; %s",
                      static_cast<unsigned long long>(matched),
                      static_cast<unsigned long long>(frames),
                      static_cast<unsigned long long>(extrapolated),
                      static_cast<unsigned long long>(matched_local_.load()),
                      static_cast<unsigned long long>(nearest),
                      extrapolated ? static_cast<double>(prediction_us_sum_.load()) / 1000.0 /
                                         static_cast<double>(extrapolated)
                                   : 0.0,
                      pres);
    }

    void MaybeLogStats()
    {
        const int64_t now = svb_clock_now_us();
        if (now < next_stats_us_) {
            return;
        }
        if (next_stats_us_ != 0) {
            char stats[768];
            Stats(stats, sizeof stats);
            svbd_log("stats: %s", stats);
        }
        next_stats_us_ = now + 10000000;
    }

    void Stop()
    {
        running_ = false;
        if (pose_thread_.joinable()) {
            pose_thread_.join();
        }
        if (frame_shm_.block) {
            svb_frame_shm_close(&frame_shm_);
        }
        svbd_presenter_destroy(presenter_);
        presenter_ = nullptr;
        svbd_tracking_destroy(tracking_);
        tracking_ = nullptr;
    }

    svbd_settings settings_;
    uint32_t object_id_ = vr::k_unTrackedDeviceIndexInvalid;
    svbd_tracking *tracking_ = nullptr;
    svbd_presenter *presenter_ = nullptr;
    std::mutex mutex_; // guards tracking_ and last_
    svbd_hmd_pose last_ = {};
    std::atomic<bool> running_{false};
    std::thread pose_thread_;
    std::atomic<uint64_t> frames_{0};
    std::atomic<uint64_t> matched_{0};
    std::atomic<uint64_t> matched_local_{0};
    std::atomic<uint64_t> matched_nearest_{0};
    std::atomic<uint64_t> prediction_us_sum_{0};
    int64_t next_stats_us_ = 0; // Present thread only
    svb_frame_shm frame_shm_ = {};
};

class Provider final : public vr::IServerTrackedDeviceProvider
{
  public:
    vr::EVRInitError Init(vr::IVRDriverContext *context) override
    {
        VR_INIT_SERVER_DRIVER_CONTEXT(context);
        svbd_set_log(log_to_steamvr);
        svbd_settings s;
        read_settings(s);
        hmd_ = new Hmd(s);
        if (!vr::VRServerDriverHost()->TrackedDeviceAdded(hmd_->Serial(),
                                                          vr::TrackedDeviceClass_HMD, hmd_)) {
            svbd_log("SteamVR refused the HMD");
            delete hmd_;
            hmd_ = nullptr;
            return vr::VRInitError_Driver_Failed;
        }
        return vr::VRInitError_None;
    }

    void Cleanup() override
    {
        delete hmd_;
        hmd_ = nullptr;
        svbd_set_log(nullptr);
        VR_CLEANUP_SERVER_DRIVER_CONTEXT();
    }

    const char *const *GetInterfaceVersions() override
    {
        return vr::k_InterfaceVersions;
    }
    void RunFrame() override
    {
        vr::VREvent_t ev;
        while (vr::VRServerDriverHost()->PollNextEvent(&ev, sizeof ev)) {
        }
    }
    bool ShouldBlockStandbyMode() override
    {
        return false;
    }
    void EnterStandby() override
    {
    }
    void LeaveStandby() override
    {
    }

  private:
    Hmd *hmd_ = nullptr;
};

Provider g_provider;

} // namespace

SVBD_EXPORT void *HmdDriverFactory(const char *interface_name, int *return_code)
{
    if (std::strcmp(interface_name, vr::IServerTrackedDeviceProvider_Version) == 0) {
        return &g_provider;
    }
    if (return_code) {
        *return_code = vr::VRInitError_Init_InterfaceNotFound;
    }
    return nullptr;
}
