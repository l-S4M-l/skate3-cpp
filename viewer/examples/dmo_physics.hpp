#pragma once
// ==== DMO physics ==== the placed dynamic objects' (DMOs, "smackable" props) rigid bodies, TU3 Xbox 360 TU3.
// Spec: research/park_editor/entry_exit.md 5.12 / 5.13 / 5.14 (IDA copies research/private/tu3/symbols/sk83_tu3-pe-dmo.i64 / -pe-dmo2.i64 /
// -pe-dmo3.i64 / -pe-dmo4.i64, dumps pe-dmo/run1..run4, pe-dmo2/run1..run7, pe-dmo3/run1..run8, pe-dmo4/run1..run12).
// Labels: RECOVERED (read in TU3 code / retail data), INFERRED, PROVISIONAL (the port's stand-in, named where used).
//
// TU3 (RECOVERED): a committed DMO is an LW Sk8::DynamicObject (CensusMan::SpawnDynamicObject 826B8830, ctor 82C51E28) whose
// cLWDynamicObjectCollision::InitCollisionBodies 82C4E7B8 builds one rw::physics assembly from the model's world collision
// definition (LWDynamicObjectModel::CreateFromMesh 82C4DA40: one part per collision mesh, its volume = the model's 2-volume
// SimpleMappedArray {ClusteredMesh, boxes}), collision group 12 when the characteristics mass >= 5.5 (822F8C68) else 14, then
// cLivingWorldCollisionBody::Create 82E0E3E8: SetMaterial 82E0E4B0 (part material +0x80 = {static friction, dynamic friction,
// restitution} = characteristics +0x140 / +0x148 / +0x110) and SetMasses 82E0E580 -> rw::physics::ComputeMassProperties 82AE7770
// (mass = FillWorldCollisionMasses 82C4E978 = characteristics +0x130; inertia from ComputeVolumeIntegral 82AE7058 /
// ComputeMappedArrayIntegral 82AE6F88 / DiagonaliseVolumeIntegral 82AE7508: the principal frame at the centre of mass, inverse
// inertia = 1 / (moment per kg * mass), mSpherical = 1 / min(inverse inertia)); AssemblyDefinition::Initialize 82AE03D0 defaults:
// max velocity / omega FLT_MAX (lfs 0x8206D108 = 0x7F7FFFFF; the IDA name `__real_4e6e6b28` (1e9) is a stale symbol from another
// build), drags 0. The body joins the island's DMO pool (Island::AddDMOBody 827687D8 ->
// AssemblyPool::Insert) when bAllowWorldCollisions (LWCollideableObject::AddModelsToWorld 82E0D420) and is stepped by the one
// rw::physics simulation with the skater (Horus contact rows, RigidBody::DynamicUpdate 82AE6590): gravity = physics/default
// layout +0 (0, -9.8, 0) (Island ctor 827632A8), dt 1/60, MinEnergy 1e-5, CoolDown 2 (World::Initialize 8275DCC8 -> SimulationManager
// 82DC2840 -> sim +0xAC / +0xA8; their only writers), m_MaxIteration 50 (+0xB0: Params 25, overwritten every frame by
// Step_UpdatePrePhysics1 82763E00 with 50 when the Island's mFlags == 3, the offline game, else 25), FreezeIfNecessary 82DC3130: a body
// whose cool counter (+0xAC) reached
// numFramesBeforeFreezing 2 is frozen (state (s & 8) | 2). A DMO below y = -50 is reset (82C53EF8 -> ResetDynamicObject).
//
// One simulation with the skater (entry_exit.md 5.13, IDA copy sk83_tu3-pe-dmo2.i64, dumps pe-dmo2/run1..run7; RECOVERED):
// Island::InitWorld 82764FE8 builds, in the one SimulationManager, the SkaterPool (skater and board assemblies), the DMOPool
// (Sk8::Physics::DynamicPool 82777620) and their pipelines:
//  * DmoGroundCollisionPipeline (ground worker 8277C5D8 -> 8277BC58): an assembly whose parts are all frozen (SerialisedAssembly header
//    +24 allPartsFrozen, 8277C748) or all static is skipped, and so is every type-6 entry (8277C7EC): a DMO meets the world with its
//    hull boxes; the DMO assembly's edge-cos bend is 0.999 (Island::AddDMOBody 827687D8), every entry's padding 0.05 (82DC3A68), and
//    the pair query runs with isObject 1 (Params applyObjectFixes; the skater's ground pipeline 0);
//  * DmoDmoCollisionPipeline (AssemblyAssemblyCollisionJob 8277AB70 -> RunIntersectionTests 8277A508): a pair of assemblies that are
//    both frozen, or frozen and static, is skipped; box entries only (type 6 skipped); padding 0.05 + 0.05 + Params additionalPadding
//    0.15; CombineMaterials 82763078; ComputeContactPoints 82AD43A8 (0.999 / 0.01); rw::physics::Contact::IsValid 827794B0;
//  * SkaterDmoCollisionPipeline (SkaterDMOCollisionJob 8277DBD0 -> 8277DA38 -> RunIntersectionTests2 8277D4A8): the skater's and the
//    board's volumes against the triangles of the DMO's ClusteredMesh entry (GetClusteredMesh 8277D318, BoxTest<TriangleCache>
//    8277E288 over the skater assembly's box); the DMO's boxes take no part. ConstantData {0.5, 0.999, 0.01} = separation limit,
//    edge-cos bend, convexity epsilon; material = the skater part's with friction max(mu, 0) and restitution min(res, 0) (the constant
//    at 82165A10 is 0.0); SkaterDmoComputeContactPoints 8277CF90 = the world pair query with isObject 0; body B = the DMO, its state copy
//    set to 4 (dynamic) when it is frozen (contact +188); Contact::IsValid; at most 80 rows per job.
// Groups: the island's 21 x 21 culling table (InitCullingTable 82765EF0, the same for every pipeline) on the assemblies' groups, then on
// the entries' (part userData); a DMO's assembly and parts carry 12 / 14 (cLivingWorldCollisionBody::Create 82E0E338).
// Wake: a pair test that produced a contact puts each allPartsFrozen assembly into SimulationManager::mThawList (8277AB70 both sides,
// 8277DBD0 the DMO); 82763B08 runs rw::physics::Part::Activate 82ADF7B8 on their parts before PartitionAssembliesInIslands and the
// solver: state (s & 8) | 4, back on the active list, cool counter 0. Sleep: DynamicUpdate 82AE6590's counter and FreezeIfNecessary
// 82DC3130 (state (s & 8) | 2, counter = m_CoolDown, at most 100 a frame); a frozen body stays in the pool. The board never sleeps:
// SkateboardBody::UpdatePostPhysics 82C07D20 activates its parts every frame and counts a contact with any other assembly (the world,
// a DMO of group 12 / 13 / 14, ...) as a ground contact.
//
// The solve and the ground rows (entry_exit.md 5.14, IDA copy sk83_tu3-pe-dmo3.i64, RECOVERED unless marked): one island per connected
// set of assemblies (PartitionAssembliesInIslands 82DC3820 from the pipelines' assembly pairs, at most 10 in mode 3 (82764480), rows
// assigned by CreateSimulationIslandTables 82AE5358 in their global order), each solved by HorusPipelineIslandUsingIndirectJacobians
// 82AE30F0 with m_MaxIteration: islands share no dynamic body, so a prop the skater does not touch is solved apart from the skater's
// rows (deck_lab.cpp). In mode 3 every pipeline job appends its rows to SimulationManager::mContactCache (the simulation's contact
// stack, 82DC2840) through its atomic counter: the order across pipelines is the job completion order; the port uses the kick order
// (I: 82763EE0 DmoGround #1, DmoGround #2, DmoDmo, then 827641A0 SkaterGround, SkaterDmo, SkaterSkater). Each job's TempContactBuffer
// holds 50 rows (82779D60): when full it flushes (allowMultipleContactWrites 1), reducing that batch to at most 4 rows per coplanar
// group (82779EB0 / 8277A208 / 827798F8) when the job's deferred-reduction byte is set: DmoGround #1 (the GroundPool: the static world
// and the fused park) runs with it (82763EE0 r8 = 1), DmoGround #2 (the TerrainPool: every park terrain piece's own mesh) without (r8 =
// 0). No warm start (the compiled rows' accumulated impulses start at 0), no persistent manifold.
//
// The port: every prop with a body is in one pool. While the deck viewer's DeckLab ticks, the pool is its BodyPool (deck_lab.hpp): the
// pool's rows are generated after the lab's, compiled and solved per island (50 iterations), and integrated after it. Without a lab
// tick, step() runs the pool alone (50 iterations). Contact::IsValid is complete (the NaN tests and GetOrthogonalError 8277B4D0).
// Line queries and saves (entry_exit.md 5.14, IDA copy sk83_tu3-pe-dmo4.i64, dumps pe-dmo4/run1..run12; RECOVERED): TU3's line batches
// (Island::AcquireLineBatch 82764AB0; the world wrapper 8275E3A8 passes the caller's flags) test the DMOPool (flag 2) where each body is,
// awake or frozen: the respawn's SkaterManager::AdjustSpawnPosition 82598428 and NISManager 828600C0 use flags 7, the dropper's object
// pick 82882BC8 flags 3, the grab splines 82D744F8 7 (the GodHand camera 82886500 only 1, the GroundPool). So every pool body's
// triangles are in the host's collision world at its current pose (`moves` counts the steps that moved it; the host moves its
// triangles in place, CollisionWorld::move_dynamic), and are left out of the lab's and the pool's own world queries (`owned`). Open-world
// props are saved at each profile save (DynamicObjectsBackEnd::SaveData 82510698) with the transform of that frame
// (LWDynamicObjectMan::UpdateTransforms 82C49958 -> UpdateObjectPersistentData 82C50950 every frame), park props by Save Park from the
// park's objects, kept at the current pose. PROVISIONAL / HOST:
//  * the rows' order across pipelines (the kick order, I) and the TerrainPool's piece order (the fuse's view order, I);
//  * the y < -50 reset to the spawn matrix (TU3: the locator);
//  * the eigen-decomposition is a host Jacobi in double precision (82AE8388 JacobiRowCyclic not transcribed).
#include "frame_profile.hpp" // HOST diagnostic (SKATE3_FRAME_PROFILE)
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/object_dropper.hpp"
#include "skate3/assets/park.hpp"
#include "skate3/body_update.hpp"
#include "skate3/collision.hpp"
#include "skate3/deck_lab.hpp"
#include "skate3/rotation_probe.hpp"
#include "skate3/skater_body.hpp"
#include "skate3/world_contacts.hpp"
#if defined(SKATE3_HAS_SKATER_DRIVES)
#include "skate3/skater_assembly.hpp" // native_collision_groups_allow: the island's culling table
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace dmo_physics {
namespace rs = skate3::research;
namespace sa = skate3::assets;
using V3 = std::array<double, 3>;
using M3 = std::array<V3, 3>; // [row][column]

inline float fw(std::uint32_t w) { return std::bit_cast<float>(w); }
inline std::uint32_t uw(float v) { return std::bit_cast<std::uint32_t>(v); }

// ---- simulation and world-pipeline settings ----
struct Settings {
    rs::SimulationWords simulation{};                // +0x90 gravity, +0xA0 dt, +0xA4 frequency, +0xA8 CoolDown, +0xAC MinEnergy
    std::uint32_t padding{}, maximum_separation{}, normal_threshold{}, bend{}, epsilon{}, face_tolerance{}, edgeless_tolerance{};
    rs::ContactMaterialWords world_material{};
    unsigned iterations = 50;                         // m_MaxIteration: 25 from Params (8275DCC8 / 82DC2840), overwritten every frame by
                                                      // Step_UpdatePrePhysics1 82763E00 (50 when Island mFlags == 3, the offline game), RECOVERED
    std::uint32_t freeze_frames = 2;                  // numFramesBeforeFreezing (8275DCC8)
    float volume_padding = .05f;                      // SerialisedAssembly VolumeData padding (82DC3A68 / 82DC4588), RECOVERED
    float dmo_dmo_padding = .15f;                     // DmoDmoCollisionPipeline Params additionalPadding (82764FE8 -> 8277AB70 job +0x24), RECOVERED
    std::array<float, 3> skater_dmo{.5f, .999f, .01f}; // 8277DA38 ConstantData: separation limit, edge-cos bend, convexity epsilon, RECOVERED
    unsigned skater_dmo_rows = 80;                    // SkaterDMOCollisionJob ContactCache rows (8277DBD0: min(job +28, 80)), RECOVERED (I: the job word)
    bool ready = false;
};
inline Settings settings;
// The deck profile's simulation block and world-contact settings (the same simulation in TU3), with the TU3 sleep parameters and
// the physics/default gravity read from db.big.
inline void configure(const rs::DeckProfile& p, const sa::AttribDatabase* db) {
    settings.simulation = p.simulation;
    settings.simulation[0xA8 / 4] = 2u;              // m_CoolDown = Params +0x24 (numFramesBeforeFreezing 2), RECOVERED
    settings.simulation[0xAC / 4] = uw(0.00001f);     // m_MinEnergy = Params +0x20 (freezingThreshold 1e-5), RECOVERED
    std::string gravity = "deck profile";
    if (db)
        if (const auto* c = db->find_collection("physics", "default"))
            if (const auto f = db->resolve_field(*c, 0x48B8137E1B32A2E4ull); f && f->value && f->value->raw.size() >= 12) { // Vector3 at layout +0
                for (std::size_t k = 0; k < 3; ++k) {
                    const auto& b = f->value->raw;
                    settings.simulation[36 + k] = (std::uint32_t(b[4 * k]) << 24) | (std::uint32_t(b[4 * k + 1]) << 16) | (std::uint32_t(b[4 * k + 2]) << 8) | b[4 * k + 3];
                }
                gravity = "db.big physics/default";
            }
    settings.padding = p.padding;
    settings.maximum_separation = p.maximum_separation;
    settings.normal_threshold = p.normal_threshold;
    settings.bend = p.bend;
    settings.epsilon = p.epsilon;
    settings.face_tolerance = p.face_tolerance;
    settings.edgeless_tolerance = p.edgeless_tolerance;
    // The ground's material (RECOVERED, entry_exit.md 5.16): the ground worker 8277C5D8 hands RunIntersectionTests 8277BC58 a GroundData
    // whose material is the three .data words 0x83034F34 / 38 / 3C = {static 0.0, dynamic 0.0, restitution 1.0} (read at 8277C724 /
    // 8277C868 / 8277C880 / 8277C860; no writer references them), combined with the part's as max(mus, 0), max(mud, 0), min(res, 1.0):
    // a DMO meets the world (both DmoGround collections) with its own characteristics' material. The deck profile's world material is
    // the same three words (the skater's ground rows use it too).
    settings.world_material = p.world_material;
    if (settings.world_material.static_friction != 0u || settings.world_material.dynamic_friction != 0u || settings.world_material.restitution != uw(1.f))
        std::cout << "DMO_PHYSICS warning: the deck profile's world material " << fw(settings.world_material.static_friction) << '/' << fw(settings.world_material.dynamic_friction) << '/'
                  << fw(settings.world_material.restitution) << " differs from TU3's ground material 0/0/1 (0x83034F34)\n";
    settings.ready = true;
    std::cout << "DMO_PHYSICS simulation: gravity " << fw(settings.simulation[36]) << ',' << fw(settings.simulation[37]) << ',' << fw(settings.simulation[38]) << " ("
              << gravity << "), dt " << fw(settings.simulation[40]) << ", " << settings.iterations << " iterations (82763E00 mode 3), MinEnergy 1e-05, CoolDown 2, freeze after "
              << settings.freeze_frames << " frames (8275DCC8 / 82DC2840); DMO-DMO padding 0.05 + 0.05 + 0.15, skater-DMO {0.5, 0.999, 0.01}, "
              << settings.skater_dmo_rows << " rows (82764FE8 / 8277DA38 / 8277DBD0); ground #1 reduced, TerrainPool #2 unreduced (82763EE0)\n";
}

// ---- the body of one DMO model ----
// A hull entry, body frame: axes[j] = local axis j. type 4 box (half extents, radius = fatness), 5 cylinder (axis = axes[2], half[0] =
// half-height, half[1] = radius, radius = fatness), 2 capsule (axis = axes[2], half[0] = half-length, radius), 1 sphere (radius).
struct Box { V3 centre{}; M3 axes{}; std::array<float, 3> half{}; float radius{}; std::uint32_t type = 4; };
struct Shape {
    float mass = 100.f;
    std::array<float, 3> inverse_inertia{};
    float spherical = 1.f;
    V3 com{};                 // model space
    M3 principal{};           // columns = the principal axes in model space (body2part rotation)
    std::vector<Box> boxes;   // the enabled hull boxes, body frame (the DMO-ground and DMO-DMO entries)
    std::vector<skate3::Triangle> mesh; // the ClusteredMesh entry's triangles, model space (the SkaterDmo pipeline's, 8277D318)
    rs::ContactMaterialWords material{};
    std::uint32_t group = 12; // collision group (14 below 5.5 kg)
    std::string characteristics;
    int bail_points = -1, bail_type = 0; // hit in a bail (82DAFE38): its own points, or -1 and its EEntityDMOCategory
    int entity_type = -1;                // EEntityType of its ScoringEntityType record (the goals' DMOs.IsOnDMO / IsOverDMO), -1 none
    std::size_t mesh_bounds = 0;
};
inline V3 mul(const M3& m, const V3& v) { return {m[0][0] * v[0] + m[0][1] * v[1] + m[0][2] * v[2], m[1][0] * v[0] + m[1][1] * v[1] + m[1][2] * v[2], m[2][0] * v[0] + m[2][1] * v[1] + m[2][2] * v[2]}; }
inline V3 mul_t(const M3& m, const V3& v) { return {m[0][0] * v[0] + m[1][0] * v[1] + m[2][0] * v[2], m[0][1] * v[0] + m[1][1] * v[1] + m[2][1] * v[2], m[0][2] * v[0] + m[1][2] * v[1] + m[2][2] * v[2]}; }
inline M3 mul(const M3& a, const M3& b) {
    M3 r{};
    for (std::size_t i = 0; i < 3; ++i) for (std::size_t j = 0; j < 3; ++j) for (std::size_t k = 0; k < 3; ++k) r[i][j] += a[i][k] * b[k][j];
    return r;
}
inline M3 transpose(const M3& a) { M3 r{}; for (std::size_t i = 0; i < 3; ++i) for (std::size_t j = 0; j < 3; ++j) r[i][j] = a[j][i]; return r; }
// Host Jacobi eigen-decomposition of a symmetric 3x3 (PROVISIONAL numerics for 82AE8388): returns the eigenvalues, `vectors`
// columns = the eigenvectors, a right-handed frame.
inline V3 eigen(M3 a, M3& vectors) {
    vectors = M3{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    for (int sweep = 0; sweep < 50; ++sweep) {
        const double off = a[0][1] * a[0][1] + a[0][2] * a[0][2] + a[1][2] * a[1][2];
        if (off < 1e-24) break;
        for (std::size_t p = 0; p < 2; ++p)
            for (std::size_t q = p + 1; q < 3; ++q) {
                if (std::fabs(a[p][q]) < 1e-300) continue;
                const double theta = (a[q][q] - a[p][p]) / (2.0 * a[p][q]);
                const double t = (theta >= 0 ? 1.0 : -1.0) / (std::fabs(theta) + std::sqrt(theta * theta + 1.0));
                const double c = 1.0 / std::sqrt(t * t + 1.0), s = t * c;
                for (std::size_t k = 0; k < 3; ++k) { // a = J^T a J
                    const double akp = a[k][p], akq = a[k][q];
                    a[k][p] = c * akp - s * akq;
                    a[k][q] = s * akp + c * akq;
                }
                for (std::size_t k = 0; k < 3; ++k) {
                    const double apk = a[p][k], aqk = a[q][k];
                    a[p][k] = c * apk - s * aqk;
                    a[q][k] = s * apk + c * aqk;
                }
                for (std::size_t k = 0; k < 3; ++k) {
                    const double vkp = vectors[k][p], vkq = vectors[k][q];
                    vectors[k][p] = c * vkp - s * vkq;
                    vectors[k][q] = s * vkp + c * vkq;
                }
            }
    }
    const V3 c0{vectors[0][0], vectors[1][0], vectors[2][0]}, c1{vectors[0][1], vectors[1][1], vectors[2][1]};
    const V3 c2{c0[1] * c1[2] - c0[2] * c1[1], c0[2] * c1[0] - c0[0] * c1[2], c0[0] * c1[1] - c0[1] * c1[0]};
    for (std::size_t k = 0; k < 3; ++k) vectors[k][2] = c2[k]; // right-handed
    return {a[0][0], a[1][1], a[2][2]};
}
// The characteristics collection of a model (FindCharacteristic 82C4DFA0: the record's +0x78 key in class
// livingworld_dynamicobject_characteristics, else "default").
inline const sa::AttribCollection* characteristics(const sa::AttribDatabase& db, const sa::DropperObject& o) {
    const auto cls = sa::attrib_hash64("livingworld_dynamicobject_characteristics");
    if (o.characteristics_key)
        if (const auto* c = db.find_collection(cls, o.characteristics_key)) return c;
    return db.find_collection("livingworld_dynamicobject_characteristics", "default");
}
inline float characteristic(const sa::AttribDatabase& db, const sa::AttribCollection& c, std::uint64_t field, float fallback) {
    const auto f = db.resolve_field(c, field);
    return f && f->value && f->value->raw.size() >= 4 ? f->value->as_float() : fallback;
}
inline std::optional<Shape> make_shape(const sa::DropperObject& o, const sa::AttribDatabase* db) {
    Shape s;
    // characteristics +0x130 mass, +0x140 / +0x148 static / dynamic friction, +0x110 restitution (82C4E7B8, 82C4E978, 82E0E4B0); field
    // keys at those layout offsets in the exported vault: E5778CDD4576D890, 6E0BB4F5881A4841, 086956BCA2187458, 5CCD5998E03C299B (I).
    float mus = .8f, mud = .6f, res = .5f;
    s.characteristics = "default (no db)";
    if (db)
        if (const auto* c = characteristics(*db, o)) {
            s.mass = characteristic(*db, *c, 0xE5778CDD4576D890ull, s.mass);
            mus = characteristic(*db, *c, 0x6E0BB4F5881A4841ull, mus);
            mud = characteristic(*db, *c, 0x086956BCA2187458ull, mud);
            res = characteristic(*db, *c, 0x5CCD5998E03C299Bull, res);
            const auto number = [&](std::uint64_t field, int fallback) { // characteristics +0x100 / +0x104 (I: the class's one Int32 and one EEntityDMOCategory)
                const auto v = db->resolve_field(*c, field);
                return v && v->value && v->value->raw.size() >= 4 ? v->value->as_int32() : fallback;
            };
            s.bail_points = number(0x86C688789D40C9D5ull, s.bail_points);
            s.bail_type = number(0x02208F7DBD745DE4ull, s.bail_type);
            if (const auto e = db->resolve_field(*c, 0xE356ED00ABF1D7F0ull); e && e->value && e->value->raw.size() >= 16) { // as a person's (hom_bail.hpp)
                const auto ref = e->value->refspec();
                const auto* scoring = db->find_collection(ref.class_key, ref.key);
                const auto type = scoring ? db->resolve_field(*scoring, 0x8B670C504A363A7Cull) : std::nullopt;
                if (type && type->value && type->value->raw.size() >= 4) s.entity_type = type->value->as_int32();
            }
            const auto n = db->name(c->key);
            s.characteristics = n.empty() ? "?" : n;
        }
    s.material = {uw(mus), uw(mud), uw(res)};
    s.group = s.mass >= 5.5f ? 12u : 14u;
    // The volume integral (82AE7058): per leaf ConstructIntegral 82AE6CB8 (second moments from the per-kg moments * volume),
    // TransformIntegral 82AE6D88 into model space, summed (82AE6F88); then the centre of mass and the central inertia (82AE7508).
    std::array<std::array<double, 4>, 4> J{};
    const auto q = rs::reference_query_candidate();
    for (const auto& v : o.hull) {
        double dx = 0, dy = 0, dz = 0, volume = 0;
        if (v.type == 4u) {
            const auto m = rs::box_moments({uw(v.half[0]), uw(v.half[1]), uw(v.half[2])}, uw(v.radius), q);
            dx = fw(m.moments[0]); dy = fw(m.moments[1]); dz = fw(m.moments[2]); volume = fw(m.volume);
        } else if (v.type == 1u) {
            const double r = v.radius;
            dx = dy = dz = 0.4 * r * r; volume = 4.0 / 3.0 * 3.14159265358979 * r * r * r;
        } else if (v.type == 5u) { // ComputeSimpleInertia 82AE7228 cylinder branch (RECOVERED, cylinder-gp.md 5): axis = local Z
            const float rf = v.half[1] + v.radius, h = v.half[0] + v.radius; // R + fat, hh + fat
            dx = dy = ((h * h) * 4.f + (rf * rf) * 3.f) * std::bit_cast<float>(0x3DAAAAABu); // x 1/12 (822F8BE8)
            dz = (rf * rf) * .5f;
            volume = ((h * rf) * rf) * std::bit_cast<float>(0x40C90FDBu); // x 2 pi (820B411C)
        } else if (v.type == 2u) { // 82AE7228 capsule branch (RECOVERED formulas; the radius guards' fsel operands INFERRED: r = radius,
                                   // at least 1e-7): axis = local Z, hh = half[0]
            const float r = std::max(v.radius, 1e-7f), hh = v.half[0];
            dz = (r * r) * .4f;
            dx = dy = ((((r * 1.6f + hh * .75f) * r + (hh * hh) * 4.f) * r) + (hh * hh) * hh) / (r * 4.f + hh * 3.f);
            volume = (((r * std::bit_cast<float>(0x3FAAAAABu) + hh * 2.f) * r) * r) * std::bit_cast<float>(0x40490FDBu); // (4/3 r + 2 hh) r^2 pi
        } else continue;
        std::array<std::array<double, 4>, 4> L{};
        L[0][0] = ((dy + dz) - dx) * volume * .5;
        L[1][1] = ((dx + dz) - dy) * volume * .5;
        L[2][2] = ((dx + dy) - dz) * volume * .5;
        L[3][3] = volume;
        std::array<std::array<double, 4>, 4> A{}; // columns = the leaf's rows x / y / z and its centre
        for (std::size_t k = 0; k < 3; ++k) {
            for (std::size_t j = 0; j < 3; ++j) A[k][j] = v.frame[j][k];
            A[k][3] = v.frame[3][k];
        }
        A[3][3] = 1.0;
        for (std::size_t i = 0; i < 4; ++i)
            for (std::size_t j = 0; j < 4; ++j) {
                double sum = 0;
                for (std::size_t k = 0; k < 4; ++k) sum += A[i][k] * L[k][k] * A[j][k];
                J[i][j] += sum;
            }
        if (v.mesh) ++s.mesh_bounds;
        // the hull entries the DMO-ground / DMO-DMO pipelines test: every enabled primitive volume (box 4, cylinder 5, capsule 2, sphere 1;
        // TU3's ComputeContactPoints takes any GP type, cylinder-gp.md 4), not the ClusteredMesh's bounds box
        if ((v.type == 4u || v.type == 5u || v.type == 2u || v.type == 1u) && v.enabled && !v.mesh) {
            Box b;
            b.type = v.type;
            b.centre = {v.frame[3][0], v.frame[3][1], v.frame[3][2]}; // model space for now
            for (std::size_t j = 0; j < 3; ++j) b.axes[j] = {v.frame[j][0], v.frame[j][1], v.frame[j][2]};
            b.half = v.half;
            b.radius = v.radius;
            s.boxes.push_back(b);
        }
    }
    const double V = J[3][3];
    if (!(V > 1e-9) || s.boxes.empty()) return std::nullopt;
    s.com = {J[0][3] / V, J[1][3] / V, J[2][3] / V};
    M3 S{}, I{};
    for (std::size_t i = 0; i < 3; ++i) for (std::size_t j = 0; j < 3; ++j) S[i][j] = J[i][j] - V * s.com[i] * s.com[j];
    const double trace = S[0][0] + S[1][1] + S[2][2];
    for (std::size_t i = 0; i < 3; ++i) for (std::size_t j = 0; j < 3; ++j) I[i][j] = (i == j ? trace : 0.0) - S[i][j];
    const auto moments = eigen(I, s.principal);
    float smallest = std::numeric_limits<float>::max();
    for (std::size_t k = 0; k < 3; ++k) {
        const double per_kg = std::max(moments[k] / V, 1e-9);
        s.inverse_inertia[k] = static_cast<float>(1.0 / (per_kg * s.mass));
        smallest = std::min(smallest, s.inverse_inertia[k]);
    }
    s.spherical = 1.f / smallest;
    for (auto& b : s.boxes) { // into the body frame: R_bp^T (x - com)
        b.centre = mul_t(s.principal, {b.centre[0] - s.com[0], b.centre[1] - s.com[1], b.centre[2] - s.com[2]});
        for (auto& a : b.axes) a = mul_t(s.principal, a);
    }
    // The ClusteredMesh entry (the model's 0x00080006 object; I: its vertices are model space, as the dropper's static collision uses them).
    if (!o.clustered_mesh.empty()) try {
        skate3::DecodeOptions keep;
        keep.include_surfaceless_meshes = true;
        s.mesh = skate3::decode_rwcmset(sa::wrap_clustered_mesh_as_rwcmset(o.clustered_mesh, o.name), keep).triangles;
    } catch (const std::exception& e) { std::cout << "DMO_PHYSICS " << o.name << ": ClusteredMesh unreadable (" << e.what() << "), no skater contacts\n"; }
    return s;
}

// ---- the bodies ----
struct Body {
    std::uint64_t key{};
    std::string name;
    Shape shape;
    rs::BodyWords body{};
    rs::InertiaWords inertia{};
    sa::ParkRows spawn{};
    std::uint32_t ticks{};
    std::size_t contacts{}, triangles{};
    bool conjugate{}; // the kernel's quaternion -> basis convention (checked once at add)
    std::uint64_t wakes{};
    std::uint64_t moves{}; // the steps that moved the body (DynamicUpdate or a reset): the host puts its line-query triangles there
    std::vector<rs::WorldTriangleInput> mesh; // the ClusteredMesh entry in world space (rebuilt after a step that moved the body)
    rs::WorldQueryBox mesh_box{};
    bool mesh_stale = true;
    // ==== object dropper ==== the object HUD's Upright (UprightDynamicObject 82C4B8C0: DynamicObject +0x1170 |= 0x40, +0x1118 = 0)
    bool upright = false;
    float upright_time = 0.f;
};
inline std::vector<Body> bodies;
// The body state words (rw::physics::RigidBody +0x8C, word 35): 1 static, 2 frozen, 4 active (bit 8 kept).
inline bool frozen(const Body& b) { return (b.body[35] & 4u) == 0u; } // not on the active list: asleep, or static for good
inline bool asleep(const Body& b) { return (b.body[35] & 7u) == 2u; } // a touch wakes it
// FreezeIfNecessary 82DC3130: state (s & 8) | 2 and the cool counter (+0xAC, word 43) = m_CoolDown; the words are kept, the body is no
// longer integrated (DynamicUpdateJob 82DC30D0 walks the active list only).
inline void freeze(Body& b) { b.body[35] = (b.body[35] & 8u) | 2u; b.body[43] = settings.simulation[0xA8 / 4]; }
// rw::physics::Part::Activate 82ADF7B8 (82763B08's thaw list): a frozen body back on the active list with state (s & 8) | 4; the cool
// counter is 0 afterwards.
inline void thaw(Body& b) {
    if (asleep(b)) { b.body[35] = (b.body[35] & 8u) | 4u; ++b.wakes; }
    b.body[43] = 0u;
}
// The collision-world triangles of pool bodies ([begin, end) index ranges, sorted; the host keeps every body's triangles at its current
// pose for its line queries, TU3's DMOPool line batches): neither the lab's world queries nor the pool's own see them (a DMO meets
// another through the DMO-DMO pipeline, the skater through SkaterDmo).
inline std::vector<std::pair<std::uint32_t, std::uint32_t>> owned;
inline bool owns(std::uint32_t index) {
    const auto it = std::upper_bound(owned.begin(), owned.end(), index, [](std::uint32_t i, const auto& r) { return i < r.first; });
    return it != owned.begin() && index < std::prev(it)->second;
}
// The World's TerrainPool (8275D4B0 "TerrainPool", World+0x30; DmoGround #2 below): the committed park terrain pieces' own meshes in the
// pool's order (I: the SkateParkView list order the fuse walks). HOST provider (the deck viewer: the live park's pieces at their rows):
// appends the world-space triangles whose vertex box meets `box`; unset or empty outside a live park.
inline std::function<void(const rs::WorldQueryBox& box, std::vector<skate3::Triangle>& out)> terrain_pool;
// The bodies that froze (FreezeIfNecessary) or were reset since the host last looked, and the lab ticks that stepped the pool.
struct Event { std::uint64_t key{}; sa::ParkRows rows{}; bool reset{}; };
inline std::vector<Event> events;
inline std::uint64_t lab_steps = 0;
inline M3 basis(const rs::BodyWords& b) { // columns = the body's local axes in world space (words 16..27)
    return M3{{{fw(b[16]), fw(b[20]), fw(b[24])}, {fw(b[17]), fw(b[21]), fw(b[25])}, {fw(b[18]), fw(b[22]), fw(b[26])}}};
}
inline std::array<float, 4> quaternion(const M3& m) { // (x, y, z, w) of the rotation matrix m (columns = images of the axes)
    const double tr = m[0][0] + m[1][1] + m[2][2];
    std::array<double, 4> qd{};
    if (tr > 0) { const double s = 2.0 * std::sqrt(tr + 1.0); qd = {(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, .25 * s}; }
    else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) { const double s = 2.0 * std::sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]); qd = {.25 * s, (m[0][1] + m[1][0]) / s, (m[0][2] + m[2][0]) / s, (m[2][1] - m[1][2]) / s}; }
    else if (m[1][1] > m[2][2]) { const double s = 2.0 * std::sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]); qd = {(m[0][1] + m[1][0]) / s, .25 * s, (m[1][2] + m[2][1]) / s, (m[0][2] - m[2][0]) / s}; }
    else { const double s = 2.0 * std::sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]); qd = {(m[0][2] + m[2][0]) / s, (m[1][2] + m[2][1]) / s, .25 * s, (m[1][0] - m[0][1]) / s}; }
    const double n = std::sqrt(qd[0] * qd[0] + qd[1] * qd[1] + qd[2] * qd[2] + qd[3] * qd[3]);
    return {static_cast<float>(qd[0] / n), static_cast<float>(qd[1] / n), static_cast<float>(qd[2] / n), static_cast<float>(qd[3] / n)};
}
inline M3 model_rotation(const sa::ParkRows& r) { // columns = rows x / y / z (orthonormalised)
    V3 x{r[0][0], r[0][1], r[0][2]}, y{r[1][0], r[1][1], r[1][2]};
    const auto norm = [](V3& v) { const double n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); if (n > 1e-12) for (auto& c : v) c /= n; };
    norm(x);
    const double d = x[0] * y[0] + x[1] * y[1] + x[2] * y[2];
    for (std::size_t k = 0; k < 3; ++k) y[k] -= d * x[k];
    norm(y);
    const V3 z{x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
    return M3{{{x[0], y[0], z[0]}, {x[1], y[1], z[1]}, {x[2], y[2], z[2]}}};
}
inline Body* find(std::uint64_t key) { for (auto& b : bodies) if (b.key == key) return &b; return nullptr; }
inline void remove(std::uint64_t key) { std::erase_if(bodies, [key](const Body& b) { return b.key == key; }); }
// ==== career story ==== an object spawned static (82C4D440: state 1 instead of 4): solid, and nothing moves it.
inline void fix(std::uint64_t key) { if (Body* b = find(key)) b->body[35] = (b->body[35] & 8u) | 1u; }
inline bool active() { return !bodies.empty(); }
// ==== retail object moving ==== the grabbed DMO's push (RECOVERED, IDA copy sk83_tu3-worlddmo.i64, dumps worlddmo/push1..push13):
// PhysState_OffBoard_Pushing::MoveObject 82D45318 queues ApplyForceToGrabSplineObjectDeferred 8275FF00 {descriptor, force, point,
// torque, type 1}; GrabSplineQueryManager 827601F0 hands a type-1 message to
//  * vt+0x48 82760698 -> LWDynamicObjectMan slot +0x10 82C4C370 -> DynamicObject 82C52DC0 -> 82D9CC78: Part::Activate 82ADF7B8, then
//    RigidBody +0x90 (words 36..38, the external acceleration DynamicUpdate resets to gravity) += force. NOT divided by the mass
//    (Body::AddForce 82D9CA30 multiplies by mInvm +0x7C; this path does not); the point is not used;
//  * vt+0x4C 82760710 -> slot +0x14 82C4C3E0 -> DynamicObject 82C52E68 (skipped while the object's +0x10E0 bit 0x40 is set) ->
//    82C52EE0 -> 82D9CCF0: Part::Activate, RigidBody +0xA0 (words 40..42, cleared by DynamicUpdate) = torque (set, not added).
// So MoveObject's clamped force (<= 20) and torque (<= 6) are a linear and an angular acceleration of the pool body; its contacts,
// friction and tipping come from the one simulation. False without a pool body.
inline bool push(std::uint64_t key, const std::array<float, 3>& force, const std::array<float, 3>& torque) {
    Body* b = find(key);
    if (!b || !settings.ready) return false;
    thaw(*b);
    for (std::size_t k = 0; k < 3; ++k) {
        b->body[36 + k] = uw(fw(b->body[36 + k]) + force[k]);
        b->body[40 + k] = uw(torque[k]);
    }
    return true;
}
// ==== object dropper ==== The object HUD's Upright (object-dropper 2026-12-04; side-session notes ce-object-dropper-ida-a.md 5 - 7,
// RECOVERED unless marked): cMsgUprightDMO 0x905C8249 -> PlayerUI 8289A158 -> LWDynamicObjectMan vt+40 UprightDynamicObject 82C4B8C0
// (CanUpright 82C4B578: the object exists and is not held in a hand) sets the flag and zeroes the timer; DynamicObject::
// UpdateTargetTransform runs sub_82C56780 every tick while the flag is set: the timer += 1/60, the flag off after 2.0 s or once the
// object's up axis is within 10 degrees of world up (sub_82C573D0, a degree test); else an angular acceleration through vt+148 ->
// 82C52EE0 -> 82D9CCF0 (Part::Activate, RigidBody +0xA0 = mTorque, words 40..42, SET), which DynamicUpdate 82AE6590 integrates
// (omega += mTorque dt) and clears:
//   Y = the object's up row, ang = angle(Y, world up); axis = normalize(cross(Y, up)) = (-Y.z, 0, Y.x);
//   upside down (ang > 120 deg) or a zero axis: axis = normalize(the object's X row if P.x > P.z, else its Z row);
//   A = max(min(ang, 70 deg) - 5 deg, 0); u = clamp(|P| - 1.1, 0, 1); s = A (3 + 2u);
//   w = omega, along = axis (axis . w), perp = w - along; torque = 60 (axis s - (along + 0.1 perp)).
// With dt = 1/60 the spin about the axis becomes s and the rest loses 10 % a tick. P (*(Part+0x48)) is NOT FOUND: the model's half
// extents stand in (PROVISIONAL; it enters only through |P| (the gain 3..5) and P.x > P.z).
inline sa::ParkRows rows_of(const Body& b); // below
inline bool request_upright(std::uint64_t key) {
    Body* b = find(key);
    if (!b || !settings.ready) return false;
    b->upright = true;
    b->upright_time = 0.f;
    return true;
}
inline void upright_drive(Body& b) {
    if (!b.upright) return;
    b.upright_time += 1.f / 60.f;
    const auto r = rows_of(b);
    const auto norm3 = [](std::array<float, 3> v) { const float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); if (n > 0.f) for (auto& c : v) c /= n; return v; };
    const auto Y = norm3(r[1]);
    const float ang = std::acos(std::clamp(Y[1], -1.f, 1.f));
    const float ang_deg = ang * 57.29578f;
    if (b.upright_time > 2.0f || ang_deg < 10.0f) { b.upright = false; return; }
    std::array<float, 3> axis = norm3({-Y[2], 0.f, Y[0]});
    std::array<float, 3> half{0.5f, 0.5f, 0.5f}; // P: the model's half extents (PROVISIONAL)
    if (!b.shape.mesh.empty()) {
        std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (const auto& t : b.shape.mesh) for (const auto& p : t.points) { const float c[3]{p.x, p.y, p.z}; for (std::size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], c[k]); hi[k] = std::max(hi[k], c[k]); } }
        for (std::size_t k = 0; k < 3; ++k) half[k] = 0.5f * (hi[k] - lo[k]);
    }
    const float tiny = std::bit_cast<float>(0x34000000u); // 2^-23
    if ((std::fabs(axis[0]) <= tiny && std::fabs(axis[1]) <= tiny && std::fabs(axis[2]) <= tiny) || ang_deg > 120.0f)
        axis = norm3(half[0] > half[2] ? r[0] : r[2]);
    const float A = std::max(std::min(ang, 70.0f * 0.017453292f) - 5.0f * 0.017453292f, 0.f);
    const float P = std::sqrt(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]);
    const float u = std::clamp(P - 0.1f - 1.0f, 0.f, 1.f);
    const float s = A * (u * 5.0f + (1.f - u) * 3.0f);
    const float w[3]{fw(b.body[12]), fw(b.body[13]), fw(b.body[14])};
    const float d = axis[0] * w[0] + axis[1] * w[1] + axis[2] * w[2];
    thaw(b);
    for (std::size_t k = 0; k < 3; ++k) {
        const float along = axis[k] * d, perp = w[k] - along;
        b.body[40 + k] = uw(60.0f * (axis[k] * s - (along + 0.1f * perp)));
    }
}
inline void upright_drives() { for (auto& b : bodies) upright_drive(b); }
// The body's velocity at a world point (v + w x r: words 8..10, 12..14, centre of mass 4..6): the grab record's object velocity
// MoveObject reads (+128 -> +848).
inline std::array<float, 3> point_velocity(const Body& b, const std::array<float, 3>& at) {
    const float r[3]{at[0] - fw(b.body[4]), at[1] - fw(b.body[5]), at[2] - fw(b.body[6])};
    const float w[3]{fw(b.body[12]), fw(b.body[13]), fw(b.body[14])};
    return {fw(b.body[8]) + w[1] * r[2] - w[2] * r[1], fw(b.body[9]) + w[2] * r[0] - w[0] * r[2], fw(b.body[10]) + w[0] * r[1] - w[1] * r[0]};
}
// 1 / the world inverse inertia about +Y (sum over the principal axes of axis_y^2 x inverse moment): UpdateSpline's object Y tensor
// (INFERRED: the grab record's inverse tensor Y of an upright object is this).
inline float tensor_y(const Body& b) {
    const auto R = basis(b.body);
    double inverse = 0;
    for (std::size_t k = 0; k < 3; ++k) inverse += R[1][k] * R[1][k] * b.shape.inverse_inertia[k];
    return inverse > 1e-12 ? static_cast<float>(1.0 / inverse) : 1.f;
}
// The model rows of a body: R_model = R_body * R_bp^T, origin = position - R_model * com.
inline sa::ParkRows rows_of(const Body& b) {
    const auto Rm = mul(basis(b.body), transpose(b.shape.principal));
    const auto off = mul(Rm, b.shape.com);
    sa::ParkRows r{};
    for (std::size_t j = 0; j < 3; ++j) for (std::size_t k = 0; k < 3; ++k) r[j][k] = static_cast<float>(Rm[k][j]);
    for (std::size_t k = 0; k < 3; ++k) r[3][k] = static_cast<float>(fw(b.body[4 + k]) - off[k]);
    return r;
}
inline void place(Body& b, const sa::ParkRows& rows) { // a body at rest at the model rows (82AE5928 AddRigidBody state, the DeckLab reset form)
    const auto Rm = model_rotation(rows);
    const auto Rb = mul(Rm, b.shape.principal);
    const auto c = mul(Rm, b.shape.com);
    auto& w = b.body;
    w.fill(0);
    auto qv = quaternion(Rb);
    if (b.conjugate) for (std::size_t k = 0; k < 3; ++k) qv[k] = -qv[k];
    for (std::size_t k = 0; k < 4; ++k) w[k] = uw(qv[k]);
    for (std::size_t k = 0; k < 3; ++k) w[4 + k] = uw(static_cast<float>(rows[3][k] + c[k]));
    w[31] = b.inertia[4];
    w[35] = 4u; // active (dynamic) body
    for (std::size_t k = 0; k < 3; ++k) w[36 + k] = settings.simulation[36 + k];
    rs::rotation_inertia(w, b.inertia, rs::VectorWords{}, rs::reference_rotation_candidate());
}
// A body at the model rows: falling (active) or, `asleep`, frozen where it is (a restored or released prop: TU3 keeps every committed
// DMO in the pool; I: the BodyState of a restored one).
inline bool add(std::uint64_t key, const std::string& name, const sa::ParkRows& rows, const Shape& shape, bool asleep = false) {
    if (!settings.ready) return false;
    remove(key);
    Body b;
    b.key = key;
    b.name = name;
    b.shape = shape;
    b.spawn = rows;
    b.inertia = {uw(shape.inverse_inertia[0]), uw(shape.inverse_inertia[1]), uw(shape.inverse_inertia[2]), 0u, uw(1.f / shape.mass), uw(shape.spherical),
                 0x7F7FFFFFu, 0x7F7FFFFFu, 0u, 0u}; // 82AE03D0: max velocity / omega FLT_MAX (lfs 0x8206D108), drags 0
    place(b, rows);
    { // the kernel's quaternion convention: the basis must reproduce R_body
        const auto want = mul(model_rotation(rows), shape.principal), got = basis(b.body);
        double err = 0;
        for (std::size_t i = 0; i < 3; ++i) for (std::size_t j = 0; j < 3; ++j) err = std::max(err, std::fabs(want[i][j] - got[i][j]));
        if (err > 1e-3) { b.conjugate = true; place(b, rows); }
    }
    if (asleep) freeze(b);
    const auto up = rows[1];
    std::cout << "DMO_PHYSICS spawn " << name << (asleep ? " (asleep)" : "") << ": mass " << shape.mass << " kg (characteristics " << shape.characteristics << "), group " << shape.group
              << ", material " << fw(shape.material.static_friction) << '/' << fw(shape.material.dynamic_friction) << '/' << fw(shape.material.restitution) << ", "
              << shape.boxes.size() << " hull boxes + " << shape.mesh_bounds << " mesh bounds, " << shape.mesh.size() << " mesh triangles, COM " << shape.com[0] << ',' << shape.com[1] << ',' << shape.com[2]
              << ", inverse inertia " << shape.inverse_inertia[0] << ',' << shape.inverse_inertia[1] << ',' << shape.inverse_inertia[2] << ", at " << rows[3][0] << ','
              << rows[3][1] << ',' << rows[3][2] << " up " << up[0] << ',' << up[1] << ',' << up[2] << (b.conjugate ? " (conjugate quaternion)" : "") << '\n';
    { char* e = nullptr; std::size_t len = 0; if (_dupenv_s(&e, &len, "SKATE3_DMO_RAW") == 0 && e != nullptr) // diagnostic: the hull boxes (body frame)
        for (std::size_t k = 0; k < shape.boxes.size(); ++k) {
            const auto& x = shape.boxes[k];
            std::cout << "DMO_BOX " << name << ' ' << k << " centre " << x.centre[0] << ',' << x.centre[1] << ',' << x.centre[2] << " half " << x.half[0] << ',' << x.half[1] << ',' << x.half[2]
                      << " radius " << x.radius << " axes " << x.axes[0][0] << ',' << x.axes[0][1] << ',' << x.axes[0][2] << ' ' << x.axes[1][0] << ',' << x.axes[1][1] << ',' << x.axes[1][2] << ' '
                      << x.axes[2][0] << ',' << x.axes[2][1] << ',' << x.axes[2][2] << '\n';
        }
      std::free(e); }
    bodies.push_back(std::move(b));
    return true;
}

