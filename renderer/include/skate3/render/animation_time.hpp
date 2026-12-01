#pragma once
// g_fAnimationTime (TU3 device parameter 0xE5A76988, XBox2GraphicsMan + 0x443D0): the time the UV scroll of scrollincandescent
// materials (scrollincandescent_defaultVS) and the water programs read. research/UV_SCROLL_TICKER.md.
#include <bit>
#include <cstdint>

namespace skate3::render {

// The presentation clock's frame word as WorldPresentation keeps it (lwz + std + fcfid + frsp: the 32-bit word through a double).
inline float presentation_frame_float(std::uint32_t frame) { return static_cast<float>(static_cast<double>(frame)); }

// RECOVERED, Sk8::WorldPresentation::Update 0x82791628 (0x827916E4..0x82791754), outside an NIS: the step dT added to
// g_fAnimationTime.x (and handed to cPCAWaterAnimationData::Update) for the clock pair (frame, fraction) after the previous pair.
//   d = float(frame) - mPrevFrame                 fsubs
//   d >= 15.0 (0x820BD16C) or d <= -15.0 (0x822F9480): dT = 0.0 (0x82165A10); an unordered compare takes those branches too
//   dT = |((fraction - mPrevDelta) + d) * 0.016666668 (0x820849C8)|   fsubs, fadds, fmuls, fsel
inline float world_presentation_step(float frame, float fraction, float previous_frame, float previous_fraction) {
    const float d = frame - previous_frame;
    if (!(d < 15.f) || !(d > -15.f)) return 0.f;
    const float f = fraction - previous_fraction;
    const float sum = f + d;
    const float s = sum * std::bit_cast<float>(0x3C888889u); // 0.016666668
    return s >= 0.f ? s : -s;
}

} // namespace skate3::render
