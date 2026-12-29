#pragma once
#include "skate3/world_contacts.hpp"
#include "skate3/collision.hpp"
#include "skate3/board_records.hpp"
#include "skate3/ground_jump.hpp"
#include "skate3/hook_drive.hpp"
#if defined(SKATE3_HAS_SKATER_DRIVES)
#include "skate3/skater_assembly.hpp"
#endif
namespace skate3::research {
struct DeckChildInput { bool enabled{}; GpInstance local; };
// S3DECK03: raw retail Attribulator layouts for the ollie pop (82D93618).
// physics_jump/default (460 B, placed into the toolkit cache by 82D94C10) and
// physics_mode easy/normal/hardcore/motorized/test (112 B each).
struct BoardJumpData {
    PhysicsJumpLayout physics_jump{};
    std::array<std::array<std::uint32_t, 28>, 5> modes{};
    // S3DECK04: raw anim_motion/"jumping" layout (slot-292 settings, INFERRED).
    std::optional<std::array<std::uint32_t, 490>> anim_motion_jumping;
};
inline constexpr const char* physics_mode_keys[5] = {"easy", "normal", "hardcore", "motorized", "test"};
struct DeckProfile {
    InertiaWords inertia{};
    SimulationWords simulation{};
    ContactMaterialWords material;
    std::vector<DeckChildInput> children;
    std::uint32_t padding{},maximum_separation{},normal_threshold{},bend{},epsilon{},face_tolerance{},edgeless_tolerance{};
    ContactMaterialWords world_material;
    std::uint32_t iterations{};
    std::optional<BoardSettings> board;
    std::optional<BoardJumpData> jump;
};
DeckProfile read_deck_profile(const std::filesystem::path&);
// AddWorldForce 82C03F98 arithmetic on one body's words (skate-core
// point_force.rs accumulate_point_force, identity basis): force acceleration
// 36..38, torque acceleration 40..42, cool-down 43; position 4..6 and the packed
// world inverse inertia 28..34 are read. `inverse_mass_word` is the inertia word 4.
void accumulate_world_force(BodyWords& body,std::uint32_t inverse_mass_word,Vec3 force,Vec3 point);
// V1 profiles simulate a free deck; V2 profiles simulate all seven board bodies.
// Host scheduling and conservative broadphase are diagnostic;
// all contacts, compilation, iterations and integration use explicit candidates.
class DeckLab {
public:
    explicit DeckLab(DeckProfile);
    void reset(Vec3 position,Vec3 velocity={},Vec3 angular_velocity={});
    void tick(const CollisionWorld&);
    bool debug_actor_world_contacts=false; // ==== skate3-phys ==== diagnostic: ACTOR_WORLD lines (the part's GP when it touches the world)
    bool host_volume_box=false; // ==== skate3-phys ==== diagnostic: the old HOST per-volume query box instead of 82777E70
#if defined(SKATE3_HAS_SKATER_DRIVES)
    void attach_skater(SkaterAssembly);
    SkaterAssembly* skater(){return skater_?&*skater_:nullptr;}
    const SkaterAssembly* skater()const{return skater_?&*skater_:nullptr;}
#endif
    struct SolveDebug{std::size_t contacts{},joints{},drives{},reactions{};};
    SolveDebug last_solve()const{return last_solve_;}
    const BodyWords& body()const{return bodies_[deck_index_];}
    std::span<const BodyWords> bodies()const{return std::span(bodies_).first(body_count_);}
    bool full_board()const{return body_count_==7;}
    void set_truck_targets(std::array<std::uint32_t,2> targets){truck_targets_=targets;}
    std::vector<GpInstance> volumes()const;
    std::vector<std::size_t> volume_bodies()const; // host debug bindings, same order as volumes()
    std::uint64_t ticks()const{return ticks_;} // since the last reset: a respawn or a teleport starts it over
    std::uint64_t total_ticks()const{return total_ticks_;} // of the lab's whole life
    std::uint64_t contacts()const{return contacts_;}
    // Diagnostics only: the uncompiled rows produced on the last tick
    // (row 0 point A, row 1 point B, row 2 normal), in publication order.
    struct ContactDebug{Vec3 a,b,normal;std::size_t body_a{},body_b{};};
    const std::vector<ContactDebug>& last_contacts()const{return last_contacts_;}
    // Explicit HOST TEST INPUT (not recovered pushing/steering): adds to the
    // body's linear velocity words before the next tick.
    void add_velocity(Vec3 delta);
    // 82C04270 (board_animation.rs target_velocity caller): KnownAir writes the same
    // XYZ linear velocity into every board body, leaving W and angular rates alone.
    void set_linear_velocity(Vec3 velocity);
    float timestep()const;
    float update_frequency()const; // simulation frequency word (A4), the integrator's drag base
    // force_queue.rs total_body_mass over the board bodies' inverse masses
    // (BoardToolkit total mass, Processed2660).
    float total_body_mass()const;
    // AddWorldForce 82C03F98 (grind forces, skate-game grind/board.rs): the
    // immediate deck accumulator, no queue/tag/force-point offset. The force
    // acceleration (force x inverse mass) and the torque acceleration (world
    // inverse inertia x (point - deck position) x force, native fused order)
    // are added to body words 36..38 / 40..42 and the cool-down word 43 is
    // cleared; the next tick() integrates and resets them.
    void add_deck_world_force(Vec3 force,Vec3 point);
    // Inertia angular drag word of one board body (already scaled by 822F860C):
    // grind Enter/Exit deck drag (82D3F318 / 82D3F430) and wheel spin
    // (82D3F710 / 82D3F7D0).
    void set_angular_drag(std::size_t body,float drag);
    float angular_drag(std::size_t body)const;
    // Grind materials (GrindMaterialsManager::Update 82D89DC0, skate-game grind_materials.rs):
    // while set, the wheel, truck and deck contact materials are the grind
    // triplets (82D89EA8..9F48: Board+8316 / 8328 / 8340, all 0.0, written by
    // SkateboardBody::Init 82C09084..90A4 from 82165A10); otherwise the standard
    // ones (82C090C0: Board+8280 / 8292 / 8304, group 4).
    void set_grind_materials(bool grind){grind_materials_=grind;}
    bool grind_materials()const{return grind_materials_;}
    // ---- Wipeout (skate-game physics/wipeout_states lifecycle.rs, Enter 82D3B5E8 / Exit 82D3B990) ----
    // Board collision group (BoardRuntime::set_collision_group): 4 riding, 7 while the
    // wipeout owner has the board. The skater's group is SkaterAssembly::assembly_group;
    // the native table (native_collision_groups_allow) gates board/skater pairs with both.
    void set_collision_group(std::uint32_t group){board_group_=group;}
    std::uint32_t collision_group()const{return board_group_;}
    // Enter: wheel, truck and deck materials = physics_wipeout SkateboardFriction /
    // SkateboardRestitution (all three parts); nullopt (Exit) restores the part materials.
    void set_board_material_override(std::optional<ContactMaterialWords> material){board_material_override_=material;}
    const std::optional<ContactMaterialWords>& board_material_override()const{return board_material_override_;}
    // The compiled contact rows after the last tick's iterations (64 words each, the
    // solver's accumulated impulse in words 20..23), for the post-physics reports
    // (contact_feedback board_reports.rs / skeleton_feedback.rs collect). Row words 31 / 43
    // hold the reaction ids: board parts 0..6, hook 7, skater actor_base + part,
    // targets target_base + i, the static world world_id.
    // ==== living world ==== the external capsules follow the world: external_base + i, their bodies and groups.
    // ==== Party Play ==== external_velocities: each external body's linear velocity after the solve (its reaction through the body
    // update): the push the owner otherwise drops (a simulated waiting player takes it, tools/deck_viewer/party_ghost_body.hpp).
    struct SolvedContacts{std::vector<std::array<std::uint32_t,64>> rows;std::size_t actor_base{},target_base{},world_id{};
        std::size_t external_base{};std::vector<BodyWords> external_bodies;std::vector<std::uint32_t> external_groups;std::vector<Vec3> external_velocities;
        std::size_t pool_base{};std::vector<BodyWords> pool_bodies;std::vector<std::uint32_t> pool_groups;}; // ==== DMO physics ==== the body pool (ids pool_base..), words before integration
    // ==== DMO physics ==== (viewer/examples/dmo_physics.hpp; research/park_editor/entry_exit.md 5.12) the rigid bodies of another pool
    // stepped in THIS simulation. TU3 runs one rw::physics simulation for the SkaterPool (skater and board assemblies) and the DMOPool
    // (Island::InitWorld 82764FE8: SkaterDmoCollisionPipeline -> SkaterDMOCollisionJob 8277DBD0, DmoDmo / DmoGround pipelines), thaws the
    // assemblies the pipelines touched before the solve (82763B08 -> rw::physics::Part::Activate 82ADF7B8) and freezes after it
    // (FreezeIfNecessary 82DC3130). tick() leaves the pool's own triangles out of the lab's world queries (owns_triangle), asks the pool
    // for its contacts after the lab's own (reaction ids pool_base.. after the external capsules) and lets it integrate after the lab's
    // bodies. A null or empty pool changes nothing.
    // The solve (RECOVERED, entry_exit.md 5.14): TU3 solves the simulation per island (PartitionAssembliesInIslands 82DC3820 /
    // CreateSimulationIslandTables 82AE5358 / HorusPipelineIslandUsingIndirectJacobians 82AE30F0), every island with the one m_MaxIteration
    // (Step_UpdatePrePhysics1 82763E00: 50 in the offline mode 3 = the lab's profile iterations). A pool body joins the lab's island only
    // through a SkaterDmo row (or a DMO-DMO row to such a body); the other pool rows are solved on their own after the lab's loop, so the
    // lab's solve is unchanged by them. In the lab's island the rows follow the pipelines' kick order (I: 82763EE0 DmoGround / DmoDmo
    // before 827641A0 SkaterGround, SkaterDmo, SkaterSkater; mode 3 appends every job's rows to SimulationManager::mContactCache through
    // its atomic counter): the pool rows, the lab's ground rows, the SkaterDmo rows, the rest of the lab's rows.
    struct PoolTick{const CollisionWorld& world;std::span<const ContactBodyInput> inputs;  // the lab's bodies by reaction id (0..world id)
        std::span<const WorldMovingVolume> board,skater;                                 // the SkaterPool's live volumes (bodies = reaction ids)
        std::uint32_t board_group{},skater_group{},base{},world_id{};QueryOps q;const DeckProfile& profile;};
    struct PoolContacts{std::vector<UncompiledContact> pool,skater;}; // the DMO pipelines' rows (ground, DMO-DMO); the SkaterDmo rows
    class BodyPool{public:virtual ~BodyPool()=default;
        virtual std::size_t size()const=0;                                     // bodies: reaction ids base .. base + size - 1
        virtual bool owns_triangle(std::uint32_t index)const=0;                // a collision-world triangle that belongs to a pool body
        virtual PoolContacts contacts(const PoolTick&)=0;                      // after the lab's contacts (and the thaw)
        virtual void integrate(std::span<ReactionWords> reactions)=0;          // after the lab's integration
        virtual std::vector<BodyWords> body_words()const=0;
        virtual std::vector<std::uint32_t> groups()const=0;};
    void set_body_pool(BodyPool* pool){pool_=pool;}
    std::size_t pool_rejected()const{return pool_rejected_;} // pool rows the contact builder rejected on the last tick
    const SolvedContacts& solved_contacts()const{return solved_;}
    // ==== living world ==== Moving capsules the board and the skater collide with: the living-world pedestrians'
    // skater collision bodies (TU3 cLWPedestrianCollision::InitCollisionBodies 82E268C8: one capsule assembly per
    // pedestrian in collision group 11, which the native table pairs with the board groups 4 / 7 and the skater
    // groups 5..7). Each takes part in the solve as a dynamic body of its own mass, so it gives way a little.
    // HOST: TU3 drives each part's velocity to its animation target every frame (82E0DE60) and integrates it; here
    // the owner places them once per frame, they move on at their velocity between ticks, the solve's push on them
    // is dropped, their contact material is the world's and the pairs are culled by boxes (no native broadphase).
    struct ExternalCapsule{Vec3 a{},b{};float radius{},mass{};Vec3 velocity{};std::uint32_t group{11};};
    // A box body: a living-world vehicle's skater collision body (TU3 cLWVehicleCollision::InitCollisionBodies 82C37458,
    // one body of collision group 8; LWVehicleModel::CreateFromMesh 82C37018 gives it a box of half the model's
    // dimensions, mass 500 kg/m^3 x its volume, FillWorldCollisionMasses 82C37630). Its centre, unit axes and the half
    // extents along them. HOST as the capsules: placed by the owner, moved on at its velocity, the solve's push dropped.
    struct ExternalBox{Vec3 centre{},x{1.f,0.f,0.f},y{0.f,1.f,0.f},z{0.f,0.f,1.f},half{};float mass{};Vec3 velocity{};std::uint32_t group{8};};
    void set_external_capsules(const std::vector<ExternalCapsule>& capsules){set_external_shapes(capsules,{});}
    // The capsules, then the boxes: external_touches() has one entry per shape in that order (every shape given must have
    // a positive size and mass, or the entries after it shift).
    void set_external_shapes(const std::vector<ExternalCapsule>&,const std::vector<ExternalBox>&);
    std::size_t external_count()const{return external_.size();}
    // Per capsule, since the last set_external_capsules: a contact row with a board volume / a skater part was built.
    struct ExternalTouch{bool board{},skater{};};
    const std::vector<ExternalTouch>& external_touches()const{return external_touches_;}