// 82777E70 (deck_lab.cpp swept_volume_box): the box a world triangle's vertex box is tested against.
inline rs::WorldQueryBox swept_box(const rs::GpInstance& gp, const rs::BodyWords& body, rs::QueryOps q) {
    const float dt = std::bit_cast<float>(0x3C888889u), fat = fw(gp.fatness());
    std::array<float, 3> lo{}, hi{};
    for (unsigned k = 0; k < 3; ++k) {
        rs::VectorWords axis{};
        axis[k] = uw(1.f);
        const auto b = rs::project_gp(gp, axis, true, q);
        lo[k] = fw(b.min[0]) - fat;
        hi[k] = fw(b.max[0]) + fat;
    }
    const float ex = hi[0] - lo[0], ey = hi[1] - lo[1], ez = hi[2] - lo[2];
    const float extent_pad = std::max(std::max(std::fabs(ex - ey), std::fabs(ey - ez)), std::fabs(ez - ex));
    const auto step = [&](std::size_t rate, std::size_t acceleration) {
        float dot = 0.f;
        for (unsigned k = 0; k < 3; ++k) dot += fw(body[rate + k]) * dt * (fw(body[acceleration + k]) * dt * dt);
        const float factor = std::min(std::max(dot, 0.f), 1.f);
        std::array<float, 3> s{};
        for (unsigned k = 0; k < 3; ++k) s[k] = std::fma(fw(body[rate + k]), dt, fw(body[acceleration + k]) * factor * dt * dt);
        return s;
    };
    const auto angular = step(12, 40), linear = step(8, 36);
    const float pad = extent_pad * std::min(std::sqrt(angular[0] * angular[0] + angular[1] * angular[1] + angular[2] * angular[2]), 1.f);
    rs::WorldQueryBox box;
    for (unsigned k = 0; k < 3; ++k) {
        float mn = lo[k] - pad, mx = hi[k] + pad;
        mn = std::min(mn, mn + linear[k]);
        mx = std::max(mx, mx + linear[k]);
        const float c = (mx + mn) * .5f, h = (mx - c) * 1.05f;
        box.minimum[k] = uw(c - h);
        box.maximum[k] = uw(c + h);
    }
    return box;
}
// The body's hull boxes as GP instances (the SkaterAssembly::volumes box layout: centre, axes twice, half extents, radius).
inline std::vector<rs::GpInstance> volumes(const Body& b) {
    std::vector<rs::GpInstance> out;
    const auto R = basis(b.body);
    const V3 p{fw(b.body[4]), fw(b.body[5]), fw(b.body[6])};
    const auto q = rs::reference_query_candidate();
    for (const auto& box : b.shape.boxes) {
        rs::GpInstance gp;
        const auto c = mul(R, box.centre);
        rs::VectorWords centre{}, axis[3]{};
        for (std::size_t k = 0; k < 3; ++k) centre[k] = uw(static_cast<float>(p[k] + c[k]));
        centre[3] = 0x3F800000u;
        for (std::size_t j = 0; j < 3; ++j) { const auto a = mul(R, box.axes[j]); for (std::size_t k = 0; k < 3; ++k) axis[j][k] = uw(static_cast<float>(a[k])); }
        if (box.type == 5u) { // CylinderVolume::CreateGPInstance 82ADB780 (world space)
            rs::cylinder_gp_instance(centre, axis[0], axis[1], axis[2], uw(box.half[0]), uw(box.half[1]), uw(box.radius), 0u, 0u, gp);
            out.push_back(gp);
            continue;
        }
        if (box.type == 2u) { // CapsuleVolume::CreateGPInstance 82AD9B68 (world space: no transform)
            rs::capsule_gp_instance(centre, axis[2], uw(box.half[0]), uw(box.radius), 0u, 0u, nullptr, gp, q);
            out.push_back(gp);
            continue;
        }
        if (box.type == 1u) { // SphereVolume 82ADD860
            out.push_back(rs::sphere_gp_instance(centre, uw(box.radius), 0u, 0u));
            continue;
        }
        for (std::size_t k = 0; k < 3; ++k) gp.words[k] = uw(static_cast<float>(p[k] + c[k]));
        gp.words[3] = 0x3F800000u;
        for (std::size_t j = 0; j < 3; ++j) {
            const auto a = mul(R, box.axes[j]);
            for (std::size_t k = 0; k < 3; ++k) gp.words[4 + 4 * j + k] = gp.words[16 + 4 * j + k] = uw(static_cast<float>(a[k]));
            gp.words[28 + j] = uw(box.half[j]);
        }
        gp.words[32] = uw(box.radius);
        gp.words[35] = 0x03030000u;
        gp.words[36] = static_cast<std::uint32_t>(rs::GpType::box);
        out.push_back(gp);
    }
    return out;
}

