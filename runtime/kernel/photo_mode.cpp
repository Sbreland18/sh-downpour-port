#include "photo_mode.h"
#include "game_pause.h"
#include "kernel_video.h"
#include "log.h"
#include "port_config.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

namespace
{
    constexpr float kPi = 3.14159265358979f;
    constexpr float kDegrees = kPi / 180.0f;
    constexpr float kSpeed = 160.0f;        // world units (about an inch) a second
    constexpr float kRollSpeed = 45.0f;     // degrees a second
    constexpr float kZoomStep = 1.06f;      // field-of-view tangent per step
    constexpr float kMinFovScale = 0.1f, kMaxFovScale = 2.0f;
    constexpr float kMatch = 0.5f;          // world units: a view at the frozen player's eye
    constexpr float kMaxDistance = 3000.0f; // the free camera stays this close to the player
    constexpr float kDofDefault = 12.0f, kDofMax = 40.0f;

    enum class State { Off, Entering, On };

    std::mutex g_mutex;
    std::atomic<bool> g_active{false};
    State g_state = State::Off;
    // A title hooks the free camera by calling ResolveCamera from its camera setup (every
    // frame, Photo Mode or not). Without one Photo Mode still freezes the world, pauses the
    // audio and hides the HUD or adds depth of field, with the player's view: the free camera
    // and field of view say so in the log instead.
    std::atomic<bool> g_camera_hooked{false};
    bool g_fixed_view = false;   // this Photo Mode has no free camera (no hook)
    bool g_fixed_logged = false; // the controls' "not hooked" line, once a Photo Mode
    float g_player_eye[3] = {}; // the frozen player view the free camera started from
    float g_player_q[4] = {0, 0, 0, 1};
    float g_eye[3] = {};
    float g_frame_eye[3] = {}; // the title's own eye for this frame's main view
    std::atomic<float> g_world_scale{1.0f}; // the title's world units per inch (SetWorldScale)
    float g_yaw = 0, g_pitch = 0, g_roll = 0; // radians
    float g_start_yaw = 0, g_start_pitch = 0, g_start_roll = 0;
    float g_fov_scale = 1;
    bool g_hide_hud = true, g_dof = false;
    float g_dof_strength = kDofDefault;

    void Cross(const float a[3], const float b[3], float out[3])
    {
        out[0] = a[1] * b[2] - a[2] * b[1];
        out[1] = a[2] * b[0] - a[0] * b[2];
        out[2] = a[0] * b[1] - a[1] * b[0];
    }

    // The camera's axes in world space for yaw / pitch / roll (+Y up; the title's camera looks
    // along its local +Z with +X right and +Y up).
    void Axes(float yaw, float pitch, float roll, float right[3], float up[3], float forward[3])
    {
        forward[0] = std::sin(yaw) * std::cos(pitch);
        forward[1] = std::sin(pitch);
        forward[2] = std::cos(yaw) * std::cos(pitch);
        const float r0[3] = {std::cos(yaw), 0.0f, -std::sin(yaw)};
        float u0[3];
        Cross(forward, r0, u0);
        const float c = std::cos(roll), s = std::sin(roll);
        for (int i = 0; i < 3; i++)
        {
            right[i] = c * r0[i] + s * u0[i];
            up[i] = c * u0[i] - s * r0[i];
        }
    }

