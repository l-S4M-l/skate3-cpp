#pragma once
// ==== debug camera ==== TU3's Manual Cam: a free camera the retail game still contains but never turns on
// (research/RETAIL_DEBUG_LEFTOVERS.md). The port's F2 debug camera ([dev] debug_camera, main.cpp) flies it, with the game
// frozen as in TU3's state 2 "Teleport (Game Paused)"; its B spawns the skater there.
//
// RECOVERED (sk83_tu3 partial-symbol IDB copy, dumps research/private/tu3/symbols/dbgleft/mcam1..5):
// - Entry: Hermes cMsgSetManualCamState (0xBBE60F48, field ManualCamState) -> Presentation::ReceiveManualCamStateMsg 8279E9D0:
//   stores the state at Presentation+0x74, CameraPresentation::SetManualCamMode(state != 0) 827A0260 (on: copies the current
//   camera matrix, GetMatrix 827A0C70, into mManualCam; the frame's FOV is not copied) and swaps the world streamer to the
//   camera (CreateCameraStreamerController) or back to the game. The stripped "Debug Pause Menu" (821D61F8) offered the states
//   as "On (Game Unpaused)" (821D61B4, 1) and "Teleport (Game Paused)" (821D61C8, 2). Nothing in retail posts it on a button.
// - Each presented frame GameModule::Render 826D7F34 calls CameraPresentation::Input 827A0340 with
//   allowTeleport = (Presentation+0x74 == 2); with mManualCamEnabled (+0xF50) it runs UpdateManualCam 827A0490 (below). The
//   render camera is then mManualCam (sub_82672178 returns +0xE70 while +0xF50 is set), its FOVY the frame's mFOV (+0xF30,
//   CameraFrame::CameraFrame 828E14B8 sets 60).
// - Tuning: CameraPresentation's mDebugAttribs (ctor 8279FB38..50) is Vault class debugmanager (FF1968A5C467BCF9) collection
//   D7EDBD362D7D2152 of data/db/skatercollections: layout +76 / +100 / +104 / +124 below (retail 2.0 / 0.01 / 90 / 0.05).
// - Inputs (miscboot.big data/config/input.cfg): ManualCamSpeed (id 46) = RTrigger, ManualCamZoom (45) = DPadR - DPadL,
//   ManualCamTelport (47) = B.pressed; the sticks / D-pad through InputSK8::get*Value (LStickU - LStickD, ...).
// INFERRED: the 360 presents at 30 Hz (research/CLOTH_HAIR.md), so one UpdateManualCam = 1/30 s; the port scales each step by
// the presented frame's seconds x 30. The pad stage between XInput and cInputMap is not recovered: sticks are the raw -1..1
// values (as the gesture recogniser's), triggers 0..1.
#include <array>
#include <cmath>
#include <cstdint>