inline std::uint64_t total_ticks = 0;
// The island's culling table (InitCullingTable 82765EF0, the port's rows in skater_assembly.cpp): may groups a and b collide?
inline bool groups_allow(std::uint32_t a, std::uint32_t b) {
#if defined(SKATE3_HAS_SKATER_DRIVES)
    return a < 21u && b < 21u && rs::native_collision_groups_allow(a, b);
#else
    (void)a; (void)b; return true; // HOST: the table is part of the skater build
#endif
}
inline rs::WorldQueryBox empty_box() {
    rs::WorldQueryBox r;
    for (std::size_t k = 0; k < 3; ++k) { r.minimum[k] = uw(std::numeric_limits<float>::infinity()); r.maximum[k] = uw(-std::numeric_limits<float>::infinity()); }
    return r;
}
inline rs::WorldQueryBox merged(const rs::WorldQueryBox& a, const rs::WorldQueryBox& b) {
    rs::WorldQueryBox r;
    for (std::size_t k = 0; k < 3; ++k) { r.minimum[k] = uw(std::min(fw(a.minimum[k]), fw(b.minimum[k]))); r.maximum[k] = uw(std::max(fw(a.maximum[k]), fw(b.maximum[k]))); }
    return r;
}
inline bool meet(const rs::WorldQueryBox& a, const rs::WorldQueryBox& b) {
    for (std::size_t k = 0; k < 3; ++k) if (fw(a.maximum[k]) < fw(b.minimum[k]) || fw(b.maximum[k]) < fw(a.minimum[k])) return false;
    return true;
}
// A triangle's vertex box against a box (8277BC58 BE94..BF38, 8277D4A8 D660..D6AC; GP triangle vertices at words 0, 8, 12).
inline bool touches(const rs::WorldQueryBox& box, const rs::GpInstance& t) {
    for (std::size_t k = 0; k < 3; ++k) {
        const float lo = std::min(fw(t.words[k]), std::min(fw(t.words[8 + k]), fw(t.words[12 + k])));
        const float hi = std::max(fw(t.words[k]), std::max(fw(t.words[8 + k]), fw(t.words[12 + k])));
        if (lo > fw(box.maximum[k]) || fw(box.minimum[k]) > hi) return false;
    }
    return true;
}
// rw::math::fpu::GetOrthogonalError<float> 8277B4D0 (RECOVERED, fpu scalar order): P = Mult 8277B5B0 (M, M^T), each element a fused
// chain; per row e = (P_ii - 1)^2 + the off-diagonal squares in the listing's fmadds order; the result e0^2 + (e2^2 + e1^2).
inline float orthogonal_error(const std::array<float, 9>& m) {
    const auto row = [&](std::size_t i, std::size_t j) { // Mult<float>: P_ij = row i . row j, the 8277B5B0 operand order per element
        const float* a = &m[3 * i];
        const float* b = &m[3 * j];
        switch (3 * i + j) {
        case 0: return std::fma(a[0], b[0], std::fma(a[1], b[1], a[2] * b[2]));
        case 1: return std::fma(b[1], a[1], std::fma(a[2], b[2], b[0] * a[0]));
        case 2: return std::fma(b[1], a[1], std::fma(a[2], b[2], b[0] * a[0]));
        case 3: return std::fma(b[0], a[0], std::fma(b[2], a[2], a[1] * b[1]));
        case 4: return std::fma(b[2], a[2], std::fma(a[1], b[1], b[0] * a[0]));
        case 5: return std::fma(b[2], a[2], std::fma(a[1], b[1], b[0] * a[0]));
        case 6: return std::fma(a[0], b[0], std::fma(b[1], a[1], b[2] * a[2]));
        case 7: return std::fma(b[2], a[2], std::fma(b[1], a[1], a[0] * b[0]));
        default: return std::fma(b[2], a[2], std::fma(b[1], a[1], a[0] * b[0]));
        }
    };
    const float p00 = row(0, 0), p01 = row(0, 1), p02 = row(0, 2), p10 = row(1, 0), p11 = row(1, 1), p12 = row(1, 2), p20 = row(2, 0), p21 = row(2, 1), p22 = row(2, 2);
    const float d11 = p11 - 1.f, d22 = p22 - 1.f, d00 = p00 - 1.f;
    const float e2 = std::fma(p20, p20, std::fma(d22, d22, p21 * p21));
    const float e0 = std::fma(d00, d00, std::fma(p02, p02, p01 * p01));
    const float e1 = std::fma(p10, p10, std::fma(p12, p12, d11 * d11));
    return std::fma(e0, e0, std::fma(e2, e2, e1 * e1));
}
// rw::physics::Contact::IsValid 827794B0 (RECOVERED): the points (+0x00 / +0x10), the relative velocity (+0x50), the normal and the two
// tangents (+0x20 / +0x30 / +0x40), restitution and frictions ordered (fcmpu x, x); 0 <= restitution <= 1 (82165A10 / 8231A844),
// dynamic friction >= 0, static >= dynamic; GetOrthogonalError of {normal, t0, t1} within [-2^-16, 2^-16] (822F8F40 / 82098D0C, an
// unordered error fails); two bodies.
inline bool valid(const rs::UncompiledContact& c) {
    const auto& w = c.words;
    for (const std::size_t k : {0u, 1u, 2u, 4u, 5u, 6u, 20u, 21u, 22u, 8u, 9u, 10u, 12u, 13u, 14u, 16u, 17u, 18u, 11u, 19u, 15u})
        if (std::isnan(fw(w[k]))) return false;
    const float res = fw(w[11]), mus = fw(w[15]), mud = fw(w[19]);
    if (!(res >= 0.f && res <= 1.f && mud >= 0.f && mus >= mud)) return false;
    const float error = orthogonal_error({fw(w[8]), fw(w[9]), fw(w[10]), fw(w[12]), fw(w[13]), fw(w[14]), fw(w[16]), fw(w[17]), fw(w[18])});
    if (error > fw(0x37800000u) || !(error >= -fw(0x37800000u))) return false; // 2^-16
    return w[3] != w[7];
}
// The ClusteredMesh entry at the body's transform (GetClusteredMesh 8277D318 keeps the mesh with the entry's part transform) as world
// GP triangles built as the ground's (decoded edges, the profile's normal threshold); rebuilt after a step that moved the body.
inline const std::vector<rs::WorldTriangleInput>& mesh_triangles(Body& b) {
    if (!b.mesh_stale) return b.mesh;
    b.mesh.clear();
    b.mesh_box = empty_box();
    const auto r = rows_of(b);
    const auto q = rs::reference_query_candidate();
    for (std::size_t k = 0; k < b.shape.mesh.size(); ++k) {
        auto t = b.shape.mesh[k];
        for (auto& p : t.points) {
            const auto v = p;
            p = {v.x * r[0][0] + v.y * r[1][0] + v.z * r[2][0] + r[3][0], v.x * r[0][1] + v.y * r[1][1] + v.z * r[2][1] + r[3][1], v.x * r[0][2] + v.y * r[1][2] + v.z * r[2][2] + r[3][2]};
            const float c[3] = {p.x, p.y, p.z};
            for (std::size_t a = 0; a < 3; ++a) {
                b.mesh_box.minimum[a] = uw(std::min(fw(b.mesh_box.minimum[a]), c[a]));
                b.mesh_box.maximum[a] = uw(std::max(fw(b.mesh_box.maximum[a]), c[a]));
            }
        }
        b.mesh.push_back({rs::triangle_gp_instance(rs::build_world_gp_triangle(t, settings.normal_threshold, q.feature), static_cast<std::uint32_t>(k)), t.surface});
    }
    b.mesh_stale = false;
    return b.mesh;
}