    // --- Hook drive (82C0D330) and ollie pop (82D93618/82C04168) ---
    // Present on full boards when the private hook/jump transcriptions exist.
    // The hook is a static target body (not integrated), drive body A, with
    // the deck as body B; it is appended after the two truck drives.
    bool has_hook()const{return hook_.has_value();}
    const HookDrive& hook()const{return hook_->drive;}
    const BodyWords& hook_body()const{return hook_->body;}
    // Explicit target pose for the hook body: the animated board target.
    // HOST INPUT until the animation system is recovered.
    // Pose = basis columns 0..2 and position (word 3 of each ignored).
    void set_hook_target(const VectorWords& orientation_xyzw,const BoardPose& pose);
    void hook_enable_animation_soft();  // 82C04708
    void enter_air();                   // air enter: 82C05658 hook angular-only
    void enter_ground();                // ground enter: inline 82D375D0 disable
    // ==== plants ==== Boneless Enter 82D4C900: animated, linear words (Globals12/912 HardDrive) then 82C0D5C0 angular soft.
    void hook_enable_linear_and_angular_soft(const std::array<std::uint32_t,4>& linear);
    // 82D33E30 jump branch: 82D93618; if active, 82C04168 on all seven parts
    // and linear drag 0 (82D9CD60). Returns the JumpInfo words.
    GroundJumpWords launch_jump(const GroundJumpInputs&);
    // HOST: restores the linear drag saved by the last launch. The ground
    // state's own drag owner is not recovered.
    void restore_linear_drag();
    // Toolkit-cache settings and a physics_mode layout from an S3DECK03 profile.
    GroundJumpInputs jump_inputs(std::size_t mode_index)const;

