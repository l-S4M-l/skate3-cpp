#pragma once

// Offline CASC cache of the owned CAS joint tracks, not gameplay hand selectors.
#include "skate3/anim/pose_math.hpp"
#include "skate3/io/long_path.hpp"
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace skate3::viewer::host {
struct CasAnimation {
    std::uint32_t bones{}, frames{};
    float fps{};
    std::vector<std::int32_t> parents;
    std::vector<std::string> names;
    std::vector<anim::Sqt> bind, samples;

    static CasAnimation read(const std::filesystem::path& path) {
        skate3::io::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in) throw std::runtime_error("Cannot open CAS clip: " + path.string());
        const auto bytes = in.tellg(); in.seekg(0);
        auto read = [&](auto& value) {
            if (!in.read(reinterpret_cast<char*>(&value), sizeof value))
                throw std::runtime_error("Truncated CAS clip: " + path.string());
        };
        char magic[4]{};
        in.read(magic, 4);
        std::uint32_t version{}; CasAnimation clip;
        read(version); read(clip.bones); read(clip.frames); read(clip.fps);
        if (std::string_view(magic, 4) != "CASC" || (version != 1 && version != 2) ||
            clip.bones == 0 || clip.bones > 256 || clip.frames == 0 ||
            !std::isfinite(clip.fps) || clip.fps <= 0.f)
            throw std::runtime_error("Invalid CAS clip header: " + path.string());
        const std::uint64_t sqts = std::uint64_t(clip.bones) * (std::uint64_t(clip.frames) + 1);
        if (sqts * 40 > static_cast<std::uint64_t>(bytes))
            throw std::runtime_error("CAS clip counts exceed file size: " + path.string());
        if (version == 2) {
            for (std::uint32_t b = 0; b < clip.bones; ++b) {
                std::int32_t parent{}; std::uint16_t length{}; read(parent); read(length);
                if (parent < -1 || parent >= static_cast<std::int32_t>(b) || length == 0 || length > 128)
                    throw std::runtime_error("Invalid CAS hierarchy: " + path.string());
                std::string name(length, '\0');
                if (!in.read(name.data(), length)) throw std::runtime_error("Truncated CAS bone name");
                for (const auto& previous : clip.names) if (previous == name)
                    throw std::runtime_error("Duplicate CAS bone name");
                clip.parents.push_back(parent); clip.names.push_back(std::move(name));
            }
        }
        auto sqt = [&] {
            float v[10]{};
            for (auto& f : v) { read(f); if (!std::isfinite(f)) throw std::runtime_error("Nonfinite CAS sample"); }
            const float norm = v[3]*v[3]+v[4]*v[4]+v[5]*v[5]+v[6]*v[6];
            if (norm < 0.5f || norm > 1.5f) throw std::runtime_error("Invalid CAS quaternion");
            anim::Sqt result;
            result.translation={v[0],v[1],v[2],1.f}; result.rotation={v[3],v[4],v[5],v[6]};
            result.scale={v[7],v[8],v[9],1.f}; return result;
        };
        clip.bind.reserve(clip.bones);
        for (std::uint32_t b=0; b<clip.bones; ++b) clip.bind.push_back(sqt());
        clip.samples.reserve(static_cast<std::size_t>(sqts - clip.bones));
        for (std::uint64_t i=clip.bones; i<sqts; ++i) clip.samples.push_back(sqt());
        if (in.peek() != std::char_traits<char>::eof()) throw std::runtime_error("Trailing CAS clip data");
        return clip;
    }

    // A sampled clip includes both endpoints. Retail CAS_STAND frames 0 and 500
    // coincide: 501 samples span 500/30 seconds, not 501/30 seconds.
    std::vector<anim::Sqt> evaluate(double seconds) const {
        if (!std::isfinite(seconds) || seconds < 0) throw std::runtime_error("Invalid CAS time");
        const double period = frames > 1 ? frames - 1. : 1.;
        const double frame = frames > 1 ? std::fmod(seconds * fps, period) : 0.;
        const auto first = static_cast<std::size_t>(frame);
        const auto second = frames > 1 ? first + 1 : first;
        const auto weight = static_cast<float>(frame - first);
        std::vector<anim::Sqt> result(bones);
        for (std::size_t b=0; b<bones; ++b)
            result[b]=anim::add(anim::blend_sample(samples[first*bones+b],samples[second*bones+b],weight),bind[b],true);
        return result;
    }
};
}
