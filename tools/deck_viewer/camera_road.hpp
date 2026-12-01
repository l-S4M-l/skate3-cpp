// ==== speed camera ==== The Low camera graph's `Road` condition (TU3 Sk8::Camera SkaterIsOnRoad, research/CAMERA.md
// "Road camera"). Every camera tick GameCameraManager::UpdateCameraManInstances 82DF68A0..68FC stores
// GlobalConditionData+36 = IRainMan slot +44 (826B3880) of the subject position: RAINMan::GetRoadData 826B3B18 of its XZ is
// not null. GetRoadData: KD FindNear (RAINMan+13260, radius 10 m at 821963E4) over the road triangle centroids, then
// geotest::PointInTris_XZ 82E16410 against those triangles. The triangles (826B3280): per road segment, from the
// tRAINSegment +0x50 edge points E0..E3, item 2k = (E0, E1, E2) and 2k+1 = (E1, E2, E3), keyed at their centroid
// (x 1/3, 822F87B8). Data: private/livingworld/<District>.s3roads (tools/livingworld/pack_road_edges.py).
#pragma once
#include <array>
#include "skate3/io/long_path.hpp"
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace deck_camera_road {

struct RoadSurface {
    struct Tri { std::array<float, 3> x{}, z{}; float cx = 0.f, cz = 0.f; };
    std::vector<Tri> tris;

    static RoadSurface load(const std::filesystem::path& file) {
        skate3::io::ifstream in(file);
        std::string word;
        std::size_t count = 0;
        if (!(in >> word >> count) || word != "S3ROADS1") throw std::runtime_error("camera road: bad file " + file.string());
        RoadSurface out;
        out.tris.reserve(count * 2);
        for (std::size_t i = 0; i < count; ++i) {
            float e[4][2];
            for (auto& p : e) in >> p[0] >> p[1];
            if (!in) throw std::runtime_error("camera road: truncated " + file.string());
            for (int k = 0; k < 2; ++k) { // 826B3BC4..3C20: item k & 1 takes edge points (k & 1) + 0..2
                Tri t;
                for (int j = 0; j < 3; ++j) { t.x[j] = e[k + j][0]; t.z[j] = e[k + j][1]; }
                t.cx = (t.x[0] + t.x[1] + t.x[2]) * (1.f / 3.f);
                t.cz = (t.z[0] + t.z[1] + t.z[2]) * (1.f / 3.f);
                out.tris.push_back(t);
            }
        }
        return out;
    }
    // GetRoadData(xz) != null. Point in triangle with either winding, edges inclusive (82E16410's exact edge rule is not
    // transcribed: INFERRED; only a point exactly on a road edge can differ).
    bool contains(float x, float z) const {
        for (const Tri& t : tris) {
            const float dx = t.cx - x, dz = t.cz - z;
            if (dx * dx + dz * dz > 100.f) continue; // KD FindNear radius 10 m
            float s[3];
            for (int i = 0; i < 3; ++i) {
                const int j = (i + 1) % 3;
                s[i] = (t.x[j] - t.x[i]) * (z - t.z[i]) - (t.z[j] - t.z[i]) * (x - t.x[i]);
            }
            if ((s[0] >= 0.f && s[1] >= 0.f && s[2] >= 0.f) || (s[0] <= 0.f && s[1] <= 0.f && s[2] <= 0.f)) return true;
        }
        return false;
    }
};

} // namespace deck_camera_road
