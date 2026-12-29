#pragma once
// ==== session marker ==== Place a marker and return to it (TU3 Sk8::PlayerUI::UpdateSessionMarker 82898FC8 with
// Sk8::SessionMarker 8289B6D8 SetSessionMarker / 8289B7E8 VerifyPosition, cTeleportManager 82864510).
//
// RECOVERED: the inputs (input.cfg in miscboot.big: SessionMarkerSet = LBumper.held && DPadD.pressed, cInput 42;
// SessionMarkerUse = LBumper.held && DPadU.held, cInput 43); setting stores the actor transform, its foot-forward and
// on-board byte; using needs the marker more than 0.5 m away and the button held for 0.2 s up to 100 m, then
// d x 0.000888889 + 0.111111 s up to 1000 m, 1 s beyond; one teleport per hold (re-armed on release); the hold progress
// (held / required, 0..1) goes out every tick as cMsgTeleport (0xFAF37902, the visual director's static) and as 1.0 for
// 3 ticks after the teleport; the teleport is Flow::StateMessage_TeleportToPosition(transform, footForward, isOnBoard,
// isSessionMarkerTeleport). Sounds: placed 0xB91C828F, refused 0xB602918C, teleport 0xD28F7F21 (GlobalFEPlaySound).
// A challenge's rules and the sounds are main.cpp's (research/CAREER_STORY.md section 64). HOST: the rest of 8289B358 always passes (the
// no-skate zones outside Free Skate, not in the air). marker_step evaluates IsSafeToUseSessionMarker 828977A8 (not 702, no State69, not State59 with
// the bail's auto reset armed), stores 82591E30 / the stance / isOnBoard and returns through Actor::Teleport -> Teleporting
// 702 (research/SESSION_MARKER.md). The progress is cMsgTeleportEffectAmount (the name of kind 0xFAF37902).
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace skate3::viewer::marker {

// The deck transform: native affine columns X, Y, Z, translation (as the respawn's deck matrices).
using Mark = std::array<std::array<float, 4>, 4>;

class SessionMarker {
public:
    enum class Event { none, placed, refused, teleport };
    struct Result {
        Event event = Event::none;
        float progress = 0.f; // cMsgTeleport value this tick (0 when none was sent)
    };
    // One 60 Hz tick. `set` / `use` are the cInput states 42 / 43; `here` the actor now; `safe` IsSafeToUseSessionMarker.
    Result tick(bool set, bool use, const Mark& here, bool safe, bool can_place = true) {
        Result r;
        if (set) {
            if (can_place) { mark_ = here; r.event = Event::placed; }
            else r.event = Event::refused;
        }
        if (use) {
            if (!used_) {
                if (mark_) {
                    hold_ += 1.f / 60.f;
                    const float dx = (*mark_)[3][0] - here[3][0], dy = (*mark_)[3][1] - here[3][1], dz = (*mark_)[3][2] - here[3][2];
                    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                    if (d > 0.5f) {
                        const float required = d > 100.f ? (d < 1000.f ? d * 0.0008888889f + 0.11111111f : 1.f) : 0.2f;
                        if (safe && hold_ > required) { used_ = true; after_ = 3; r.event = Event::teleport; }
                        r.progress = std::clamp(hold_ / required, 0.f, 1.f);
                    }
                }
            }
        } else {
            used_ = false;
            hold_ = 0.f;
        }
        if (after_ > 0) { r.progress = 1.f; --after_; }
        return r;
    }
    const std::optional<Mark>& mark() const { return mark_; }
    void clear() { mark_.reset(); } // cMsgClearSessionMarker (SessionMarker.ClearSessionMarker 0x82D4E400)

private:
    std::optional<Mark> mark_;
    float hold_ = 0.f;
    bool used_ = false;
    int after_ = 0;
};

} // namespace skate3::viewer::marker
