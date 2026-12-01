// ==== debug leftovers ==== Units for manual_cam.hpp (TU3's Manual Cam, CameraPresentation::UpdateManualCam 827A0490) with the
// retail Vault tuning (debugmanager D7EDBD362D7D2152: boost 2.0, dead zone 0.01, turn 90, base 0.05).
#include "manual_cam.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace mc = skate3::viewer::manual_cam;
namespace {
unsigned checks{};
void require(bool b, const std::string& message) { ++checks; if (!b) throw std::runtime_error(message); }
bool near(float a, float b, float e = 1e-5f) { return std::fabs(a - b) <= e; }
bool near(mc::V3 a, mc::V3 b, float e = 1e-5f) { return near(a[0], b[0], e) && near(a[1], b[1], e) && near(a[2], b[2], e); }
const mc::Tuning retail{2.f, 0.01f, 90.f, 0.05f};
mc::Frame start() { mc::Frame f; f.w = {10.f, 2.f, -5.f}; return f; } // looking down +Z, up +Y, x = +X (screen left)
}

int main() {
    try {
        // Left stick up, one TU3 frame: base 0.05 m along the view; RT full adds boost 2.0 x 1.
        auto f = start();
        mc::Pad p; p.ls_ud = 1.f;
        mc::step(f, p, retail, 1.f, false);
        require(near(f.w, {10.f, 2.f, -4.95f}), "LS up moves 0.05 along z");
        f = start(); p.speed = 1.f;
        mc::step(f, p, retail, 1.f, false);
        require(near(f.w, {10.f, 2.f, -5.f + 2.05f}), "RT full: 0.05 + 2.0");
        // Left stick right (cubed): along z cross y = -x, the screen's right.
        f = start(); p = {}; p.ls_lr = 1.f;
        mc::step(f, p, retail, 1.f, false);
        require(near(f.w, {9.95f, 2.f, -5.f}), "LS right moves to -x (screen right)");
        // Dead zone 0.01 on |ly| (linear) and on |lx^3|: 0.2^3 = 0.008 is inside, 0.005 up is inside.
        f = start(); p = {}; p.ls_lr = 0.2f; p.ls_ud = 0.005f;
        mc::step(f, p, retail, 1.f, false);
        require(near(f.w, {10.f, 2.f, -5.f}), "dead zones");
        // Right stick up: (-ry)^3 x 0.05 x 90 deg = -4.5 deg about x; z' = z cos - y sin tilts the view up.
        f = start(); p = {}; p.rs_ud = 1.f;
        mc::step(f, p, retail, 1.f, false);
        const float a = 0.05f * 90.f * 0.017453292f;
        require(near(f.z, {0.f, std::sin(a), std::cos(a)}) && near(f.y, {0.f, std::cos(a), -std::sin(a)}) && near(f.x, {1.f, 0.f, 0.f}), "RS up looks up");
        // Right stick right: about world +Y by -4.5 deg; the view turns toward -x (screen right).
        f = start(); p = {}; p.rs_lr = 1.f;
        mc::step(f, p, retail, 1.f, false);
        require(near(f.z, {-std::sin(a), 0.f, std::cos(a)}) && near(f.x, {std::cos(a), 0.f, std::sin(a)}) && near(f.y, {0.f, 1.f, 0.f}), "RS right turns right");
        // D-pad up: w.y + (boost + 0.025); with RT full 2.025.
        f = start(); p = {}; p.dpad_ud = 1.f;
        mc::step(f, p, retail, 1.f, false);
        require(near(f.w[1], 2.025f), "D-pad up 0.025");
        f = start(); p.speed = 1.f;
        mc::step(f, p, retail, 1.f, false);
        require(near(f.w[1], 4.025f), "D-pad up with RT 2.025");
        // ManualCamZoom = DPadR - DPadL: FOV x 1.01 a frame (from CameraFrame's 60).
        f = start(); p = {}; p.zoom = 1.f;
        mc::step(f, p, retail, 1.f, false);
        require(near(f.fov_degrees, 60.6f), "zoom out 1%");
        p.zoom = -1.f;
        mc::step(f, p, retail, 1.f, false);
        require(near(f.fov_degrees, 60.6f * 0.99f, 1e-4f), "zoom in 1%");
        // Two half frames (60 fps) move as far as one 30 Hz frame.
        f = start(); p = {}; p.ls_ud = 0.5f; p.speed = 0.25f;
        auto g = f;
        mc::step(f, p, retail, 1.f, false);
        mc::step(g, p, retail, .5f, false); mc::step(g, p, retail, .5f, false);
        require(near(f.w, g.w), "frame scaling (translation)");
        // B teleports only while allowed (state 2 with a simulation).
        f = start(); p = {}; p.teleport = true;
        require(!mc::step(f, p, retail, 1.f, false) && mc::step(f, p, retail, 1.f, true), "teleport gate");
        // An all-zero tuning (the camera collection's parent) leaves only the D-pad's 0.025.
        f = start(); p = {}; p.ls_ud = 1.f; p.rs_lr = 1.f; p.dpad_ud = 1.f; p.speed = 1.f;
        mc::step(f, p, mc::Tuning{}, 1.f, false);
        require(near(f.w, {10.f, 2.025f, -5.f}) && near(f.z, {0.f, 0.f, 1.f}), "zero tuning");
        // from_view / angles round trip, including roll; and over the top (pitch past 90 deg) comes back as roll pi.
        {
            const float yaw = 0.7f, pitch = 0.3f;
            const mc::V3 fw{std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
            auto v = mc::from_view({1.f, 2.f, 3.f}, fw, {0.f, 1.f, 0.f}, 55.f);
            require(near(mc::cross(v.y, v.z), v.x) && near(mc::dot(v.x, mc::normalize(mc::cross(fw, {0.f, 1.f, 0.f}))), -1.f), "x = y cross z = -right");
            auto an = mc::angles(v);
            require(near(an.yaw, yaw) && near(an.pitch, pitch) && near(an.roll, 0.f), "angles round trip");
            p = {}; p.rs_ud = 1.f;
            for (int i = 0; i < 30; ++i) mc::step(v, p, retail, 1.f, false); // 30 x 4.5 deg = 135 deg up from 0.3 rad
            an = mc::angles(v);
            require(near(std::fabs(an.roll), 3.14159265f, 1e-3f), "over the top = roll pi");
        }
        std::cout << "manual_cam_tests: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "manual_cam_tests FAILED: " << e.what() << '\n';
        return 1;
    }
}