    // Rotation (columns: local x, y, z in world space) to a quaternion x y z w, the inverse of
    // the title's quaternion-to-matrix (sub_8219EE50: standard, R = [1-2(yy+zz), 2(xy-wz), ...]).
    void ToQuaternion(const float right[3], const float up[3], const float forward[3], float q[4])
    {
        const float m00 = right[0], m10 = right[1], m20 = right[2];
        const float m01 = up[0], m11 = up[1], m21 = up[2];
        const float m02 = forward[0], m12 = forward[1], m22 = forward[2];
        const float trace = m00 + m11 + m22;
        if (trace > 0)
        {
            const float s = std::sqrt(trace + 1.0f) * 2.0f;
            q[3] = 0.25f * s, q[0] = (m21 - m12) / s, q[1] = (m02 - m20) / s, q[2] = (m10 - m01) / s;
        }
        else if (m00 > m11 && m00 > m22)
        {
            const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
            q[3] = (m21 - m12) / s, q[0] = 0.25f * s, q[1] = (m01 + m10) / s, q[2] = (m02 + m20) / s;
        }
        else if (m11 > m22)
        {
            const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
            q[3] = (m02 - m20) / s, q[0] = (m01 + m10) / s, q[1] = 0.25f * s, q[2] = (m12 + m21) / s;
        }
        else
        {
            const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
            q[3] = (m10 - m01) / s, q[0] = (m02 + m20) / s, q[1] = (m12 + m21) / s, q[2] = 0.25f * s;
        }
    }

    // The title's quaternion to the camera's axes (its sub_8219EE50, columns).
    void FromQuaternion(const float q[4], float right[3], float up[3], float forward[3])
    {
        const float x = q[0], y = q[1], z = q[2], w = q[3];
        const float n = x * x + y * y + z * z + w * w;
        const float s = n > 0 ? 2.0f / n : 0.0f;
        const float xx = x * x * s, yy = y * y * s, zz = z * z * s;
        const float xy = x * y * s, xz = x * z * s, yz = y * z * s;
        const float wx = w * x * s, wy = w * y * s, wz = w * z * s;
        right[0] = 1 - (yy + zz), right[1] = xy + wz, right[2] = xz - wy;
        up[0] = xy - wz, up[1] = 1 - (xx + zz), up[2] = yz + wx;
        forward[0] = xz + wy, forward[1] = yz - wx, forward[2] = 1 - (xx + yy);
    }

    float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

    // Entering, from the player's view (g_mutex held).
    void Start(const float eye[3], const float q[4])
    {
        float right[3], up[3], forward[3];
        FromQuaternion(q, right, up, forward);
        g_yaw = std::atan2(forward[0], forward[2]);
        g_pitch = std::asin(std::clamp(forward[1], -1.0f, 1.0f));
        float r0[3], u0[3], f0[3];
        Axes(g_yaw, g_pitch, 0.0f, r0, u0, f0);
        g_roll = std::atan2(Dot(right, u0), Dot(right, r0));
        // Round trip: the free camera's first view must be the player's (logged).
        float r1[3], u1[3], f1[3], q1[4];
        Axes(g_yaw, g_pitch, g_roll, r1, u1, f1);
        ToQuaternion(r1, u1, f1, q1);
        const float same = std::fabs(q1[0] * q[0] + q1[1] * q[1] + q1[2] * q[2] + q1[3] * q[3]) /
                           std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        for (int i = 0; i < 3; i++)
            g_player_eye[i] = g_eye[i] = eye[i];
        for (int i = 0; i < 4; i++)
            g_player_q[i] = q[i];
        g_start_yaw = g_yaw, g_start_pitch = g_pitch, g_start_roll = g_roll;
        g_fov_scale = 1;
        LOG_PATCH(INFO, "Photo Mode: free camera from the player's view, eye (%.1f, %.1f, %.1f), yaw %.1f, pitch %.1f, roll %.1f "
                        "degrees (rebuilt rotation matches to %.6f)",
                  eye[0], eye[1], eye[2], g_yaw / kDegrees, g_pitch / kDegrees, g_roll / kDegrees, same);
    }
}

