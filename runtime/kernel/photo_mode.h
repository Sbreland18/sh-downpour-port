#pragma once
// Photo Mode (graphics.ini PhotoMode, PC Settings > Graphics; docs/phase5-rt.md "Photo Mode"):
// F9 (or a gamepad's Back + right stick click) freezes the game world and hands the camera to
// a free camera, with field of view, depth of field and HUD controls. In a title whose camera
// setup calls neither ResolveCamera nor ResolveRowView it keeps the player's view: the
// world freezes, the audio pauses, and the HUD and depth of field controls work; the free
// camera and field of view controls log that they are not hooked.
//
// Threads:
//   host main thread  RequestToggle, Steer (runtime/input/host_input.cpp)
//   guest threads     ResolveCamera, ResolveRowView or ResolveAngles (patches/, the title's camera setup),
//                     HideHud / HideWeapon (patches/post_fx.cpp)
//   GPU thread        DepthOfField (runtime/gpu/command_processor_draw.cpp)
// Everything is behind one mutex, apart from the Active flag.

#include <cstdint>

namespace Port::Photo
{
    // Host main thread: enter or leave (only if Config::photo_mode, and not in a menu; logged).
    void RequestToggle();
    // Entered: the world is frozen and the free camera is in use (or is about to be).
    bool Active();

    // One host input update while Active: the free camera's controls.
    struct Controls
    {
        float move[3] = {};     // camera-local: x right, y up, z forward; -1..1 each
        float turn[2] = {};     // degrees this update: yaw (+ right), pitch (+ up)
        float roll = 0;         // -1..1 (+: clockwise)
        float zoom = 0;         // field-of-view steps (+ narrower)
        float speed = 1;        // move speed multiplier (fast / slow keys)
        bool reset = false;     // back to the player's view
        bool toggle_hud = false;
        bool toggle_dof = false;
        float dof_strength = 0; // steps (+ stronger)
    };
    void Steer(const Controls& controls, float seconds);

    // Guest: the title's camera setup is about to build a view from eye (world position) and
    // q (the camera-to-world rotation, x y z w). main: it is the frame's main view. Returns
    // true and replaces eye and q (and scales the projection's tangents by *fov_scale) when the
    // free camera takes this view. On entering, the first main view is the starting pose.
    bool ResolveCamera(bool main, float eye[3], float q[4], float* fov_scale);

    // Guest: as ResolveCamera, for a D3D-style view matrix with row vectors (world * view; the
    // 3x3's columns are the camera's right, up and forward axes, +Y up, looking along +Z).
    // Returns true and rewrites view (and *fov_scale) when the free camera takes this view.
    bool ResolveRowView(bool main, float view[16], float* fov_scale);

    // Guest: as ResolveCamera, for a camera given as a place and angles in degrees: yaw from +Z towards +X,
    // pitch up, roll clockwise as the picture is seen turning (the camera's right side up). +Y is up.
    bool ResolveAngles(bool main, float eye[3], float angles[3], float* fov_scale);

    // Guest: the title's world units per inch (1 by default; a world in metres gives 0.0254).
    // The free camera's speed, its reach from the player and its eye match scale with it.
    void SetWorldScale(float units_per_inch);

    // Guest: the HUD (DrawInterface) and the first-person arms (DrawWeapon) are hidden.
    bool HideHud();
    bool HideWeapon();

    // GPU thread: depth of field for this frame. False when off; else the focus is at the
    // screen centre and strength is the blur at infinity, in pixels at 1080 lines.
    bool DepthOfField(float& strength);
}