// The SkaterPool as the lab gives it (DeckLab::PoolTick): its bodies by reaction id and its live volumes.
struct Lab {
    std::span<const rs::ContactBodyInput> inputs;
    std::span<const rs::WorldMovingVolume> board, skater;
    std::uint32_t board_group{}, skater_group{};
};
// The pool's rows for one step: the three pipelines, then the thaw list (82763B08), all before the solve. The bodies take reaction ids
// base.., the static world world_id. `lab` = null: no SkaterPool (the pool steps alone). out.pool = the DmoGround and DmoDmo rows,
// out.skater = the SkaterDmo rows (deck_lab.cpp orders them in the lab's island).
inline rs::DeckLab::PoolContacts generate(const skate3::CollisionWorld& world, std::uint32_t base, std::uint32_t world_id, const Lab* lab) {
    rs::DeckLab::PoolContacts out;
    std::vector<rs::UncompiledContact>* target = &out.pool;
    const auto q = rs::reference_query_candidate();
    const std::size_t n = bodies.size();
    std::vector<rs::ContactBodyInput> inputs;
    for (std::size_t i = 0; i < n; ++i) {
        bodies[i].body[7] = base + static_cast<std::uint32_t>(i);
        inputs.push_back({bodies[i].body, base + static_cast<std::uint32_t>(i)});
        bodies[i].contacts = 0;
    }
    static const long rows_trace = [] { char* e = nullptr; std::size_t len = 0; long v = 0; if (_dupenv_s(&e, &len, "SKATE3_DMO_ROWS") == 0 && e != nullptr) v = std::atol(e); std::free(e); return v; }(); // diagnostic: the first N rows
    static const long rows_from = [] { char* e = nullptr; std::size_t len = 0; long v = 0; if (_dupenv_s(&e, &len, "SKATE3_DMO_ROWS_FROM") == 0 && e != nullptr) v = std::atol(e); std::free(e); return v; }();
    static long rows_traced = 0;
    const auto keep = [&](const rs::UncompiledContact& c) {
        for (const auto id : {c.words[3], c.words[7]}) if (id >= base && id - base < n) ++bodies[id - base].contacts;
        if (rows_traced < rows_trace && static_cast<long>(total_ticks) >= rows_from) {
            ++rows_traced;
            std::cout << "DMO_ROW step " << total_ticks << " ids " << c.words[3] << '/' << c.words[7] << " a " << fw(c.words[0]) << ',' << fw(c.words[1]) << ',' << fw(c.words[2]) << " b "
                      << fw(c.words[4]) << ',' << fw(c.words[5]) << ',' << fw(c.words[6]) << " n " << fw(c.words[8]) << ',' << fw(c.words[9]) << ',' << fw(c.words[10]) << " tag " << std::hex
                      << c.words[23] << std::dec << " mat " << fw(c.words[15]) << '/' << fw(c.words[19]) << '/' << fw(c.words[11]) << '\n';
        }
        target->push_back(c);
    };
    // The hull boxes (the box entries): GP instances, their 82777E70 boxes, the assembly box = their union (I: the header box 82DC1530 of
    // SerialisedAssembly::Create 82DC3A68 is the union of the box entries' boxes; the mesh entry adds none).
    // HOST (frame rate, 2026-11-11): a frozen body's volumes and boxes are a pure function of its body words, so they are kept from the
    // last step while the body is frozen with identical words (the open world's ~480 sleeping props were rebuilt every tick). Same
    // values as recomputing; the static buffers are indexed by the body's place in `bodies`, checked by key and words.
    static std::vector<std::vector<rs::GpInstance>> gps;
    static std::vector<std::vector<rs::WorldQueryBox>> boxes;
    static std::vector<rs::WorldQueryBox> assembly;
    static std::vector<rs::BodyWords> cached_words;
    static std::vector<std::uint64_t> cached_key;
    static std::vector<char> cached_valid;
    gps.resize(n); boxes.resize(n); assembly.resize(n); cached_words.resize(n); cached_key.resize(n); cached_valid.resize(n, 0);
    for (std::size_t i = 0; i < n; ++i) {
        const auto& b = bodies[i];
        if (cached_valid[i] && frozen(b) && cached_key[i] == b.key && cached_words[i] == b.body) continue;
        gps[i] = volumes(b);
        boxes[i].clear();
        assembly[i] = empty_box();
        for (const auto& gp : gps[i]) { boxes[i].push_back(swept_box(gp, b.body, q)); assembly[i] = merged(assembly[i], boxes[i].back()); }
        cached_key[i] = b.key;
        cached_words[i] = b.body;
        cached_valid[i] = frozen(b) ? 1 : 0;
    }
    std::vector<bool> thaw_list(n, false);
    // 1. DmoGroundCollisionPipeline (worker 8277C5D8 -> 8277BC58): the active bodies' boxes against the world's triangles (the pool's
    //    own triangles left out); a frozen assembly is skipped (8277C748).
    rs::WorldDispatchSettings ws;
    ws.world_body.contact_id = world_id;
    ws.world_body.words[7] = world_id;
    ws.world_body.words[35] = 1;
    ws.world_material = settings.world_material;
    ws.maximum_separating_distance = settings.maximum_separation;
    ws.normal_threshold = settings.normal_threshold;
    // isObject = the DmoGround pipelines' Params applyObjectFixes 1 (InitWorld 82764FE8; Run 827771E8 job +0x59 -> tester +0x3D ->
    // Sk8ComputeContactPoints 8277B720 -> FixUpTriangleResult: flat edges accepted, disabled vertices kept); the skater's is 0.
    ws.fixup = {settings.bend, settings.epsilon, true, settings.face_tolerance, settings.edgeless_tolerance};
    rs::TempContactBuffer buffer;
    buffer.capacity = std::numeric_limits<std::uint32_t>::max();
    buffer.distance_squared_threshold = uw(-1.f);
    buffer.allow_flush = 1;
    buffer.deferred_reduction = 1; // 82763EE0: DmoGround #1 Run r8 = 1 (job +0x2D -> TempContactBuffer +0x328D, 8277C690)
    const rs::ContactSink sink = [&](std::span<const rs::UncompiledContact> records) { for (const auto& c : records) keep(c); };
    // The box entries as moving volumes: padding = VolumeData +112 (82DC4588: kHighFreqOffset 0.05), the part's group and material.
    const auto moving_of = [&](std::size_t i) {
        std::vector<rs::WorldMovingVolume> moving;
        for (std::size_t k = 0; k < gps[i].size(); ++k) {
            rs::WorldMovingVolume v;
            v.gp = gps[i][k];
            v.native_type = static_cast<std::uint32_t>(gps[i][k].type());
            v.group = bodies[i].shape.group;
            v.eligible = 1;
            v.body = i;
            v.material = bodies[i].shape.material;
            v.padding = uw(settings.volume_padding);
            v.query_box = boxes[i][k];
            moving.push_back(v);
        }
        return moving;
    };
    for (std::size_t i = 0; i < n; ++i) {
        auto& b = bodies[i];
        if (frozen(b) || gps[i].empty()) continue;
        const auto moving = moving_of(i);
        std::vector<rs::WorldTriangleInput> triangles;
        const auto& box = assembly[i];
        for (const auto index : world.query_bounds({fw(box.minimum[0]), fw(box.minimum[1]), fw(box.minimum[2])}, {fw(box.maximum[0]), fw(box.maximum[1]), fw(box.maximum[2])})) {
            if (owns(index)) continue;
            const auto& t = world.asset().triangles[index];
            triangles.push_back({rs::triangle_gp_instance(rs::build_world_gp_triangle(t, settings.normal_threshold, q.feature), index), t.surface});
        }
        b.triangles = triangles.size();
        if (!triangles.empty()) {
            const auto r = rs::dispatch_world_triangles_candidate(triangles, moving, inputs, ws, buffer, sink, q);
            if (r.buffer_exhausted) std::cout << "DMO_PHYSICS contact buffer exhausted (" << b.name << ")\n";
            // Diagnostic (SKATE3_DMO_RAW=N lines from step SKATE3_DMO_ROWS_FROM): the rows of every (triangle, box) pair before the
            // buffer's reduction, from a separate unreduced buffer (no effect on the step).
            static const long raw_trace = [] { char* e = nullptr; std::size_t len = 0; long v = 0; if (_dupenv_s(&e, &len, "SKATE3_DMO_RAW") == 0 && e != nullptr) v = std::atol(e); std::free(e); return v; }();
            static long raw_traced = 0;
            if (raw_traced < raw_trace && static_cast<long>(total_ticks) >= rows_from)
                for (const auto& t : triangles) {
                    for (std::size_t k = 0; k < moving.size(); ++k) {
                        rs::TempContactBuffer raw;
                        raw.capacity = std::numeric_limits<std::uint32_t>::max();
                        raw.distance_squared_threshold = uw(-1.f);
                        raw.allow_flush = 1;
                        const rs::ContactSink print = [&](std::span<const rs::UncompiledContact> records) {
                            for (const auto& c : records)
                                if (raw_traced++ < raw_trace)
                                    std::cout << "DMO_RAW step " << total_ticks << " body " << i << " tri " << t.gp.words[33] << " box " << k << " a " << fw(c.words[0]) << ',' << fw(c.words[1]) << ','
                                              << fw(c.words[2]) << " b " << fw(c.words[4]) << ',' << fw(c.words[5]) << ',' << fw(c.words[6]) << " n " << fw(c.words[8]) << ',' << fw(c.words[9]) << ','
                                              << fw(c.words[10]) << " gap " << (fw(c.words[0]) - fw(c.words[4])) * fw(c.words[8]) + (fw(c.words[1]) - fw(c.words[5])) * fw(c.words[9]) + (fw(c.words[2]) - fw(c.words[6])) * fw(c.words[10]) << '\n';
                        };
                        (void)rs::dispatch_world_triangles_candidate(std::span(&t, 1), std::span(&moving[k], 1), inputs, ws, raw, print, q);
                        raw.flush(print, q.feature);
                    }
                }
        }
    }
    buffer.flush(sink, q.feature);
    // 1b. DmoGroundCollisionPipeline #2 (Island +0x55A0, InitWorld 82764FE8: the same Params, groundPool / collection = the World's
    //     TerrainPool World+0x30 (8275D4B0 "TerrainPool"): every committed park terrain piece's own ClusteredMesh, added by 82776238,
    //     the list SkateParkView 827765C0 fuses into the GroundPool mesh of #1). 82763EE0 runs it after #1 with r8 = 0: deferred
    //     reduction off, so its rows are published as generated (no 82779EB0 / 827798F8 reduction). Same worker, gates and dispatch.
    if (terrain_pool) {
        rs::TempContactBuffer terrain;
        terrain.capacity = std::numeric_limits<std::uint32_t>::max();
        terrain.distance_squared_threshold = uw(-1.f);
        terrain.allow_flush = 1;
        terrain.deferred_reduction = 0;
        for (std::size_t i = 0; i < n; ++i) {
            auto& b = bodies[i];
            if (frozen(b) || gps[i].empty()) continue;
            std::vector<skate3::Triangle> pieces;
            terrain_pool(assembly[i], pieces);
            static const bool terrain_trace = [] { char* e = nullptr; std::size_t len = 0; const bool on = _dupenv_s(&e, &len, "SKATE3_DMO_TERRAIN") == 0 && e != nullptr; std::free(e); return on; }();
            const auto before = out.pool.size();
            if (pieces.empty()) { if (terrain_trace) std::cout << "DMO_TERRAIN step " << total_ticks << ' ' << b.name << ": no piece triangles\n"; continue; }
            std::vector<rs::WorldTriangleInput> triangles;
            for (std::size_t k = 0; k < pieces.size(); ++k)
                triangles.push_back({rs::triangle_gp_instance(rs::build_world_gp_triangle(pieces[k], settings.normal_threshold, q.feature), static_cast<std::uint32_t>(k)), pieces[k].surface});
            b.triangles += triangles.size();
            const auto r = rs::dispatch_world_triangles_candidate(triangles, moving_of(i), inputs, ws, terrain, sink, q);
            if (r.buffer_exhausted) std::cout << "DMO_PHYSICS terrain contact buffer exhausted (" << b.name << ")\n";
            if (terrain_trace) std::cout << "DMO_TERRAIN step " << total_ticks << ' ' << b.name << ": " << pieces.size() << " piece triangles, " << r.queried << " pair queries, "
                                         << r.published << " rows (" << out.pool.size() - before << " flushed so far)\n";
        }
        terrain.flush(sink, q.feature);
    }
    // 2. DmoDmoCollisionPipeline (8277AB70 -> 8277A508): the box pairs of two assemblies that are not both frozen; padding 0.05 + 0.05 +
    //    0.15, CombineMaterials (max, max, min), Contact::IsValid. A pair that wrote a row thaws its frozen side(s); a frozen body's
    //    state copy stays 2, so it does not move in this solve (it is active from the next step).
    const rs::FixupSettings fix{settings.bend, settings.epsilon, false, settings.face_tolerance, settings.edgeless_tolerance}; // job ConstantData 0.999 / 0.01 (8277AB70), = the profile's
    const auto limit = uw((settings.volume_padding + settings.volume_padding) + settings.dmo_dmo_padding);
    // HOST (frame rate, 2026-11-11): the pairs (i < j) with at least one awake side (8277AEF8..AF18 skips the both-frozen ones), listed from
    // the awake bodies and sorted, so they are visited in the same i, j order as the full double loop without its n^2 frozen checks.
    std::vector<std::pair<std::size_t, std::size_t>> dmo_pairs;
    for (std::size_t a = 0; a < n; ++a) {
        if (frozen(bodies[a])) continue;
        for (std::size_t j = 0; j < n; ++j) {
            if (j == a) continue;
            if (frozen(bodies[j])) dmo_pairs.emplace_back(std::min(a, j), std::max(a, j));
            else if (a < j) dmo_pairs.emplace_back(a, j);
        }
    }
    std::sort(dmo_pairs.begin(), dmo_pairs.end());
    for (const auto& [i, j] : dmo_pairs) {
            if (!meet(assembly[i], assembly[j]) || !groups_allow(bodies[i].shape.group, bodies[j].shape.group)) continue; // 8277AE98..AFD4
            const auto& ma = bodies[i].shape.material;
            const auto& mb = bodies[j].shape.material;
            const rs::ContactMaterialWords m{fw(ma.static_friction) > fw(mb.static_friction) ? ma.static_friction : mb.static_friction,
                                             fw(ma.dynamic_friction) > fw(mb.dynamic_friction) ? ma.dynamic_friction : mb.dynamic_friction,
                                             fw(mb.restitution) > fw(ma.restitution) ? ma.restitution : mb.restitution};
            bool wrote = false;
            for (std::size_t a = 0; a < gps[i].size(); ++a)
                for (std::size_t c = 0; c < gps[j].size(); ++c) {
                    if (!meet(boxes[i][a], boxes[j][c])) continue;
                    rs::PairQueryRecord record;
                    rs::GpFeatureScratch scratch;
                    const auto result = rs::primitive_pair_query_candidate(gps[i][a], gps[j][c], limit, fix, settings.normal_threshold, record, q, &scratch);
                    for (std::uint32_t k = 0; k < result.native_return; ++k) {
                        rs::VectorWords pa{}, pb{}, normal{};
                        for (std::size_t w = 0; w < 4; ++w) { pa[w] = record.words[12 + 8 * k + w]; pb[w] = record.words[16 + 8 * k + w]; normal[w] = record.words[8 + w]; }
                        const auto contact = rs::generate_world_contact_candidate(pa, pb, normal, inputs[i], inputs[j], m, 0, q.feature);
                        wrote = true;
                        if (valid(contact)) keep(contact);
                    }
                }
            if (wrote) { if (asleep(bodies[i])) thaw_list[i] = true; if (asleep(bodies[j])) thaw_list[j] = true; }
        }
    // 3. SkaterDmoCollisionPipeline (8277DBD0 -> 8277DA38 -> 8277D4A8): the board's and the skater's volumes against each DMO's mesh
    //    triangles. Material = the volume's with friction max(mu, 0), restitution min(res, 0); separation limit 0.5 m on the volume's
    //    velocity (as the ground's); the pair query with bend 0.999 / convexity 0.01 / isObject 0; a frozen DMO's state copy = 4.
    target = &out.skater;
    if (lab) {
        unsigned rows = 0;
        const rs::FixupSettings mesh_fix{uw(settings.skater_dmo[1]), uw(settings.skater_dmo[2]), false, settings.face_tolerance, settings.edgeless_tolerance};
        const std::array<std::pair<std::span<const rs::WorldMovingVolume>, std::uint32_t>, 2> assemblies{{{lab->board, lab->board_group}, {lab->skater, lab->skater_group}}};
        for (const auto& [volumes_of, group] : assemblies) {
            if (volumes_of.empty()) continue;
            auto box = empty_box(); // the SkaterPool assembly's box (I: the union of its volumes' 82777E70 boxes)
            for (const auto& v : volumes_of) box = merged(box, v.query_box);
            for (std::size_t i = 0; i < n; ++i) {
                auto& b = bodies[i];
                if (b.shape.mesh.empty() || !meet(box, assembly[i]) || !groups_allow(group, b.shape.group)) continue; // 8277DBD0: boxes, groups
                if (!groups_allow(volumes_of.front().group, b.shape.group)) continue;                                  // 8277DA38: entry 0's group
                bool wrote = false;
                for (const auto& t : mesh_triangles(b)) {
                    if (!touches(box, t.gp)) continue; // BoxTest<TriangleCache,1> 8277E288 over the assembly's box
                    for (const auto& v : volumes_of) {
                        if (v.native_type == 6u || (!v.eligible && volumes_of.size() != 1)) continue;
                        if (!groups_allow(v.group, b.shape.group) || !touches(v.query_box, t.gp)) continue;
                        const auto& a = lab->inputs[v.body];
                        const rs::ContactMaterialWords material{fw(v.material.static_friction) > 0.f ? v.material.static_friction : 0u,
                                                                fw(v.material.dynamic_friction) > 0.f ? v.material.dynamic_friction : 0u,
                                                                fw(v.material.restitution) >= 0.f ? 0u : v.material.restitution};
                        const auto separation = rs::world_separation_limit_candidate(rs::VectorWords{a.words[8], a.words[9], a.words[10], a.words[11]},
                                                                                     rs::VectorWords{t.gp.words[4], t.gp.words[5], t.gp.words[6], t.gp.words[7]}, v.padding,
                                                                                     uw(settings.skater_dmo[0]), q.feature);
                        rs::PairQueryRecord pairs;
                        auto scratch = v.scratch;
                        const auto r = rs::world_pair_query_candidate(v.gp, t.gp, separation, mesh_fix, settings.normal_threshold, pairs, q, &scratch);
                        for (std::uint32_t k = 0; k < r.native_return && rows < settings.skater_dmo_rows; ++k) {
                            rs::VectorWords pa{}, pb{}, normal{};
                            for (std::size_t w = 0; w < 4; ++w) { pa[w] = pairs.words[12 + 8 * k + w]; pb[w] = pairs.words[16 + 8 * k + w]; normal[w] = pairs.words[8 + w]; }
                            auto contact = rs::generate_world_contact_candidate(pa, pb, normal, a, inputs[i], material, (v.tag << 16) | t.packed_surface, q.feature);
                            if (asleep(b)) contact.words[47] = 4u; // contact +188
                            ++rows;
                            wrote = true;
                            if (valid(contact)) keep(contact);
                        }
                    }
                }
                if (wrote && asleep(b)) thaw_list[i] = true;
            }
        }
    }
    // 4. The thaw list (82763B08 -> Part::Activate 82ADF7B8 on each part), before the islands and the solver.
    static unsigned wake_logs = 0;
    for (std::size_t i = 0; i < n; ++i)
        if (thaw_list[i]) {
            thaw(bodies[i]);
            bodies[i].ticks = 0;
            if (++wake_logs <= 40u || wake_logs % 100u == 0u)
                std::cout << "DMO_PHYSICS woke " << bodies[i].name << " (wake " << bodies[i].wakes << ", " << bodies[i].contacts << " rows this step"
                          << (lab ? ", SkaterPool in the step" : "") << ")\n";
        }
    return out;
}