namespace Port::Photo
{
    void RequestToggle()
    {
        std::lock_guard lock(g_mutex);
        if (g_state == State::Off)
        {
            // In a level only: the scene camera (patches/scene_camera.cpp) was seen in one of
            // the last frames (menus and loading screens draw no scene).
            Video::SceneCamera camera;
            const uint64_t frame = Video::SwapsIssued();
            if (!Video::GetSceneCamera(frame, camera) && !Video::GetSceneCamera(frame + 1, camera))
            {
                LOG_PATCH(INFO, "Photo Mode: not in a level (no scene camera)");
                return;
            }
            if (!Config::Get().photo_mode)
            {
                LOG_PATCH(INFO, "Photo Mode: off in graphics.ini (PhotoMode)");
                return;
            }
            if (MenuActive())
            {
                LOG_PATCH(INFO, "Photo Mode: not in a menu");
                return;
            }
            g_fixed_view = !g_camera_hooked.load(std::memory_order_relaxed);
            g_fixed_logged = false;
            g_state = g_fixed_view ? State::On : State::Entering;
            g_active = true;
            Kernel::SetClocksStopped(true);
            if (g_fixed_view)
                LOG_PATCH(INFO, "Photo Mode: on (world frozen, audio paused); this game's camera is not hooked yet, so the view "
                                "stays the player's (no free camera or field of view; HUD and depth of field work)");
            else
                LOG_PATCH(INFO, "Photo Mode: on (world frozen)");
        }
        else
        {
            g_state = State::Off;
            g_active = false;
            Kernel::SetClocksStopped(false);
            LOG_PATCH(INFO, "Photo Mode: off");
        }
    }

    bool Active()
    {
        return g_active.load(std::memory_order_relaxed);
    }

    void Steer(const Controls& c, float seconds)
    {
        std::lock_guard lock(g_mutex);
        if (g_state != State::On)
            return;
        if (g_fixed_view)
        {
            if (!g_fixed_logged && (c.move[0] != 0 || c.move[1] != 0 || c.move[2] != 0 || c.turn[0] != 0 || c.turn[1] != 0 ||
                                    c.roll != 0 || c.zoom != 0))
            {
                g_fixed_logged = true;
                LOG_PATCH(INFO, "Photo Mode: the free camera and field of view are not hooked in this game yet; the view stays the player's");
            }
        }
        else if (c.reset)
        {
            for (int i = 0; i < 3; i++)
                g_eye[i] = g_player_eye[i];
            g_yaw = g_start_yaw, g_pitch = g_start_pitch, g_roll = g_start_roll;
            g_fov_scale = 1;
        }
        if (!g_fixed_view)
        {
            // Turning slows down as the view narrows.
            const float zoom = std::min(1.0f, g_fov_scale);
            g_yaw += c.turn[0] * kDegrees * zoom;
            g_pitch = std::clamp(g_pitch + c.turn[1] * kDegrees * zoom, -89.0f * kDegrees, 89.0f * kDegrees);
            g_roll += c.roll * kRollSpeed * kDegrees * seconds;
            if (c.zoom != 0)
                g_fov_scale = std::clamp(g_fov_scale * std::pow(kZoomStep, -c.zoom), kMinFovScale, kMaxFovScale);
            float right[3], up[3], forward[3];
            Axes(g_yaw, g_pitch, g_roll, right, up, forward);
            const float scale = g_world_scale.load(std::memory_order_relaxed);
            const float step = kSpeed * scale * c.speed * seconds;
            float offset = 0;
            for (int i = 0; i < 3; i++)
            {
                g_eye[i] += (right[i] * c.move[0] + up[i] * c.move[1] + forward[i] * c.move[2]) * step;
                offset += (g_eye[i] - g_player_eye[i]) * (g_eye[i] - g_player_eye[i]);
            }
            // Kept near the player: the world is only streamed (and simulated) around them.
            const float max_distance = kMaxDistance * scale;
            if (offset > max_distance * max_distance)
            {
                const float k = max_distance / std::sqrt(offset);
                for (int i = 0; i < 3; i++)
                    g_eye[i] = g_player_eye[i] + (g_eye[i] - g_player_eye[i]) * k;
            }
        }
        if (c.toggle_hud)
        {
            g_hide_hud = !g_hide_hud;
            LOG_PATCH(INFO, "Photo Mode: HUD %s", g_hide_hud ? "hidden" : "shown");
        }
        if (c.toggle_dof)
        {
            g_dof = !g_dof;
            LOG_PATCH(INFO, "Photo Mode: depth of field %s", g_dof ? "on" : "off");
        }
        if (c.dof_strength != 0)
            g_dof_strength = std::clamp(g_dof_strength * std::pow(1.15f, c.dof_strength), 1.0f, kDofMax);
    }