    // --- Ground riding services (skate-core physics/force_queue.rs, point_force.rs,
    // deck_angular_correction.rs, riding/grounded/drag.rs; TU3 addresses below) ---
    // One queued board force (append 82C03EF0). The tag is attribution only;
    // every record acts on the deck at point_body (+ DeckForceYOffset in Y).
    struct QueuedPointForce{std::uint32_t tag{};Vec3 force_world{},point_body{};};
    static constexpr std::size_t force_capacity=21;
    // Returns false (record dropped) when 21 records are already queued.
    bool queue_force(const QueuedPointForce&);
    // GeneralUpdate 82C02360: cleared once per frame before the states queue
    // this tick's forces; tick() consumes the queue (82C03718) without clearing it.
    void clear_forces(){force_count_=0;}
    std::span<const QueuedPointForce> forces()const{return std::span(forces_).first(force_count_);}
    // physicsdeck "debug" DeckForceYOffset (the consumer 82C037EC adds it to each point's Y;
    // stock 0, ground_riding.hpp Settings::deck_force_y_offset).
    void set_force_point_y_offset(float offset){force_point_y_offset_=offset;}
    // 82C07000: angular displacement limited against the displacement the deck's
    // angular velocity already supplies along that axis (ApplyAngularTarget).
    void apply_angular_target(Vec3 displacement);
    // 82C075B8: angular displacement -> deck torque accumulator through the
    // inverse / world inverse-inertia pair and the fixed 1/60 step.
    void apply_angular_displacement(Vec3 displacement);
    // Ground board update 82D389DC..82D38C98: fixed local-Y torque on the deck.
    void apply_ground_body_torque();
    // Body::SetLinearDrag 82D9CD60 on all seven parts: drag x 822F860C (59.999996).
    void set_linear_drag(float drag);
    // Direct inertia drag word for every part (Ground Exit 82D37B20 writes 0.0).
    void set_linear_drag_coefficient(float coefficient);
    // SetStandard 82C03AF8 (Ground Enter): the deck's angular drag coefficient.
    void set_deck_angular_drag(float coefficient);
    // 82C06F58: alternating-pair sum of the seven body masses (BoardToolkit mass).
    float total_mass()const;
    // Board part linear velocity (velocity words of body `part`, W preserved).
    Vec3 part_linear_velocity(std::size_t part)const;
    void set_part_linear_velocity(std::size_t part,Vec3 velocity);
    void set_deck_angular_velocity(Vec3 angular);
    // Base truck drive-frame translations (SkateboardBody 7712+48 / 7776+48).
    std::array<Vec3,2> truck_base_translations()const;
    // Wheel contact material (Ground SetWheelMaterials: the selected surface's
    // wheel friction; Exit restores the standard material of the profile).
    void set_wheel_material(const ContactMaterialWords&);
    ContactMaterialWords standard_wheel_material()const{return standard_wheel_material_;}