// DynamicUpdate 82AE6590 of the active bodies (DynamicUpdateJob 82DC30D0), then FreezeIfNecessary 82DC3130 (at most 100 a step) and the
// y < -50 reset (82C53EF8 -> ResetDynamicObject; PROVISIONAL: back to the spawn matrix, frozen).
inline void finish(std::span<rs::ReactionWords> reactions) {
    ++total_ticks;
    static const bool every = [] { char* e = nullptr; std::size_t len = 0; const bool on = _dupenv_s(&e, &len, "SKATE3_DMO_TRACE") == 0 && e != nullptr; std::free(e); return on; }(); // diagnostic: every tick
    static unsigned sleep_logs = 0;
    unsigned frozen_now = 0;
    for (std::size_t i = 0; i < bodies.size() && i < reactions.size(); ++i) {
        auto& b = bodies[i];
        if (frozen(b)) continue;
        rs::dynamic_update_candidate(b.body, reactions[i], settings.simulation, b.inertia, rs::reference_body_candidate());
        ++b.ticks;
        // A body stays awake while its rows never let the energy reach MinEnergy (TU3 as well, entry_exit.md 5.14); the DMOPool line
        // batches (82764AB0 flag 2) see it where each step left it: `moves` tells the host to move its line-query triangles.
        ++b.moves;
        b.mesh_stale = true;
        bool finite = true;
        for (std::size_t k = 0; k < 15; ++k) if (k != 3 && k != 7 && k != 11 && !std::isfinite(fw(b.body[k]))) finite = false;
        const auto rows = rows_of(b);
        const bool reset = !finite || rows[3][1] < -50.f;
        const bool cooled = !reset && b.body[43] >= settings.freeze_frames; // FreezeIfNecessary: cool counter (+0xAC) >= numFramesBeforeFreezing
        const bool freezing = cooled && frozen_now < 100u;
        if (b.ticks % 30u == 0u || every || reset || (freezing && (++sleep_logs <= 40u || sleep_logs % 100u == 0u))) {
            const float v = std::sqrt(fw(b.body[8]) * fw(b.body[8]) + fw(b.body[9]) * fw(b.body[9]) + fw(b.body[10]) * fw(b.body[10]));
            const float w = std::sqrt(fw(b.body[12]) * fw(b.body[12]) + fw(b.body[13]) * fw(b.body[13]) + fw(b.body[14]) * fw(b.body[14]));
            std::cout << "DMO_PHYSICS " << (reset ? "reset " : cooled ? "asleep " : "tick ") << b.name << " t " << b.ticks
                      << ": origin " << rows[3][0] << ',' << rows[3][1] << ',' << rows[3][2] << " up " << rows[1][0] << ',' << rows[1][1] << ',' << rows[1][2] << ", |v| " << v
                      << " |w| " << w << ", energy " << fw(b.body[39]) << ", rows " << b.contacts << " (" << b.triangles << " triangles queried), cool " << b.body[43]
                      << ", wakes " << b.wakes;
            if (freezing || reset) {
                const float turn = std::acos(std::clamp(rows[1][0] * b.spawn[1][0] + rows[1][1] * b.spawn[1][1] + rows[1][2] * b.spawn[1][2], -1.f, 1.f)) * 57.2957795f;
                const float tilt = std::acos(std::clamp(rows[1][1], -1.f, 1.f)) * 57.2957795f;
                std::cout << ", fell " << b.spawn[3][1] - rows[3][1] << " m, up turned " << turn << " deg from the spawn, " << tilt << " deg from upright";
            }
            std::cout << '\n';
        }
        if (reset) {
            place(b, b.spawn);
            freeze(b);
            b.mesh_stale = true;
            events.push_back({b.key, b.spawn, true});
            continue;
        }
        if (freezing) {
            ++frozen_now;
            freeze(b);
            events.push_back({b.key, rows, false});
        }
    }
}