namespace skate3::viewer::manual_cam {

using V3 = std::array<float, 3>;
inline V3 add(V3 a, V3 b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
inline V3 sub(V3 a, V3 b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline V3 mul(V3 a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
inline float dot(V3 a, V3 b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline V3 cross(V3 a, V3 b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
inline V3 normalize(V3 a) { const float l = std::sqrt(dot(a, a)); return l > 0.f ? mul(a, 1.f / l) : a; }

// The Vault debugmanager collection CameraPresentation reads (field keys = hash64 of names not in the retail data).
inline constexpr std::uint64_t vault_class = 0xFF1968A5C467BCF9ull, vault_collection = 0xD7EDBD362D7D2152ull;
inline constexpr std::uint64_t field_boost = 0x755C35B34DC2C398ull, field_dead_zone = 0x9ABF1F7BAB43934Bull,
                               field_turn = 0x5B12445634A6EEE3ull, field_base = 0x88448BA278A8DC76ull;
struct Tuning {
    float boost = 0.f;     // layout +76 (0x4C): x ManualCamSpeed, added to the base move (retail 2.0)
    float dead_zone = 0.f; // +100 (0x64): every stick term must exceed it (retail 0.01)
    float turn = 0.f;      // +104 (0x68): degrees, x base for the look rate (retail 90)
    float base = 0.f;      // +124 (0x7C): move per frame at full stick, and the look scale (retail 0.05)
};

// One frame's inputs, TU3 sign conventions (stick up / right positive, as XInput).
struct Pad {
    float ls_ud = 0.f, ls_lr = 0.f, rs_ud = 0.f, rs_lr = 0.f;
    float dpad_ud = 0.f; // DPadU - DPadD
    float zoom = 0.f;    // ManualCamZoom = DPadR - DPadL
    float speed = 0.f;   // ManualCamSpeed = RTrigger, 0..1
    bool teleport = false; // ManualCamTelport = B.pressed
};

// The CameraFrame part UpdateManualCam touches: the RW matrix rows (x = y cross z, screen left in RenderWare's right-handed
// frame; y up; z the view direction; w the position) and mFOV (vertical degrees).
struct Frame {
    V3 x{1.f, 0.f, 0.f}, y{0.f, 1.f, 0.f}, z{0.f, 0.f, 1.f}, w{};
    float fov_degrees = 60.f; // CameraFrame::CameraFrame 828E14B8
};

// CameraPresentation::UpdateManualCam 827A0490 over `frames` presented frames (1 = one TU3 call). Returns true when it sends
// Flow::StateMessage_TeleportToPosition(mManualCam.mMatrix, footForward 0, isOnBoard 1, isSessionMarkerTeleport 0,
// largeLoadRadius 0) (827A0984..98): B pressed while `teleport_allowed` (Presentation+0x74 == 2 and a simulation).
// IDA note: the IDB's PPC module swaps the two high bits of VMX128 vA register numbers in this function (v85 -> v53,
// v80 -> v48, v77 -> v45, v73 -> v41, v92 -> v60, v67 -> v35, v65 -> v33, v94 -> v62, v90 -> v58); read that way the
// listing is the code below. vmaddfp128 vD = vA*vB + vD, vmaddcfp128 vD = vA*vD + vB (Xenia's operand order).
inline bool step(Frame& f, const Pad& p, const Tuning& t, float frames, bool teleport_allowed) {
    const float boost = t.boost * p.speed; // f30 = layout+0x4C x Execute(46)
    // mFOV = mFOV x Execute(45) x 0.01 + mFOV (kSkaterLowBlendCullThresh 0.01, a folded constant) per frame.
    f.fov_degrees *= std::pow(1.f + p.zoom * 0.01f, frames);
    const V3 z = f.z, y = f.y;
    V3 w = f.w;
    // Left stick up / down, linear: w += z x (base x ly + ly x boost) (827A05D4..0618).
    if (std::fabs(p.ls_ud) > t.dead_zone) w = add(w, mul(z, (t.base * p.ls_ud + p.ls_ud * boost) * frames));
    // Left stick left / right, cubed: w += (z cross y) x (base x c + c x boost) (827A0620..0684); z cross y = -x = screen right.
    const float lr = p.ls_lr * p.ls_lr * p.ls_lr;
    if (std::fabs(lr) > t.dead_zone) w = add(w, mul(cross(z, y), (t.base * lr + lr * boost) * frames));
    f.w = w;
    f.x = cross(y, z); // 827A0688..06B0
    const float rate = t.turn * 0.017453292f; // layout+0x68 x kInclineAngle (0.0174533, folded): radians
    // Right stick up / down, (-ry)^3: about the camera's x (x kept): y' = y cos + z sin, z' = z cos - y sin (827A06B4..0784).
    const float pitch = -p.rs_ud * p.rs_ud * p.rs_ud;
    if (std::fabs(pitch) > t.dead_zone) {
        const float a = t.base * pitch * rate * frames, s = std::sin(a), c = std::cos(a);
        const V3 ny = add(mul(f.y, c), mul(f.z, s)), nz = sub(mul(f.z, c), mul(f.y, s));
        f.y = ny;
        f.z = nz;
    }
    // Right stick left / right, (-rx)^3: x, y and z about world +Y: v' = (v.x cos + v.z sin, v.y, -v.x sin + v.z cos)
    // (827A078C..08C0: rows (cos, 0, -sin) and (sin, 0, cos) from gIVector / gKVector).
    const float yaw = -p.rs_lr * p.rs_lr * p.rs_lr;
    if (std::fabs(yaw) > t.dead_zone) {
        const float b = t.base * yaw * rate * frames, s = std::sin(b), c = std::cos(b);
        for (V3* v : {&f.x, &f.y, &f.z}) *v = {(*v)[0] * c + (*v)[2] * s, (*v)[1], -(*v)[0] * s + (*v)[2] * c};
    }
    // D-pad up / down: w.y += DPadUD x (boost + 0.025) (kMapZoomSpeed 0.025, folded; vrlimi128 element 1 only, 827A08C8..0924).
    f.w[1] += p.dpad_ud * (boost + 0.025f) * frames;
    return teleport_allowed && p.teleport;
}

// The port's camera -> the RW frame SetManualCamMode copies (x = y cross z; FreeFlyCamera's right() is forward cross up =
// -x). `forward` / `up` are the view's (up already orthogonal to forward and rolled).
inline Frame from_view(V3 position, V3 forward, V3 up, float fov_degrees) {
    Frame f;
    f.z = normalize(forward);
    f.y = normalize(sub(up, mul(f.z, dot(up, f.z))));
    f.x = cross(f.y, f.z);
    f.w = position;
    f.fov_degrees = fov_degrees;
    return f;
}

// The frame as yaw / pitch / roll for a camera whose forward is (sin yaw cos pitch, sin pitch, cos yaw cos pitch) and whose up
// is world +Y turned by `roll` about the forward axis (render::FreeFlyCamera). TU3's look can go over the top (pitch past 90
// degrees): that comes out as roll pi with the yaw turned round.
struct Angles { float yaw = 0.f, pitch = 0.f, roll = 0.f; };
inline Angles angles(const Frame& f) {
    const V3 fw = normalize(f.z);
    Angles a;
    a.yaw = std::atan2(fw[0], fw[2]);
    a.pitch = std::asin(std::fmax(-1.f, std::fmin(1.f, fw[1])));
    const V3 world_up{0.f, 1.f, 0.f};
    const V3 u0v = sub(world_up, mul(fw, dot(world_up, fw)));
    if (dot(u0v, u0v) < 1e-10f) return a; // looking straight up / down: no roll reference
    const V3 u0 = normalize(u0v);
    const V3 up = normalize(f.y);
    a.roll = std::atan2(dot(fw, cross(u0, up)), dot(u0, up));
    return a;
}

} // namespace skate3::viewer::manual_cam
