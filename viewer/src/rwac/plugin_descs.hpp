// RWAC plug-ins' sPlugInDescRunTime data (type, FourCC, attribute defaults as dumped from the debug
// executable). C++ port of skate2-audio `rwac/plugins/mod.rs` (GPL-3.0, see rwac_base.hpp).
#pragma once

#include "rwac_base.hpp"

namespace skate3::viewer::audio::rwac::descs {

constexpr std::uint32_t fourcc(const char (&c)[5]) {
    return (std::uint32_t(std::uint8_t(c[0])) << 24) | (std::uint32_t(std::uint8_t(c[1])) << 16) |
           (std::uint32_t(std::uint8_t(c[2])) << 8) | std::uint32_t(std::uint8_t(c[3]));
}

inline const PlugInDesc SND_PLAYER1{"SndPlayer1", fourcc("SnP1"), 0, {0.0, 0.0, 0.0}};
// sPlugInDescRunTime 0x8300f740: a generator with one attribute, the time played.
inline const PlugInDesc PACKET_PLAYER{"PacketPlayer", fourcc("PPl0"), 0, {0.0}};
inline const PlugInDesc RECHANNEL{"Rechannel", fourcc("Rch0"), 1, {}};
inline const PlugInDesc RESAMPLE{"Resample", fourcc("Rsp0"), 2, {1.0}};
inline const PlugInDesc GAIN{"Gain", fourcc("Gai0"), 4, {1.0}};
inline const PlugInDesc PAN2D1{"Pan2D1", fourcc("Pn21"), 4, {0.0, 1.0, 1.0, 0.0, 1.0, 1.0, 0.0, 45.0, 135.0}};
inline const PlugInDesc SEND{"Send", fourcc("Sen0"), 4, {1.0}};
inline const PlugInDesc SUB_MIX{"SubMix", fourcc("Sub0"), 4, {}};
inline const PlugInDesc ROUTE{"Route", fourcc("Rou0"), 4, {}};
inline const PlugInDesc SAMPLE_CAPTURE{"SampleCapture", fourcc("Scp0"), 4, {0.0}};
inline const PlugInDesc DAC{"Dac", fourcc("Dac0"), 4, {3.0, 48000.0, 0.0}};
inline const PlugInDesc HIGH_PASS_IIR2{"HighPassIir2", fourcc("HI20"), 4, {0.0}};
inline const PlugInDesc LOW_PASS_IIR2{"LowPassIir2", fourcc("LI20"), 4, {96000.0}};
inline const PlugInDesc HIGH_SHELF_IIR2{"HighShelfIir2", fourcc("HS20"), 4, {96000.0, 1.0}};
inline const PlugInDesc PEAKING_IIR2{"PeakingIir2", fourcc("PI20"), 4, {96000.0, 1.0, 3.0}};
inline const PlugInDesc DISTORTION_CLIP{"DistortionClip", fourcc("DCl0"), 4, {100.0}};
// One constructor parameter (default 1.0) ahead of the attribute.
inline const PlugInDesc FREQUENCY_SHIFT_SSB{"FrequencyShiftSsb", fourcc("FSS0"), 4, {0.0}};
// The attribute is an output (the current gain); event 0 starts a fade.
inline const PlugInDesc GAIN_FADER{"GainFader", fourcc("GaF0"), 4, {1.0}};
// One constructor parameter (the longest delay, default 0.0) ahead of the delay and feedback.
inline const PlugInDesc DELAY{"Delay", fourcc("Del0"), 4, {0.0, 0.0}};
// One constructor parameter (the space size the lines hold, default 2.0) ahead of the time, size and
// brightness.
inline const PlugInDesc REVERB_MODEL1{"ReverbModel1", fourcc("RM10"), 4, {0.0, 15.0, 1.0}};

} // namespace skate3::viewer::audio::rwac::descs