// The pool as the DeckLab's BodyPool (deck_lab.hpp): DeckLab::tick solves the islands (a prop reached by a SkaterDmo row in the lab's
// loop, the others on their own, all with the lab's iterations = m_MaxIteration 50), and its bodies are integrated after the lab's.
class LabPool final : public rs::DeckLab::BodyPool {
public:
    std::size_t size() const override { return settings.ready ? bodies.size() : 0u; }
    bool owns_triangle(std::uint32_t index) const override { return owns(index); }
    rs::DeckLab::PoolContacts contacts(const rs::DeckLab::PoolTick& t) override {
        const Lab lab{t.inputs, t.board, t.skater, t.board_group, t.skater_group};
        const skate3::viewer::frame_profile::Scope profile(skate3::viewer::frame_profile::pool_contacts);
        upright_drives(); // ==== object dropper ==== this tick's DynamicObject updates before the physics step
        return generate(t.world, t.base, t.world_id, &lab);
    }
    void integrate(std::span<rs::ReactionWords> reactions) override { finish(reactions); ++lab_steps; }
    std::vector<rs::BodyWords> body_words() const override { std::vector<rs::BodyWords> out; for (const auto& b : bodies) out.push_back(b.body); return out; }
    std::vector<std::uint32_t> groups() const override { std::vector<std::uint32_t> out; for (const auto& b : bodies) out.push_back(b.shape.group); return out; }
};
inline LabPool lab_pool;