    // ==== offboard (tools/deck_viewer/offboard_owner.hpp: the SkateboardController effects,
    // skate-game physics/offboard/board_possession.rs, and its hand drives 82D74FD8) ====
    // Live board volume flags (board_possession.rs VolumeFlags / LiveState::volume_enabled and
    // publish_volumes): a disabled deck / truck / wheel volume (or deck child) takes no part in the
    // world queries or the board / skater pairs. Default: every authored volume enabled.
    void set_volume_flags(bool deck,bool trucks,bool wheels,const std::vector<bool>& deck_children);
    // HookDriveState::disable_linear: the linear half (0,0,0,2); the angular half and animated flag survive.
    void hook_disable_linear();
    // Direct board body access for the possession effects (rates.linear_velocity, torque
    // accumulator 40..42 / cool-down 43, angular velocity 12..14, packed world inverse inertia).
    BodyWords& board_body(std::size_t index){if(index>=body_count_)throw std::out_of_range("Board body");return bodies_[index];}
    // The board body's inertia words (BoardRuntime::set_transform / board_pose.rs set_part_transform
    // reads the inverse tensor 0..2 and the inverse mass 4).
    const InertiaWords& board_inertia(std::size_t index)const{if(index>=body_count_)throw std::out_of_range("Board body");return inertias_[index];}
    // The hook target body (BoardRuntime::set_transform moves it with the board).
    BodyWords& hook_body_words(){if(!hook_)throw std::logic_error("No hook drive on this lab");return hook_->body;}
    // The two persistent possession hand drives (82D74FD8, AddDrive body A = skater part 3 / 7, body B
    // = the deck): frames {child quaternion, translation, parent quaternion, translation} (normalized,
    // 82763BC4) and the {linear, angular} {spring | max velocity, damping, strength, type} words. Built
    // after the skater drives when (deck state | hand state) & 4.
    struct HandDrive{std::array<std::uint32_t,16> frames{};std::array<std::uint32_t,8> dynamics{};unsigned skater_part{};};
    void set_hand_drives(const std::array<std::optional<HandDrive>,2>& drives){hand_drives_=drives;}
    // ==== end offboard ====
private:
    struct ExternalBody{BodyWords body{};InertiaWords inertia{};std::uint32_t half{},radius{},group{};bool box{};std::array<std::uint32_t,3> extents{};}; // ==== living world ====
    std::vector<ExternalBody> external_;std::vector<ExternalTouch> external_touches_; // ==== living world ====
    BodyPool* pool_{};std::size_t pool_rejected_{}; // ==== DMO physics ====
    std::array<std::optional<HandDrive>,2> hand_drives_{}; // ==== offboard ====
    bool volume_override_{},volume_deck_{true},volume_trucks_{true},volume_wheels_{true};std::vector<bool> volume_deck_children_; // ==== offboard ====
    bool child_enabled(std::size_t child)const;       // ==== offboard ====
    bool part_volume_enabled(std::size_t part)const;  // ==== offboard ====
#if defined(SKATE3_HAS_SKATER_DRIVES)
    std::optional<SkaterAssembly> skater_;
#endif
    SolveDebug last_solve_;
    struct HookState{HookDrive drive;BodyWords body{};};
    std::optional<HookState> hook_;
    std::array<std::uint32_t,7> saved_drag_{};
    bool drag_saved_{};
    bool grind_materials_{};
    std::uint32_t board_group_{4};
    std::optional<ContactMaterialWords> board_material_override_;
    SolvedContacts solved_;
    DeckProfile profile_;
    std::array<BodyWords,7> bodies_{};
    std::array<InertiaWords,7> inertias_{};
    std::optional<BoardRecords> board_;
    std::size_t deck_index_{},body_count_{1};
    std::array<std::uint32_t,2> truck_targets_{};
    std::uint64_t ticks_{},total_ticks_{},contacts_{};
    std::vector<ContactDebug> last_contacts_;
    std::array<QueuedPointForce,force_capacity> forces_{};
    std::size_t force_count_{};
    float force_point_y_offset_{};
    ContactMaterialWords standard_wheel_material_{};
    void apply_deck_forces();
};
// The body services behind the DeckLab APIs, on raw body words (exposed for the
// Rust-reference test): 82C03718/82C037DC queue consumer (records in order,
// inverse mass of the deck, the DeckForceYOffset), 82C07000, 82C075B8, the
// 82D389DC ground torque and 82C06F58's mass sum.
void apply_point_forces(BodyWords& deck,float inverse_mass,std::span<const DeckLab::QueuedPointForce> records,float y_offset);
void apply_limited_displacement(BodyWords& body,Vec3 requested);
void apply_angular_displacement(BodyWords& body,Vec3 displacement);
void apply_ground_body_torque(BodyWords& body);
float total_body_mass(std::span<const float> inverse_masses);
}