    bool ResolveCamera(bool main, float eye[3], float q[4], float* fov_scale)
    {
        g_camera_hooked.store(true, std::memory_order_relaxed);
        if (!Active())
            return false;
        std::lock_guard lock(g_mutex);
        if (g_state == State::Entering)
        {
            if (!main)
                return false;
            Start(eye, q);
            for (int i = 0; i < 3; i++)
                g_frame_eye[i] = eye[i];
            g_state = State::On;
        }
        if (g_state != State::On)
            return false;
        // The frame's main view is always the free camera's (a title may still move its own
        // camera a little while frozen); the passes that share its eye follow it.
        if (main)
            for (int i = 0; i < 3; i++)
                g_frame_eye[i] = eye[i];
        else
        {
            float d = 0;
            for (int i = 0; i < 3; i++)
                d = std::max(d, std::fabs(eye[i] - g_frame_eye[i]));
            if (d > kMatch * g_world_scale.load(std::memory_order_relaxed))
                return false;
        }
        float right[3], up[3], forward[3];
        Axes(g_yaw, g_pitch, g_roll, right, up, forward);
        ToQuaternion(right, up, forward, q);
        for (int i = 0; i < 3; i++)
            eye[i] = g_eye[i];
        *fov_scale = g_fov_scale;
        return true;
    }

    void SetWorldScale(float units_per_inch)
    {
        if (units_per_inch > 0.0f)
            g_world_scale.store(units_per_inch, std::memory_order_relaxed);
    }

    bool ResolveRowView(bool main, float view[16], float* fov_scale)
    {
        g_camera_hooked.store(true, std::memory_order_relaxed);
        if (!Active())
            return false;
        float right[3], up[3], forward[3], eye[3], q[4];
        for (int k = 0; k < 3; k++)
        {
            right[k] = view[k * 4 + 0];
            up[k] = view[k * 4 + 1];
            forward[k] = view[k * 4 + 2];
        }
        // eye * R + t = 0: eye = -t * R^T.
        for (int j = 0; j < 3; j++)
            eye[j] = -(view[12] * view[j * 4 + 0] + view[13] * view[j * 4 + 1] + view[14] * view[j * 4 + 2]);
        ToQuaternion(right, up, forward, q);
        if (!ResolveCamera(main, eye, q, fov_scale))
            return false;
        FromQuaternion(q, right, up, forward);
        const float* axes[3] = {right, up, forward};
        for (int c = 0; c < 3; c++)
        {
            for (int k = 0; k < 3; k++)
                view[k * 4 + c] = axes[c][k];
            view[12 + c] = -(eye[0] * axes[c][0] + eye[1] * axes[c][1] + eye[2] * axes[c][2]);
        }
        view[3] = view[7] = view[11] = 0.0f;
        view[15] = 1.0f;
        return true;
    }

    bool ResolveAngles(bool main, float eye[3], float angles[3], float* fov_scale)
    {
        g_camera_hooked.store(true, std::memory_order_relaxed);
        if (!Active())
            return false;
        float right[3], up[3], forward[3], q[4];
        Axes(angles[0] * kDegrees, angles[1] * kDegrees, angles[2] * kDegrees, right, up, forward);
        ToQuaternion(right, up, forward, q);
        if (!ResolveCamera(main, eye, q, fov_scale))
            return false;
        std::lock_guard lock(g_mutex);
        angles[0] = g_yaw / kDegrees, angles[1] = g_pitch / kDegrees, angles[2] = g_roll / kDegrees;
        return true;
    }

    bool HideHud()
    {
        if (!Active())
            return false;
        std::lock_guard lock(g_mutex);
        return g_hide_hud;
    }

    bool HideWeapon()
    {
        return Active();
    }

    bool DepthOfField(float& strength)
    {
        if (!Active())
            return false;
        std::lock_guard lock(g_mutex);
        strength = g_dof_strength;
        return g_state == State::On && g_dof;
    }
}