// One 1/60 s step of the pool alone (no lab tick: the editors, a paused skater): the DMO pipelines, the Horus passes with m_MaxIteration
// (50: Step_UpdatePrePhysics1 82763E00 writes it every frame in the offline mode 3; one loop = the islands solved one after another, as
// they share no dynamic body), DynamicUpdate, FreezeIfNecessary. Nothing runs while every body is frozen.
inline void step(const skate3::CollisionWorld& world) {
    if (settings.ready) upright_drives(); // ==== object dropper ==== (the Upright drive wakes its body)
    if (bodies.empty() || !settings.ready || std::all_of(bodies.begin(), bodies.end(), [](const Body& b) { return frozen(b); })) return;
    const auto n = static_cast<std::uint32_t>(bodies.size());
    const auto rows = generate(world, 0u, n, nullptr).pool;
    std::vector<rs::ContactConstraint> constraints;
    for (const auto& c : rows) {
        rs::ContactConstraint out;
        out.reaction_a = c.words[27];
        out.reaction_b = c.words[31];
        if (rs::build_contact_candidate(c, settings.simulation[40], out.words, rs::reference_contact_build_candidate())) constraints.push_back(out);
    }
    std::vector<rs::ReactionWords> reactions(n + 1u);
    for (unsigned it = 0; it < settings.iterations; ++it) rs::solve_contact_pass(constraints, reactions, rs::reference_contact_candidate());
    finish(std::span(reactions).first(n));
}
} // namespace dmo_physics
