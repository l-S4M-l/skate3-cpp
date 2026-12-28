#include "skate3/deck_lab.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/body_update.hpp"
#include "skate3/joint_builder.hpp"
#include "feature_vmx.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <fstream>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <limits>
namespace skate3::research {
namespace {
using namespace vmx;
V load(const auto& a,std::size_t n){return {a[n],a[n+1],a[n+2],a[n+3]};}
void store(auto& a,std::size_t n,V v){std::copy(v.begin(),v.end(),a.begin()+n);}
Vec3 xyz(V v){return {f(v[0]),f(v[1]),f(v[2])};}
V vec(Vec3 v,float w=0){return {u(v.x),u(v.y),u(v.z),u(w)};}
// ==== skate3-phys ==== 82777E70 (the Skate 2 port's vendor board_world/broadphase.rs volume_query_bounds, RECOVERED
// there; constants checked here against the TU3 listing: the 1/60 at data 820849C8, the centre/half rescale at the
// end): the box every world triangle's unpadded vertex box is tested against before the pair query (8277BC58
// BE94..BF38). The primitive's bounds (shape plus its radius / fatness only: no +112 padding, no separation term),
// padded by the largest extent difference times min(|angular step|, 1), unioned with itself moved by the linear step,
// then scaled 1.05 (data 821659FC) about its centre. Body +32 / +48 / +144 / +160 = words 8 / 12 / 36 / 40.
// Replaces the HOST box (shape bounds +- (radius + MaximumSeparatingDistance 0.5 m)), which let triangles up to
// ~0.6 m away into the pair query: its speculative contacts (points inside the volume, a few cm "deep") are what
// stopped the board at the bent end of the University handrails (research/SKATE3_PHYS_REPORT.md G7).
WorldQueryBox swept_volume_box(const GpInstance& gp,const BodyWords& body,QueryOps q){
    const float dt=std::bit_cast<float>(0x3C888889u),fat=f(gp.fatness());
    std::array<float,3> lo{},hi{};
    for(unsigned k=0;k<3;++k){V axis{};axis[k]=u(1.f);const auto b=project_gp(gp,axis,true,q);lo[k]=f(b.min[0])-fat;hi[k]=f(b.max[0])+fat;}
    const float ex=hi[0]-lo[0],ey=hi[1]-lo[1],ez=hi[2]-lo[2];
    const float extent_pad=std::max(std::max(std::fabs(ex-ey),std::fabs(ey-ez)),std::fabs(ez-ex));
    const auto step=[&](std::size_t rate,std::size_t acceleration){ // rate*dt + clamp(dot(rate*dt, accel*dt^2), 0, 1)*accel*dt^2
        float dot=0.f;for(unsigned k=0;k<3;++k)dot+=f(body[rate+k])*dt*(f(body[acceleration+k])*dt*dt);
        const float factor=std::min(std::max(dot,0.f),1.f);std::array<float,3> s{};
        for(unsigned k=0;k<3;++k)s[k]=std::fma(f(body[rate+k]),dt,f(body[acceleration+k])*factor*dt*dt);return s;};
    const auto angular=step(12,40),linear=step(8,36);
    const float pad=extent_pad*std::min(std::sqrt(angular[0]*angular[0]+angular[1]*angular[1]+angular[2]*angular[2]),1.f);
    WorldQueryBox box;
    for(unsigned k=0;k<3;++k){float mn=lo[k]-pad,mx=hi[k]+pad;mn=std::min(mn,mn+linear[k]);mx=std::max(mx,mx+linear[k]);
        const float c=(mx+mn)*.5f,h=(mx-c)*1.05f;box.minimum[k]=u(c-h);box.maximum[k]=u(c+h);}
    return box;
}
}
DeckProfile read_deck_profile(const std::filesystem::path& path){
    skate3::io::ifstream in(path,std::ios::binary);char magic[8];in.read(magic,8);
    const bool motion=std::string_view(magic,8)=="S3DECK04";
    const bool jump=motion||std::string_view(magic,8)=="S3DECK03";
    const bool board=jump||std::string_view(magic,8)=="S3DECK02";
    if(!board&&std::string_view(magic,8)!="S3DECK01")throw std::runtime_error("Bad deck profile header");
    auto word=[&](){std::array<unsigned char,4> b{};if(!in.read(reinterpret_cast<char*>(b.data()),4))throw std::runtime_error("Truncated deck profile");return std::uint32_t(b[0])|(std::uint32_t(b[1])<<8)|(std::uint32_t(b[2])<<16)|(std::uint32_t(b[3])<<24);};
    DeckProfile p;for(auto& w:p.inertia)w=word();for(auto& w:p.simulation)w=word();
    p.material={word(),word(),word()};const auto n=word();if(!n||n>128)throw std::runtime_error("Bad deck child count");
    for(unsigned j=0;j<n;++j){DeckChildInput c;c.enabled=word()!=0;for(auto& w:c.local.words)w=word();if(c.local.type()<GpType::sphere||c.local.type()>GpType::box)throw std::runtime_error("Unsupported deck child");p.children.push_back(c);}
    p.padding=word();p.maximum_separation=word();p.normal_threshold=word();p.bend=word();p.epsilon=word();p.face_tolerance=word();p.edgeless_tolerance=word();p.world_material={word(),word(),word()};p.iterations=word();
    if(board){BoardSettingsWords w;for(auto& x:w)x=word();p.board=unpack_board_settings(w);}
    if(jump){BoardJumpData d;for(auto& x:d.physics_jump)x=word();for(auto& m:d.modes)for(auto& x:m)x=word();
        if(motion){std::array<std::uint32_t,490> a{};for(auto& x:a)x=word();d.anim_motion_jumping=a;}p.jump=d;}
    if(in.peek()!=std::char_traits<char>::eof()||p.iterations==0||p.iterations>1024||!(f(p.simulation[40])>0)||!std::isfinite(f(p.simulation[40])))throw std::runtime_error("Bad deck profile settings");
    return p;
}
DeckLab::DeckLab(DeckProfile p):profile_(std::move(p)){
    if(profile_.board){board_=build_board_records(*profile_.board,reference_board_record_candidate());body_count_=7;deck_index_=6;
#if !defined(SKATE3_HAS_JOINT_BUILDER) || !defined(SKATE3_HAS_DRIVE_BUILDER)
        throw std::runtime_error("Full board requires regenerated private joint and drive builders; reconfigure CMake");
#endif
#if defined(SKATE3_HAS_HOOK_DRIVE)
        hook_=HookState{create_hook_drive(reference_joint_build_candidate()),{}};
#endif
        standard_wheel_material_=board_->parts[0].material;
    }
    reset({});
}
float DeckLab::timestep()const{return f(profile_.simulation[40]);}
float DeckLab::update_frequency()const{return f(profile_.simulation[0xA4/4]);}
float DeckLab::total_body_mass()const{
    float even=0.f,odd=0.f;std::size_t i=0;
    for(;i+1<body_count_;i+=2){even=1.f/f(inertias_[i][4])+even;odd=1.f/f(inertias_[i+1][4])+odd;}
    const float paired=odd+even;
    return paired+(i<body_count_?1.f/f(inertias_[i][4]):0.f);
}
void accumulate_world_force(BodyWords& body,std::uint32_t inverse_mass_word,Vec3 force,Vec3 point){
    // skate-core point_force.rs accumulate_point_force with an identity basis
    // (grind/board.rs apply_to_deck): scalar force adds, the identity basis
    // product of the arm (multiply, then two fused adds), the native torque
    // cross, the world inverse inertia unpacked from the packed full/split
    // words 28/32 (rigid_body.rs unpack_world_inverse_inertia).
    const float inverse_mass=f(inverse_mass_word);
    body[36]=u(f(body[36])+force.x*inverse_mass);
    body[37]=u(f(body[37])+force.y*inverse_mass);
    body[38]=u(f(body[38])+force.z*inverse_mass);
    const float raw[3]{point.x-f(body[4]),point.y-f(body[5]),point.z-f(body[6])};
    constexpr float identity[3][3]{{1.f,0.f,0.f},{0.f,1.f,0.f},{0.f,0.f,1.f}};
    float arm[3];
    for(unsigned i=0;i<3;++i)arm[i]=std::fma(identity[2][i],raw[2],std::fma(identity[1][i],raw[1],identity[0][i]*raw[0]));
    const float torque[3]{std::fma(-arm[2],force.y,arm[1]*force.z),std::fma(-arm[0],force.z,arm[2]*force.x),std::fma(-arm[1],force.x,arm[0]*force.y)};
    const float full[3]{f(body[28]),f(body[29]),f(body[30])},split[3]{f(body[32]),f(body[33]),f(body[34])};
    const float columns[3][3]{{full[0],full[1],full[2]},{full[1],split[1],split[2]},{full[2],split[2],split[0]}};
    for(unsigned i=0;i<3;++i){
        const float lane=std::fma(columns[2][i],torque[2],std::fma(columns[1][i],torque[1],columns[0][i]*torque[0]));
        body[40+i]=u(f(body[40+i])+lane);
    }
    body[43]=0; // cool_down
}
void DeckLab::add_deck_world_force(Vec3 force,Vec3 point){accumulate_world_force(bodies_[deck_index_],inertias_[deck_index_][4],force,point);}
void DeckLab::set_angular_drag(std::size_t index,float drag){if(index>=body_count_)throw std::out_of_range("Board body");inertias_[index][9]=u(drag);}
float DeckLab::angular_drag(std::size_t index)const{if(index>=body_count_)throw std::out_of_range("Board body");return f(inertias_[index][9]);}
#if defined(SKATE3_HAS_SKATER_DRIVES)
void DeckLab::attach_skater(SkaterAssembly skater){
    if(!full_board()||!hook_)throw std::logic_error("Shared skater solve requires seven-body board and hook target");
    skater_=std::move(skater);
}
#endif
void DeckLab::reset(Vec3 position,Vec3 velocity,Vec3 angular){
    for(auto& body:bodies_)body.fill(0);
    for(std::size_t i=0;i<body_count_;++i){auto& body=bodies_[i];inertias_[i]=i==deck_index_?profile_.inertia:board_->parts[i].inertia;
        const auto pose=board_?board_->parts[i].pose:BoardPose{V{one,0,0,0},V{0,one,0,0},V{0,0,one,0},V{}};
        store(body,0,board_?board_->parts[i].orientation:V{0,0,0,one});
        const Ops op{reference_feature_candidate()};store(body,4,op.vadd(vec(position),pose[3]));body[7]=static_cast<std::uint32_t>(i);
        store(body,8,vec(velocity));store(body,12,vec(angular));for(unsigned j=0;j<3;++j)store(body,16+4*j,pose[j]);
        body[31]=inertias_[i][4];body[35]=4;store(body,36,load(profile_.simulation,36));
        rotation_inertia(body,inertias_[i],V{},reference_rotation_candidate());
    }
    if(hook_){ // static target body at the board root (Rust set_board_transform), state 1
        auto& h=hook_->body;h.fill(0);h[3]=one;store(h,4,vec(position));h[7]=static_cast<std::uint32_t>(body_count_);
        h[16]=h[21]=h[26]=one;h[35]=static_body_state;
        hook_->drive=create_hook_drive(reference_joint_build_candidate());}
#if defined(SKATE3_HAS_SKATER_DRIVES)
    if(skater_){PoseWords pose{one,0,0,0,0,one,0,0,0,0,one,0,u(position.x),u(position.y),u(position.z),0};skater_->reset(pose,profile_.simulation);}
#endif
    truck_targets_={0,0};ticks_=contacts_=0;last_contacts_.clear();last_solve_={};
    force_count_=0; // board reset 82C05F50 clears the force queue
}
// ==== living world ==== one dynamic capsule body per external capsule: local Z along the segment (the
// CapsuleVolume axis), the 82AE7228 per-unit-mass moments for its mass as the board's capsule parts (mass_inertia),
// active (state 4), no force accumulators (TU3 cancels the gravity of these bodies, 82E0DE60 IgnoreGravity).
void DeckLab::set_external_shapes(const std::vector<ExternalCapsule>& capsules,const std::vector<ExternalBox>& boxes){
    external_.clear();const auto q=reference_query_candidate();
    for(const auto& c:capsules){
        const Vec3 d{c.b.x-c.a.x,c.b.y-c.a.y,c.b.z-c.a.z};const float length=std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z);
        if(!(c.radius>0.f)||!(c.mass>0.f)||!std::isfinite(length))continue;
        const Vec3 axis=length>1e-6f?Vec3{d.x/length,d.y/length,d.z/length}:Vec3{0.f,1.f,0.f};
        float qx=-axis.y,qy=axis.x,qw=1.f+axis.z; // the shortest arc from +Z, (x, y, z, w)
        if(qw<1e-6f){qx=1.f;qy=0.f;qw=0.f;}
        const float n=1.f/std::sqrt(qx*qx+qy*qy+qw*qw);
        ExternalBody e;e.half=u(length*.5f);e.radius=u(c.radius);e.group=c.group;
        const auto m=sphere_capsule_moments(e.radius,e.half,true,q);
        const float inv_xy=1.f/(f(m.moments[0])*c.mass),inv_z=1.f/(f(m.moments[2])*c.mass);
        e.inertia={u(inv_xy),u(inv_xy),u(inv_z),0,u(1.f/c.mass),u(1.f/std::min(inv_xy,inv_z)),0x7f7fffffu,0x7f7fffffu,0,0};
        auto& b=e.body;store(b,0,V{u(qx*n),u(qy*n),0,u(qw*n)});
        store(b,4,vec({(c.a.x+c.b.x)*.5f,(c.a.y+c.b.y)*.5f,(c.a.z+c.b.z)*.5f}));store(b,8,vec(c.velocity));
        b[31]=e.inertia[4];b[35]=4;
        rotation_inertia(b,e.inertia,V{},reference_rotation_candidate()); // the basis and packed world inverse inertia
        if(f(b[24])*axis.x+f(b[25])*axis.y+f(b[26])*axis.z<.999f)throw std::logic_error("External capsule basis Z is not its axis");
        external_.push_back(e);
    }
    // the boxes: the quaternion of the axes (columns x, y, z), a solid box's moments for its mass
    for(const auto& c:boxes){
        if(!(c.mass>0.f)||!(c.half.x>0.f)||!(c.half.y>0.f)||!(c.half.z>0.f))continue;
        float qx,qy,qz,qw;const float trace=c.x.x+c.y.y+c.z.z;
        if(trace>0.f){const float s=std::sqrt(trace+1.f)*2.f;qw=.25f*s;qx=(c.y.z-c.z.y)/s;qy=(c.z.x-c.x.z)/s;qz=(c.x.y-c.y.x)/s;}
        else if(c.x.x>c.y.y&&c.x.x>c.z.z){const float s=std::sqrt(1.f+c.x.x-c.y.y-c.z.z)*2.f;qw=(c.y.z-c.z.y)/s;qx=.25f*s;qy=(c.y.x+c.x.y)/s;qz=(c.z.x+c.x.z)/s;}
        else if(c.y.y>c.z.z){const float s=std::sqrt(1.f+c.y.y-c.x.x-c.z.z)*2.f;qw=(c.z.x-c.x.z)/s;qx=(c.y.x+c.x.y)/s;qy=.25f*s;qz=(c.z.y+c.y.z)/s;}
        else{const float s=std::sqrt(1.f+c.z.z-c.x.x-c.y.y)*2.f;qw=(c.x.y-c.y.x)/s;qx=(c.z.x+c.x.z)/s;qy=(c.z.y+c.y.z)/s;qz=.25f*s;}
        const float n=1.f/std::sqrt(qx*qx+qy*qy+qz*qz+qw*qw);
        ExternalBody e;e.box=true;e.extents={u(c.half.x),u(c.half.y),u(c.half.z)};e.group=c.group;
        const float ix=1.f/((c.half.y*c.half.y+c.half.z*c.half.z)/3.f*c.mass),iy=1.f/((c.half.x*c.half.x+c.half.z*c.half.z)/3.f*c.mass),iz=1.f/((c.half.x*c.half.x+c.half.y*c.half.y)/3.f*c.mass);
        e.inertia={u(ix),u(iy),u(iz),0,u(1.f/c.mass),u(1.f/std::min({ix,iy,iz})),0x7f7fffffu,0x7f7fffffu,0,0};
        auto& b=e.body;
        const auto aligned=[&]{return f(b[16])*c.x.x+f(b[17])*c.x.y+f(b[18])*c.x.z>.999f&&f(b[24])*c.z.x+f(b[25])*c.z.y+f(b[26])*c.z.z>.999f;};
        for(const float sign:{1.f,-1.f}){ // the body basis must come out as the axes (else the conjugate; a box that fits neither is left out)
            b={};store(b,0,V{u(sign*qx*n),u(sign*qy*n),u(sign*qz*n),u(qw*n)});
            store(b,4,vec(c.centre));store(b,8,vec(c.velocity));
            b[31]=e.inertia[4];b[35]=4;
            rotation_inertia(b,e.inertia,V{},reference_rotation_candidate());
            if(aligned())break;
        }
        if(!aligned())continue;
        external_.push_back(e);
    }
    external_touches_.assign(external_.size(),{});
}
void DeckLab::add_velocity(Vec3 d){
    for(std::size_t i=0;i<body_count_;++i){auto& body=bodies_[i];body[8]=u(f(body[8])+d.x);body[9]=u(f(body[9])+d.y);body[10]=u(f(body[10])+d.z);}
}
void DeckLab::set_linear_velocity(Vec3 v){
    for(std::size_t i=0;i<body_count_;++i){auto& body=bodies_[i];body[8]=u(v.x);body[9]=u(v.y);body[10]=u(v.z);}
}
namespace {
std::vector<GpInstance> transform_children(std::span<const DeckChildInput> children,const BodyWords& body,std::uint32_t normal_threshold){
    const auto q=reference_query_candidate();const Ops o{q.feature};
    const auto transform=[&](V p,bool point){const auto r=load(body,16),s=load(body,20),t=load(body,24);const auto x=point?o.vmadd(r,splat(p[0]),load(body,4)):o.scaled(r,p[0]);return o.vmadd(t,splat(p[2]),o.vmadd(s,splat(p[1]),x));};
    std::vector<GpInstance> result;
    for(const auto& child:children){if(!child.enabled)continue;auto gp=child.local;
        if(gp.type()==GpType::triangle){const auto local=gp_triangle_view(gp);std::array<V,3> points;for(unsigned j=0;j<3;++j){points[j]=transform(local.vertices[j],true);points[j][3]=one;}
            TriangleVolumeEdges e{local.flags|2,local.edge_cosines};auto tri=build_gp_triangle(points,e,local.fatness,normal_threshold,q.feature);tri.normal=transform(local.normal,false);gp=triangle_gp_instance(tri,gp.words[33]);
        }else{auto p=transform(load(gp.words,0),true);p[3]=one;store(gp.words,0,p);
            if(gp.type()==GpType::capsule){const std::array<V,4> matrix{load(body,16),load(body,20),load(body,24),load(body,4)};
                capsule_gp_instance(load(child.local.words,0),load(child.local.words,16),gp.words[28],gp.fatness(),gp.words[37],gp.words[33],&matrix,gp,q);}
            if(gp.type()==GpType::box)for(unsigned j=0;j<3;++j){const auto a=transform(load(child.local.words,4+4*j),false);store(gp.words,4+4*j,a);store(gp.words,16+4*j,a);}}
        result.push_back(gp);
    }return result;
}
}
// ==== offboard: the live volume flags (board_possession.rs VolumeFlags) replace the authored deck-child and
// truck enables once published (publish_volumes) and gate the deck aggregate and the wheels (volume_enabled). ====
bool DeckLab::child_enabled(std::size_t child)const{
    if(!volume_override_)return profile_.children[child].enabled;
    return volume_deck_&&child<volume_deck_children_.size()&&volume_deck_children_[child];
}
bool DeckLab::part_volume_enabled(std::size_t part)const{
    if(!volume_override_)return board_->parts[part].enabled;
    return part>=4?volume_trucks_:board_->parts[part].enabled&&volume_wheels_;
}
std::vector<GpInstance> DeckLab::volumes()const{
    std::vector<GpInstance> result;
    for(std::size_t i=0;i<body_count_;++i){
        if(i==deck_index_){std::vector<DeckChildInput> live(profile_.children);for(std::size_t c=0;c<live.size();++c)live[c].enabled=child_enabled(c);
            auto children=transform_children(live,bodies_[i],profile_.normal_threshold);result.insert(result.end(),children.begin(),children.end());}
        else{const DeckChildInput input{part_volume_enabled(i),board_->parts[i].local_volume};auto children=transform_children(std::span(&input,1),bodies_[i],profile_.normal_threshold);result.insert(result.end(),children.begin(),children.end());}
    }return result;
}
std::vector<std::size_t> DeckLab::volume_bodies()const{
    std::vector<std::size_t> bindings;
    for(std::size_t i=0;i<body_count_;++i){if(i==deck_index_){for(std::size_t c=0;c<profile_.children.size();++c)if(child_enabled(c))bindings.push_back(i);}else if(part_volume_enabled(i))bindings.push_back(i);}
    return bindings;
}
void DeckLab::set_volume_flags(bool deck,bool trucks,bool wheels,const std::vector<bool>& deck_children){
    if(!full_board())throw std::logic_error("Board volume flags need a full board");
    volume_override_=true;volume_deck_=deck;volume_trucks_=trucks;volume_wheels_=wheels;volume_deck_children_=deck_children;
}
void DeckLab::hook_disable_linear(){if(!hook_)throw std::logic_error("No hook drive on this lab");hook_->drive.dynamics[0]=0;hook_->drive.dynamics[1]=0;hook_->drive.dynamics[2]=0;hook_->drive.dynamics[3]=2;}

void DeckLab::tick(const CollisionWorld& world){
    apply_deck_forces(); // board_step.rs apply_deck_forces: before contact generation copies the accumulators
    const auto q=reference_query_candidate();const Ops o{q.feature};const auto gps=volumes();
    const auto host_box=[&](const GpInstance& gp){WorldQueryBox box; // diagnostic --host-volume-box: the old HOST box, shape +- (radius + MaximumSeparatingDistance)
        for(unsigned k=0;k<3;++k){V axis{};axis[k]=one;const auto bounds=project_gp(gp,axis,true,q);const auto margin=o.add(gp.fatness(),profile_.maximum_separation);
            box.minimum[k]=o.sub(bounds.min[0],margin);box.maximum[k]=o.add(bounds.max[0],margin);}return box;};
    const auto bindings=volume_bodies();
    if(bindings.size()!=gps.size())throw std::logic_error("Volume/body binding mismatch");
    std::size_t volume_index=0;
    std::vector<WorldMovingVolume> moving;float inf=std::numeric_limits<float>::infinity();Vec3 low{inf,inf,inf},high{-inf,-inf,-inf};
    for(const auto& gp:gps){WorldMovingVolume v;v.gp=gp;v.native_type=static_cast<std::uint32_t>(gp.type());v.group=board_group_;v.eligible=1;v.body=bindings.at(volume_index++);v.material=v.body==deck_index_?profile_.material:board_->parts[v.body].material;v.padding=profile_.padding;
        if(grind_materials_)v.material=ContactMaterialWords{0,0,0}; // 82D89EA8 grind triplets (Board+8316 / 8328 / 8340): all 0.0 (Init 82C09084..90A4)
        if(board_material_override_)v.material=*board_material_override_; // wipeout Enter 82D3B5E8: SkateboardFriction / Restitution
        v.query_box=host_volume_box?host_box(gp):swept_volume_box(gp,bodies_[v.body],q); // ==== skate3-phys ==== 82777E70 (was the HOST radius + 0.5 m box)
        const auto a=xyz(v.query_box.minimum),b=xyz(v.query_box.maximum);low={std::min(low.x,a.x),std::min(low.y,a.y),std::min(low.z,a.z)};high={std::max(high.x,b.x),std::max(high.y,b.y),std::max(high.z,b.z)};moving.push_back(v);
    }
    // ==== offboard: every board volume may be disabled (possession hide / retrieval): no board world query ====
    std::vector<WorldTriangleInput> triangles;if(!moving.empty())for(const auto index:world.query_bounds(low,high)){if(pool_&&pool_->owns_triangle(index))continue; // ==== DMO physics ==== a pool body's triangles (SkaterDmo pipeline)
        const auto& t=world.asset().triangles[index];triangles.push_back({triangle_gp_instance(build_world_gp_triangle(t,profile_.normal_threshold,q.feature),index),t.surface});}
    std::vector<ContactBodyInput> inputs;for(std::size_t i=0;i<body_count_;++i)inputs.push_back({bodies_[i],static_cast<std::uint32_t>(i)});
    const auto actor_base=body_count_+(hook_?1:0);
    std::size_t target_base=actor_base,world_index=actor_base;
#if defined(SKATE3_HAS_SKATER_DRIVES)
    if(skater_){
        if(hook_)inputs.push_back({hook_->body,static_cast<std::uint32_t>(body_count_)});
        for(unsigned i=0;i<26;++i){auto& b=skater_->state.parts[i].body;b[7]=static_cast<std::uint32_t>(actor_base+i);inputs.push_back({b,b[7]});}
        target_base=actor_base+26;world_index=target_base+4;
        for(unsigned i=0;i<4;++i)skater_->drives.targets[i].body[7]=static_cast<std::uint32_t>(target_base+i);
    }
#else
    (void)target_base;
#endif
    const auto world_reaction=static_cast<std::uint32_t>(world_index); // static targets precede world
    // ==== living world ==== the external capsules (ids after the world), their volumes and query boxes
    const std::size_t external_base=world_index+1;std::vector<ContactBodyInput> external_inputs;std::vector<GpInstance> external_gps;std::vector<std::pair<Vec3,Vec3>> external_boxes;
    for(std::size_t k=0;k<external_.size();++k){auto& e=external_[k];e.body[7]=static_cast<std::uint32_t>(external_base+k);external_inputs.push_back({e.body,e.body[7]});
        auto center=load(e.body,4);center[3]=one;auto axis=load(e.body,24);axis[3]=0;GpInstance gp;
        if(e.box){ // the box GP layout (as the skater's box parts, skater_assembly.cpp: centre, the axes twice, half extents, type 4)
            store(gp.words,0,center);for(unsigned j=0;j<3;++j){auto a=load(e.body,16+4*j);a[3]=0;store(gp.words,4+4*j,a);store(gp.words,16+4*j,a);gp.words[28+j]=e.extents[j];}
            gp.words[32]=0;gp.words[35]=0x03030000;gp.words[36]=4;
        }else capsule_gp_instance(center,axis,e.half,e.radius,0,0,nullptr,gp,q);
        external_gps.push_back(gp);
        const float reach=(e.box?std::sqrt(f(e.extents[0])*f(e.extents[0])+f(e.extents[1])*f(e.extents[1])+f(e.extents[2])*f(e.extents[2])):f(e.half)+f(e.radius))+f(profile_.maximum_separation);
        const auto c=xyz(center);external_boxes.push_back({{c.x-reach,c.y-reach,c.z-reach},{c.x+reach,c.y+reach,c.z+reach}});}
    const auto input_of=[&](std::size_t id)->const ContactBodyInput&{return id>=external_base?external_inputs.at(id-external_base):inputs.at(id);};
    const auto boxes_meet=[](const std::pair<Vec3,Vec3>& a,Vec3 low,Vec3 high){return a.first.x<=high.x&&low.x<=a.second.x&&a.first.y<=high.y&&low.y<=a.second.y&&a.first.z<=high.z&&low.z<=a.second.z;};
    WorldDispatchSettings settings;settings.world_body.contact_id=world_reaction;settings.world_body.words[7]=world_reaction;settings.world_body.words[35]=1;settings.world_material=profile_.world_material;settings.maximum_separating_distance=profile_.maximum_separation;settings.normal_threshold=profile_.normal_threshold;
    settings.fixup={profile_.bend,profile_.epsilon,false,profile_.face_tolerance,profile_.edgeless_tolerance};
    // ==== water ==== SkaterGround's surface culling table (Island sub_82767D60 -> pipeline +0x3A8 -> tester +0x2C, RECOVERED): the
    // released board (group 7) and the water ragdoll (request 10 -> EnterState 9 -> group 7) get no contacts from surface-12 (water)
    // triangles: the board sinks to the bed, the skater floats on the wipeout buoyancy (82BE3998); the
    // riding board (4) and the skater's other groups still land on the water and raise 82DB8120's wipeout / water flag. The island's
    // group table (InitCullingTable) is applied as the native_collision_groups_allow prefilters.
    settings.surface_exclusions=&native_surface_culling_table();
    // ==== DMO physics ==== SkaterGround (InitWorld 82764FE8, Params at 827654A8..827654B4: assembliesPerJob 2, allowMultipleContactWrites
    // (Params +4 -> pipeline +0x390 -> job +0x2C -> TempContactBuffer +0x328C, Run 82777390 / worker 8277C68C) 1, applyObjectFixes 0; the
    // 0.0 stored at 82765540 is the SkaterSkater AssemblyAssembly pipeline's additionalPadding, not this flag) is ONE TempContactBuffer
    // per job of 2 assemblies (8277C5D8 sets it up once per job; the per-assembly flush needs job +0x28 > 0, the ground pipelines' -1.0):
    // the board's and the skater's rows share it, 50 rows a batch, a full batch flushed with the deferred reduction (82779D60 ->
    // 82779E40 -> 82779EB0), the rest at the end of the job. R. The board and the skater are that one job, board first (R, entry_exit.md
    // 5.17): AssemblyPool::Insert 82DC2078 appends (Remove 82DC2160 moves the last one into the gap), Island::AddSkaterBody 82768728
    // inserts into the SkaterPool (vt+0xC), and PhysicalPlayerHiLOD's ctor 82DB18A0 builds the Skateboard (82C00ED0 -> SkateboardBody
    // ctor 82C06298: AddSkaterBody(board, 4, bending 1) at 82C06850) before Skeleton::Init (82BD7D98 -> SkeletonBody 82BE4290 -> 82BE4900:
    // AddSkaterBody(skeleton, 4, 0) at 82BE50A8); the worker 8277C5D8 walks a job's SerialisedAssemblies (6032 bytes) upwards. Only a
    // rebuilt board body (Skateboard::Reload 82C01C80 -> 82C01E68: deleted and built again; I: reached from ReloadSkateboard, IPhysical
    // +0x88, 82DB9038) would put the board after the skeleton; that caller is NOT FOUND and the port never rebuilds the board's body.
    TempContactBuffer buffer;buffer.capacity=std::numeric_limits<std::uint32_t>::max();buffer.distance_squared_threshold=u(-1.f);buffer.allow_flush=1;buffer.deferred_reduction=1;
    std::uint64_t board_raw_rows=0,skater_raw_rows=0; // ==== DMO physics ==== SKATE3_GROUND_ROWS diagnostic: rows into the job's buffer before the reduction
    std::vector<ContactConstraint> constraints;last_contacts_.clear();
    const ContactSink sink=[&](std::span<const UncompiledContact> records){for(const auto& c:records){last_contacts_.push_back({xyz(load(c.words,0)),xyz(load(c.words,4)),xyz(load(c.words,8)),c.words[3],c.words[7]});ContactConstraint out;out.reaction_a=c.words[27];out.reaction_b=c.words[31];if(!build_contact_candidate(c,profile_.simulation[40],out.words,reference_contact_build_candidate()))throw std::runtime_error("Contact builder rejected deck contact");constraints.push_back(out);}};
    // Ground worker 8277C5D8 walks the 6032-byte body records before dispatching
    // their triangle/volume tables. Retain body order; each dispatch remains
    // triangle-major, then original child order within that body.
    for(std::size_t i=0;i<body_count_;++i){std::vector<WorldMovingVolume> body_volumes;
        for(const auto& volume:moving)if(volume.body==i)body_volumes.push_back(volume);
        const auto dispatch=dispatch_world_triangles_candidate(triangles,body_volumes,inputs,settings,buffer,sink,q);board_raw_rows+=dispatch.published;
        if(dispatch.buffer_exhausted)throw std::runtime_error("Board contact buffer exhausted");}
    std::size_t ground_end=0;bool ground_flushed=false; // ==== DMO physics ==== the end of the SkaterGround pipeline's rows (the SkaterDmo rows follow them)
    const auto flush_ground=[&]{ // the end of the SkaterGround job: its last batch (8277C5D8's final flush)
        buffer.flush(sink,q.feature);ground_end=constraints.size();ground_flushed=true;
        static const bool trace=[]{char* e=nullptr;std::size_t len=0;const bool on=_dupenv_s(&e,&len,"SKATE3_GROUND_ROWS")==0&&e!=nullptr;std::free(e);return on;}();static std::uint64_t most=0,most_tick=0,over=0;
        const auto total=board_raw_rows+skater_raw_rows;const bool new_most=total>most;if(new_most){most=total;most_tick=ticks_;}if(total>50)++over;
        if(trace&&(total>50||new_most||ticks_%600==0))std::printf("SKATER_GROUND tick %llu: board %llu + skater %llu = %llu rows into the job's buffer%s (max %llu at tick %llu, %llu ticks over 50)\n",
            static_cast<unsigned long long>(ticks_),static_cast<unsigned long long>(board_raw_rows),static_cast<unsigned long long>(skater_raw_rows),static_cast<unsigned long long>(total),
            total>50?": flushed mid-job (50-row batches)":"",static_cast<unsigned long long>(most),static_cast<unsigned long long>(most_tick),static_cast<unsigned long long>(over));};
#if defined(SKATE3_HAS_SKATER_DRIVES)
    if(skater_){
        const auto actor_gps=skater_->volumes();
        auto actor_settings=settings;actor_settings.fixup.edge_cos_bend_normal_threshold=u(-1.f); //82BE5094
        auto& actor_buffer=buffer; // ==== DMO physics ==== the same job's buffer as the board's (SkaterGround assembliesPerJob 2, above)
        // ==== offboard-gestures ==== TU3 culls the assembly group (8277AF90) and then each part's own group (8277BD40..BD7C,
        // body+212) against the world's group 0, so the biped policy's legs (17) / torso (18) never touch the world: standing
        // off board only the arms / head (5) can. With the assembly group alone the standing feet touched the ground; under
        // DangerZone (Processed2472 bit 15, set off board by the animated board's |X.y| > 0.71) SkeletonCollision 82BD4A30
        // keeps those contacts, its timer pins mUnrideableContact at 0 and SkeletonDrives::Update 82BEB488 puts the head /
        // arms on the soft collision drive (mode 3): the arms lagged and bounced through every gesture.
        // skate3-phys had reverted this (research/SKATE3_PHYS_REPORT.md K5 / K5') because the legs kept group 17 into the
        // post-mount KnownAir; the PhysicsAir / KnownAir Enter requests 7 / 6 (82D34398, 82D352EC -> 82D911A8) now restore
        // the normal policy at the mount.
        for(unsigned i=0;i<26;++i){if(!skater_->collision_enabled(i)||!native_collision_groups_allow(skater_->assembly_group,0)
                                       ||!native_collision_groups_allow(skater_->pair_group(i),0))continue;
            WorldMovingVolume v;v.gp=actor_gps[i];v.body=actor_base+i;v.native_type=static_cast<std::uint32_t>(v.gp.type());v.eligible=1;v.group=skater_->pair_group(i);v.padding=profile_.padding;v.material=skater_->material(i); // ==== water ==== the part's group (entry +0xD4) indexes the surface culling table
            v.query_box=host_volume_box?host_box(v.gp):swept_volume_box(v.gp,skater_->state.parts[i].body,q); // ==== skate3-phys ==== 82777E70 (was the HOST radius + 0.5 m box)
            std::vector<WorldTriangleInput> actor_triangles;for(const auto index:world.query_bounds(xyz(v.query_box.minimum),xyz(v.query_box.maximum))){if(pool_&&pool_->owns_triangle(index))continue; // ==== DMO physics ====
                const auto& t=world.asset().triangles[index];actor_triangles.push_back({triangle_gp_instance(build_world_gp_triangle(t,profile_.normal_threshold,q.feature),index),t.surface});}
            const auto result=dispatch_world_triangles_candidate(actor_triangles,std::span(&v,1),inputs,actor_settings,actor_buffer,sink,q);skater_raw_rows+=result.published;if(result.buffer_exhausted)throw std::runtime_error("Skater world contact buffer exhausted");
            if(debug_actor_world_contacts&&result.published>0){const auto& w=v.gp.words; // ==== skate3-phys ==== diagnostic
                std::printf("ACTOR_WORLD tick %llu part %u type %u center %.4f %.4f %.4f axis %.4f %.4f %.4f half %.4f radius %.4f published %llu\n",static_cast<unsigned long long>(ticks_),i,w[36],
                    f(w[0]),f(w[1]),f(w[2]),f(w[16]),f(w[17]),f(w[18]),f(w[28]),f(w[32]),static_cast<unsigned long long>(result.published));
                const auto& bw=inputs.at(v.body).words;
                std::printf("ACTOR_WORLD settings padding %.9g max_sep %.9g bend %.9g epsilon %.9g normal_threshold %.9g velocity %.9g %.9g %.9g\n",f(v.padding),f(actor_settings.maximum_separating_distance),
                    f(actor_settings.fixup.edge_cos_bend_normal_threshold),f(actor_settings.fixup.convexity_epsilon),f(actor_settings.normal_threshold),f(bw[8]),f(bw[9]),f(bw[10]));
                for(const auto& tri:actor_triangles){TempContactBuffer tmp;tmp.capacity=std::numeric_limits<std::uint32_t>::max();tmp.distance_squared_threshold=u(-1.f);tmp.allow_flush=1;tmp.deferred_reduction=1;
                    const ContactSink print=[&](std::span<const UncompiledContact> records){for(const auto& c:records){const auto a=xyz(load(c.words,0)),b=xyz(load(c.words,4)),n=xyz(load(c.words,8));
                        std::printf("ACTOR_TRI part %u tri %u a %.4f %.4f %.4f w %.4f %.4f %.4f n %.4f %.4f %.4f\n",i,tri.gp.words[33],a.x,a.y,a.z,b.x,b.y,b.z,n.x,n.y,n.z);}};
                    (void)dispatch_world_triangles_candidate(std::span(&tri,1),std::span(&v,1),inputs,actor_settings,tmp,print,q);tmp.flush(print,q.feature);}}
        }
        flush_ground(); // ==== DMO physics ==== the job's last batch (board and skater rows)
        const auto pair=[&](const GpInstance& a,const GpInstance& b,std::size_t ia,std::size_t ib,ContactMaterialWords ma,ContactMaterialWords mb){
            PairQueryRecord record;GpFeatureScratch scratch;const auto limit=o.add(o.add(profile_.padding,profile_.padding),0);
            const auto result=primitive_pair_query_candidate(a,b,limit,settings.fixup,profile_.normal_threshold,record,q,&scratch);
            const ContactMaterialWords material{o.gt(ma.static_friction,mb.static_friction)?ma.static_friction:mb.static_friction,o.gt(ma.dynamic_friction,mb.dynamic_friction)?ma.dynamic_friction:mb.dynamic_friction,o.gt(mb.restitution,ma.restitution)?ma.restitution:mb.restitution};
            for(unsigned n=0;n<result.native_return;++n){const auto contact=generate_world_contact_candidate(load(record.words,12+8*n),load(record.words,16+8*n),load(record.words,8),input_of(ia),input_of(ib),material,0,q.feature);sink(std::span(&contact,1));}
        };
        // Normal riding assembly groups4/5 exclude all own-board/skater pairs.
        // Keep the gate before narrowphase; posture/IK owns the deck relation.
        // The wipeout's board group 7 and ragdoll group 6 / 7 collide.
        // ==== offboard: 8277A6C0 then culls each primitive pair with the skater part's Part92 group (equal to the
        // assembly group outside the Biped policy) ====
        if(native_collision_groups_allow(board_group_,skater_->assembly_group))for(std::size_t a=0;a<gps.size();++a)for(unsigned b=0;b<26;++b)if(skater_->collision_enabled(b)&&native_collision_groups_allow(board_group_,skater_->pair_group(b)))pair(gps[a],actor_gps[b],bindings[a],actor_base+b,moving[a].material,skater_->material(b));
        // Native publication is directed; do not coalesce symmetric pairs.
        for(unsigned a=0;a<26;++a)for(unsigned b=0;b<26;++b)if(a!=b&&!skater_->self_culling[a][b]&&skater_->collision_enabled(a)&&skater_->collision_enabled(b))pair(actor_gps[a],actor_gps[b],actor_base+a,actor_base+b,skater_->material(a),skater_->material(b));
        // ==== living world ==== the board volumes and the skater parts against the external capsules (gated by the
        // native group table; the board volume's world query box, each part's bounds plus the separation)
        if(!external_.empty()){std::array<std::pair<Vec3,Vec3>,26> part_boxes{};
            for(unsigned b=0;b<26;++b){float lo[3]{},hi[3]{};for(unsigned k=0;k<3;++k){V axis{};axis[k]=one;const auto bounds=project_gp(actor_gps[b],axis,true,q);const auto margin=o.add(actor_gps[b].fatness(),profile_.maximum_separation);
                    lo[k]=f(o.sub(bounds.min[0],margin));hi[k]=f(o.add(bounds.max[0],margin));}part_boxes[b]={{lo[0],lo[1],lo[2]},{hi[0],hi[1],hi[2]}};}
            for(std::size_t k=0;k<external_.size();++k){const auto& e=external_[k];const auto id=external_base+k;
                if(native_collision_groups_allow(board_group_,e.group))for(std::size_t a=0;a<gps.size();++a)
                    if(boxes_meet(external_boxes[k],xyz(moving[a].query_box.minimum),xyz(moving[a].query_box.maximum)))pair(gps[a],external_gps[k],bindings[a],id,moving[a].material,profile_.world_material);
                for(unsigned b=0;b<26;++b)if(skater_->collision_enabled(b)&&native_collision_groups_allow(skater_->pair_group(b),e.group)&&boxes_meet(external_boxes[k],part_boxes[b].first,part_boxes[b].second))
                    pair(actor_gps[b],external_gps[k],actor_base+b,id,skater_->material(b),profile_.world_material);}
        }
    }
#endif
    if(!ground_flushed)flush_ground(); // ==== DMO physics ==== no skater: the board alone ends the job
    // ==== DMO physics ==== the body pool's contacts (viewer/examples/dmo_physics.hpp): its bodies against the world, each other and the
    // SkaterPool's live volumes (reaction ids after the external capsules), compiled here. Islands (82DC3820 / 82AE5358 / 82AE30F0, see
    // deck_lab.hpp BodyPool): a pool body reached from the lab through a SkaterDmo row (or DMO-DMO rows to one) is solved in the lab's
    // loop, its rows in the pipelines' kick order (I); the other pool rows are solved on their own after it, with their own reactions.
    const std::size_t pool_base=external_base+external_.size(),pool_size=pool_?pool_->size():0;pool_rejected_=0;
    std::vector<ContactConstraint> separate;std::vector<ContactDebug> separate_debug;std::vector<bool> pool_in_lab(pool_size,false);
    if(pool_size){
        std::vector<WorldMovingVolume> skater_volumes;std::uint32_t skater_group=0;
#if defined(SKATE3_HAS_SKATER_DRIVES)
        if(skater_){skater_group=skater_->assembly_group;const auto actor_gps=skater_->volumes();
            for(unsigned i=0;i<26;++i){if(!skater_->collision_enabled(i))continue;WorldMovingVolume v;v.gp=actor_gps[i];v.body=actor_base+i;v.native_type=static_cast<std::uint32_t>(v.gp.type());v.eligible=1;
                v.group=skater_->pair_group(i);v.padding=profile_.padding;v.material=skater_->material(i);
                v.query_box=host_volume_box?host_box(v.gp):swept_volume_box(v.gp,skater_->state.parts[i].body,q);skater_volumes.push_back(v);}}
#endif
        const PoolTick pool_tick{world,inputs,moving,skater_volumes,board_group_,skater_group,static_cast<std::uint32_t>(pool_base),static_cast<std::uint32_t>(world_index),q,profile_};
        const auto rows=pool_->contacts(pool_tick);
        const auto compile=[&](const std::vector<UncompiledContact>& in,std::vector<ContactConstraint>& out,std::vector<ContactDebug>& debug){
            for(const auto& c:in){ContactConstraint k;k.reaction_a=c.words[27];k.reaction_b=c.words[31];
                if(!build_contact_candidate(c,profile_.simulation[40],k.words,reference_contact_build_candidate())){++pool_rejected_;continue;}
                debug.push_back({xyz(load(c.words,0)),xyz(load(c.words,4)),xyz(load(c.words,8)),c.words[3],c.words[7]});out.push_back(k);}};
        std::vector<ContactConstraint> dmo,skater_dmo;std::vector<ContactDebug> dmo_debug,skater_debug;
        compile(rows.pool,dmo,dmo_debug);compile(rows.skater,skater_dmo,skater_debug);
        // The islands of the pool bodies: DMO-DMO rows join two pool bodies, a row with a lab body puts the body's island in the lab's.
        std::vector<std::size_t> parent(pool_size);for(std::size_t i=0;i<pool_size;++i)parent[i]=i;
        const auto root=[&](std::size_t i){while(parent[i]!=i){parent[i]=parent[parent[i]];i=parent[i];}return i;};
        const auto in_pool=[&](std::size_t id){return id>=pool_base&&id<pool_base+pool_size;};
        const auto is_lab=[&](std::size_t id){return id<pool_base&&id!=world_index;}; // the static world joins no island
        std::vector<bool> lab_root(pool_size,false);
        for(const auto* list:{&dmo,&skater_dmo})for(const auto& k:*list){
            const std::size_t a=k.reaction_a,b=k.reaction_b;
            if(in_pool(a)&&in_pool(b)){const auto ra=root(a-pool_base),rb=root(b-pool_base);if(ra!=rb){parent[ra]=rb;lab_root[rb]=lab_root[rb]||lab_root[ra];}}
            else if(in_pool(a)&&is_lab(b))lab_root[root(a-pool_base)]=true;
            else if(in_pool(b)&&is_lab(a))lab_root[root(b-pool_base)]=true;}
        for(std::size_t i=0;i<pool_size;++i)pool_in_lab[i]=lab_root[root(i)];
        std::vector<ContactConstraint> front;std::vector<ContactDebug> front_debug;
        for(std::size_t r=0;r<dmo.size();++r){const std::size_t a=dmo[r].reaction_a,b=dmo[r].reaction_b;
            const bool lab_island=(in_pool(a)&&pool_in_lab[a-pool_base])||(in_pool(b)&&pool_in_lab[b-pool_base]);
            (lab_island?front:separate).push_back(dmo[r]);(lab_island?front_debug:separate_debug).push_back(dmo_debug[r]);}
        if(!front.empty()||!skater_dmo.empty()){ // the lab's island: pool rows, the lab's ground rows, the SkaterDmo rows, the lab's other rows
            std::vector<ContactConstraint> ordered(front);std::vector<ContactDebug> ordered_debug(front_debug);
            ordered.insert(ordered.end(),constraints.begin(),constraints.begin()+static_cast<std::ptrdiff_t>(ground_end));
            ordered_debug.insert(ordered_debug.end(),last_contacts_.begin(),last_contacts_.begin()+static_cast<std::ptrdiff_t>(ground_end));
            ordered.insert(ordered.end(),skater_dmo.begin(),skater_dmo.end());ordered_debug.insert(ordered_debug.end(),skater_debug.begin(),skater_debug.end());
            ordered.insert(ordered.end(),constraints.begin()+static_cast<std::ptrdiff_t>(ground_end),constraints.end());
            ordered_debug.insert(ordered_debug.end(),last_contacts_.begin()+static_cast<std::ptrdiff_t>(ground_end),last_contacts_.end());
            constraints=std::move(ordered);last_contacts_=std::move(ordered_debug);}
    }
    std::vector<JointConstraint> joints;std::vector<DriveConstraint> drives;
    if(board_){
#if defined(SKATE3_HAS_JOINT_BUILDER) && defined(SKATE3_HAS_DRIVE_BUILDER)
        const auto build=reference_joint_build_candidate();
        for(const auto& j:board_->joints){const auto a=j.live_body_a(),b=j.live_body_b();if(!((bodies_[a][35]|bodies_[b][35])&4))continue;
            JointBuildInputs in;in.frames=j.frames;in.parameters=j.parameters;in.body_a=bodies_[a];in.body_b=bodies_[b];in.context=profile_.simulation;joints.push_back({build_joint_row_candidate(in,build),a,b});}
        prepare_truck_drives(*board_,truck_targets_,reference_board_record_candidate());
        for(const auto& d:board_->drives){if(!((bodies_[d.body_a][35]|bodies_[d.body_b][35])&4))continue;
            DriveBuildInputs in;in.frames=d.frames;in.parameters=d.parameters;in.body_a=bodies_[d.body_a];in.body_b=bodies_[d.body_b];in.context=profile_.simulation;drives.push_back({build_drive_row_candidate(in,build),d.body_a,d.body_b});}
#endif
    }
    if(hook_){
#if defined(SKATE3_HAS_DRIVE_BUILDER)
        // 82763B08 live preparation: both hook frame quaternions normalized in place.
        const auto backend=reference_board_record_candidate();const Ops ho{backend.query.feature};
        for(unsigned n:{0u,8u}){auto quat=load(hook_->drive.frames,n);const auto squared=backend.dot4(quat,quat);store(hook_->drive.frames,n,ho.scaled(quat,ho.rsqrt(squared,2)));}
        if((hook_->body[35]|bodies_[deck_index_][35])&4){
            DriveBuildInputs in;in.frames=hook_->drive.frames;in.parameters=hook_->drive.dynamics;in.body_a=hook_->body;in.body_b=bodies_[deck_index_];in.context=profile_.simulation;
            drives.push_back({build_drive_row_candidate(in,reference_joint_build_candidate()),body_count_,deck_index_});}
#endif
    }
#if defined(SKATE3_HAS_SKATER_DRIVES)
    if(skater_){
        auto actor_joints=build_skater_joint_rows(skater_->joints,skater_->state,actor_base,profile_.simulation,reference_joint_build_candidate());joints.insert(joints.end(),actor_joints.begin(),actor_joints.end());
        auto actor_drives=build_skater_drive_rows(skater_->drives,skater_->state,actor_base,target_base,profile_.simulation,reference_skater_spawn_candidate(),q.feature);drives.insert(drives.end(),actor_drives.rows.begin(),actor_drives.rows.end());
#if defined(SKATE3_HAS_DRIVE_BUILDER)
        // ==== offboard: the possession hand drives (82D74FD8; solve.rs appends them after the skeleton drives) ====
        for(const auto& hand:hand_drives_){if(!hand)continue;auto& part=skater_->state.parts.at(hand->skater_part).body;
            if(!((bodies_[deck_index_][35]|part[35])&4))continue;
            DriveBuildInputs in;in.frames=hand->frames;in.parameters=hand->dynamics;in.body_a=part;in.body_b=bodies_[deck_index_];in.context=profile_.simulation;
            drives.push_back({build_drive_row_candidate(in,reference_joint_build_candidate()),actor_base+hand->skater_part,deck_index_});}
#endif
    }
#endif
    std::vector<ReactionWords> reactions(world_index+1+external_.size()+pool_size);last_solve_={constraints.size(),joints.size(),drives.size(),reactions.size()};
    for(const auto& c:constraints)for(const auto [own,other]:{std::pair{c.reaction_a,c.reaction_b},std::pair{c.reaction_b,c.reaction_a}}) // ==== living world ====
        if(own>=external_base&&own<external_base+external_.size()){auto& t=external_touches_.at(own-external_base);if(other<body_count_)t.board=true;else if(other>=actor_base&&other<actor_base+26)t.skater=true;}
    for(unsigned j=0;j<profile_.iterations;++j){solve_contact_pass(constraints,reactions,reference_contact_candidate());solve_joint_pass(joints,reactions,reference_joint_candidate());solve_drive_pass(drives,reactions,reference_joint_candidate());}
    if(!separate.empty()){ // ==== DMO physics ==== the pool's other islands: the same m_MaxIteration (82763E00), their own reactions
        std::vector<ReactionWords> own(reactions.size());
        for(unsigned j=0;j<profile_.iterations;++j)solve_contact_pass(separate,own,reference_contact_candidate());
        for(std::size_t i=0;i<pool_size;++i)if(!pool_in_lab[i])reactions[pool_base+i]=own[pool_base+i];
        last_solve_.contacts+=separate.size();constraints.insert(constraints.end(),separate.begin(),separate.end());
        last_contacts_.insert(last_contacts_.end(),separate_debug.begin(),separate_debug.end());}
    solved_.rows.clear();for(const auto& c:constraints)solved_.rows.push_back(c.words);
    solved_.actor_base=actor_base;solved_.target_base=target_base;solved_.world_id=world_index;
    solved_.external_base=external_base;solved_.external_bodies.clear();solved_.external_groups.clear();solved_.external_velocities.clear(); // ==== living world ====
    for(std::size_t x=0;x<external_.size();++x){auto& e=external_[x];solved_.external_bodies.push_back(e.body);solved_.external_groups.push_back(e.group);
        {auto body=e.body;auto reaction=reactions[external_base+x];dynamic_update_candidate(body,reaction,profile_.simulation,e.inertia,reference_body_candidate()); // ==== Party Play ====
         solved_.external_velocities.push_back({f(body[8]),f(body[9]),f(body[10])});}
        for(unsigned k=0;k<3;++k)e.body[4+k]=u(f(e.body[4+k])+f(e.body[8+k])*f(profile_.simulation[40]));} // HOST: on at its velocity until the owner places it again
    solved_.pool_base=pool_base;solved_.pool_bodies.clear();solved_.pool_groups.clear(); // ==== DMO physics ====
    if(pool_size){solved_.pool_bodies=pool_->body_words();solved_.pool_groups=pool_->groups();}
    for(std::size_t i=0;i<body_count_;++i){auto& body=bodies_[i];dynamic_update_candidate(body,reactions[i],profile_.simulation,inertias_[i],reference_body_candidate());
        for(unsigned j=0;j<44;++j)if(j!=7&&j!=19&&j!=23&&j!=27&&j!=31&&j!=35&&j!=43&&!std::isfinite(f(body[j])))throw std::runtime_error("Nonfinite board body state");}
#if defined(SKATE3_HAS_SKATER_DRIVES)
    if(skater_)for(unsigned i=0;i<26;++i){auto& part=skater_->state.parts[i];dynamic_update_candidate(part.body,reactions[actor_base+i],profile_.simulation,part.inertia,reference_body_candidate());
        for(unsigned k=0;k<44;++k)if(k!=7&&k!=19&&k!=23&&k!=27&&k!=31&&k!=35&&k!=43&&!std::isfinite(f(part.body[k])))throw std::runtime_error("Nonfinite shared skater body state");}
#endif
    if(pool_size)pool_->integrate(std::span(reactions).subspan(pool_base,pool_size)); // ==== DMO physics ==== DynamicUpdate + FreezeIfNecessary of the pool
#if defined(SKATE3_HAS_SKATER_DRIVES)
    // Step 7 (82BD9EA8, 82BD9FB0): deck part via 82585CB0. The deck's local
    // mass frame is identity (82C09290 resets it), INFERRED as in Rust.
    if(skater_){constexpr PoseWords identity{one,0,0,0,0,one,0,0,0,0,one,0,0,0,0,0};
        skater_->observe(skater_part_transform(identity,bodies_[deck_index_],reference_skater_spawn_candidate()),profile_.simulation[40]);}
#endif
    ++ticks_;++total_ticks_;contacts_=constraints.size();
}
void DeckLab::set_hook_target(const VectorWords& q,const BoardPose& pose){
    if(!hook_)throw std::logic_error("No hook drive on this lab");
    auto& h=hook_->body;store(h,0,q);for(unsigned i=0;i<3;++i)h[4+i]=pose[3][i];h[7]=static_cast<std::uint32_t>(body_count_);
    for(unsigned c=0;c<3;++c)for(unsigned k=0;k<3;++k)h[16+4*c+k]=pose[c][k];
}
void DeckLab::hook_enable_animation_soft(){if(!hook_)throw std::logic_error("No hook drive on this lab");::skate3::research::hook_enable_animation_soft(hook_->drive,reference_joint_build_candidate());}
void DeckLab::enter_air(){if(!hook_)throw std::logic_error("No hook drive on this lab");hook_enable_angular_only(hook_->drive,reference_joint_build_candidate());}
void DeckLab::enter_ground(){if(!hook_)throw std::logic_error("No hook drive on this lab");hook_disable_animation(hook_->drive);}
// ==== plants ==== Boneless Enter 82D4C900 (boneless.rs enter): the animated byte, the linear half, then 82C0D5C0.
void DeckLab::hook_enable_linear_and_angular_soft(const std::array<std::uint32_t,4>& linear){if(!hook_)throw std::logic_error("No hook drive on this lab");
    hook_->drive.animated=true;std::copy(linear.begin(),linear.end(),hook_->drive.dynamics.begin());hook_enable_angular_soft(hook_->drive,reference_joint_build_candidate());}
GroundJumpInputs DeckLab::jump_inputs(std::size_t mode)const{
    if(!profile_.jump||mode>=5)throw std::invalid_argument("Jump inputs need an S3DECK03 profile and a mode index 0..4");
    GroundJumpInputs in;place_physics_jump(in.settings,profile_.jump->physics_jump);in.mode=profile_.jump->modes[mode];return in;
}
GroundJumpWords DeckLab::launch_jump(const GroundJumpInputs& in){
#if defined(SKATE3_HAS_GROUND_JUMP)
    const auto jump=ground_jump_candidate(in,reference_joint_build_candidate());
    if(ground_jump_active(jump)){
        set_board_linear_velocity(std::span(bodies_).first(body_count_),VectorWords{jump[0],jump[1],jump[2],jump[3]});
        if(!drag_saved_){for(std::size_t i=0;i<body_count_;++i)saved_drag_[i]=inertias_[i][8];drag_saved_=true;}
        for(std::size_t i=0;i<body_count_;++i)inertias_[i][8]=u(0.f*f(0x426FFFFFu)); // 82D9CD60(0): drag * .rdata 822F860C (59.999996)
    }
    return jump;
#else
    (void)in;throw std::runtime_error("Ground jump needs the private 82D93618 transcription");
#endif
}
void DeckLab::restore_linear_drag(){if(!drag_saved_)return;for(std::size_t i=0;i<body_count_;++i)inertias_[i][8]=saved_drag_[i];drag_saved_=false;}

// ---- Ground riding services --------------------------------------------------
// Ported from the Rust reference (read only): skate-core physics/force_queue.rs
// (append 82C03EF0, consumer 82C03718), point_force.rs (82C037DC..82C03908),
// deck_angular_correction.rs (82C07000, 82C075B8, 82D389DC), riding/grounded/
// drag.rs (82D9CD60, literal 822F860C) and force_queue.rs total_body_mass
// (82C06F58). Arithmetic: the reference host policy (vrefp / vrsqrtefp are the
// exact IEEE reciprocal / reciprocal square root, std::fma exactly where the
// reference uses mul_add). Body words: 12..14 angular velocity, 16..27 basis
// columns, 28..30 / 32..34 the packed world inverse inertia (mIfull / mIsplt),
// 36..38 force and 40..42 torque accumulators, 43 cool-down.
namespace {
struct G3{float x{},y{},z{};};
using Basis=std::array<G3,3>; // columns
G3 g3(Vec3 v){return {v.x,v.y,v.z};}
G3 words3(const BodyWords& b,std::size_t n){return {f(b[n]),f(b[n+1]),f(b[n+2])};}
Basis body_basis(const BodyWords& b){return {words3(b,16),words3(b,20),words3(b,24)};}
// rigid_body.rs unpack_world_inverse_inertia.
Basis world_inverse_inertia(const BodyWords& b){
    const G3 full=words3(b,28),split=words3(b,32);
    return {G3{full.x,full.y,full.z},G3{full.y,split.y,split.z},G3{full.z,split.z,split.x}};}
float gdot(G3 a,G3 b){return a.x*b.x+a.y*b.y+a.z*b.z;} // native_arithmetic::dot3
G3 gscale(G3 v,float s){return {v.x*s,v.y*s,v.z*s};}
G3 gsub(G3 a,G3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
// Native multiply column 0, then fused column 1, then column 2.
G3 gmul(const Basis& m,G3 v){
    const auto lane=[&](int i){const auto c=[&](int k)->const G3&{return m[k];};
        const auto at=[](const G3& g,int j){return j==0?g.x:j==1?g.y:g.z;};
        return std::fma(at(c(2),i),v.z,std::fma(at(c(1),i),v.y,at(c(0),i)*v.x));};
    return {lane(0),lane(1),lane(2)};}
G3 gcross(G3 a,G3 b){return {std::fma(-a.z,b.y,a.y*b.z),std::fma(-a.x,b.z,a.z*b.x),std::fma(-a.y,b.x,a.x*b.y)};}
// board_motion_output.rs inverse_length_squared (subnormal rescale kept).
float rsqrt_refined(float squared,int refinements){
    float rescale=1.f;
    if(squared>0.f&&std::fpclassify(squared)==FP_SUBNORMAL){squared*=16777216.f;rescale=4096.f;}
    float inverse=1.f/std::sqrt(squared);
    for(int i=0;i<refinements;++i){const float correction=std::fma(-squared,inverse*inverse,1.f);inverse=std::fma(inverse*.5f,correction,inverse);}
    return inverse*rescale;}
float reciprocal_refined(float value){
    const float estimate=1.f/value;
    const float first=std::fma(estimate,std::fma(-estimate,value,1.f),estimate);
    return std::fma(first,std::fma(-first,value,1.f),first);}
constexpr std::uint32_t kStep=0x3C888889u;            // 1/60
constexpr std::uint32_t kNormalMinimum=0x358637BDu;   // 82F826F8 -> 830BD350
// deck_angular_correction.rs invert_symmetric.
Basis invert_symmetric(const Basis& t){
    const G3 first=gcross(t[1],t[2]),second=gcross(t[2],t[0]),third=gcross(t[0],t[1]);
    const float inverse_det=reciprocal_refined(gdot(t[0],first));
    return {G3{first.x*inverse_det,second.x*inverse_det,third.x*inverse_det},
            G3{first.y*inverse_det,second.y*inverse_det,third.y*inverse_det},
            G3{first.z*inverse_det,second.z*inverse_det,third.z*inverse_det}};}
void add_torque(BodyWords& b,G3 acceleration){
    b[40]=u(f(b[40])+acceleration.x);b[41]=u(f(b[41])+acceleration.y);b[42]=u(f(b[42])+acceleration.z);b[43]=0;}
void angular_displacement(BodyWords& b,G3 displacement){
    const Basis tensor=world_inverse_inertia(b);
    const Basis inverse=invert_symmetric(tensor);
    const float step=f(kStep);
    const G3 target_rate=gscale(displacement,reciprocal_refined(step));
    const G3 momentum=gmul(inverse,target_rate);
    const G3 torque=gscale(momentum,reciprocal_refined(step));
    const G3 acceleration=gmul(tensor,torque);
    add_torque(b,acceleration);}
// deck_angular_correction.rs ground_torque_scalar (fixed pow(10, -1) trees).
float ground_torque_scalar(){
    const float x=.25f,square=x*x,cube=x*square,fourth=square*square;
    const std::uint32_t lw[8]={0x3fb8aa0e,0xbf389e52,0x3ef5162d,0xbeb1d204,0x3e77adbd,0xbe0cd4fb,0x3d5541c6,0xbc188b0b};
    const auto L=[&](int i){return f(lw[i]);};
    const float low=std::fma(cube,L(3),std::fma(square,L(2),std::fma(x,L(1),L(0))));
    const float high=std::fma(cube,L(7),std::fma(square,L(6),std::fma(x,L(5),L(4))));
    const float exponent=std::fma(-x,std::fma(fourth,high,low),-3.f);
    const float integral=std::floor(exponent),fraction=exponent-integral;
    const float s2=fraction*fraction,c3=fraction*s2,f4=s2*s2;
    const std::uint32_t ew[8]={0x3f800000,0xbf317218,0x3e75fded,0xbd6357ca,0x3c1d8c54,0xbaae1854,0x391aa7d7,0xb7364261};
    const auto E=[&](int i){return f(ew[i]);};
    const float elow=std::fma(c3,E(3),std::fma(s2,E(2),std::fma(fraction,E(1),E(0))));
    const float ehigh=std::fma(c3,E(7),std::fma(s2,E(6),std::fma(fraction,E(5),E(4))));
    const float polynomial=std::fma(f4,ehigh,elow);
    const float power_of_two=f(static_cast<std::uint32_t>(127+static_cast<std::int32_t>(integral))<<23);
    return (power_of_two*reciprocal_refined(polynomial))*f(0xC0C1999Au);}
}
void apply_point_forces(BodyWords& deck,float inverse_mass,std::span<const DeckLab::QueuedPointForce> records,float y_offset){
    if(records.empty())return;
    const Basis basis=body_basis(deck),tensor=world_inverse_inertia(deck);
    G3 force_acc=words3(deck,36),torque_acc=words3(deck,40);
    for(const auto& e:records){
        const G3 force=g3(e.force_world);
        const G3 point{e.point_body.x+0.f,e.point_body.y+y_offset,e.point_body.z+0.f};
        force_acc.x+=force.x*inverse_mass;force_acc.y+=force.y*inverse_mass;force_acc.z+=force.z*inverse_mass;
        const G3 arm=gmul(basis,point);
        const G3 torque{std::fma(-arm.z,force.y,arm.y*force.z),std::fma(-arm.x,force.z,arm.z*force.x),std::fma(-arm.y,force.x,arm.x*force.y)};
        const G3 angular=gmul(tensor,torque);
        torque_acc.x+=angular.x;torque_acc.y+=angular.y;torque_acc.z+=angular.z;}
    deck[36]=u(force_acc.x);deck[37]=u(force_acc.y);deck[38]=u(force_acc.z);
    deck[40]=u(torque_acc.x);deck[41]=u(torque_acc.y);deck[42]=u(torque_acc.z);deck[43]=0;
}
void apply_limited_displacement(BodyWords& b,Vec3 requested_v){
    const G3 requested=g3(requested_v);
    const float squared=gdot(requested,requested),inverse=rsqrt_refined(squared,2);
    const float length=squared==0.f?0.f:squared*inverse;
    const G3 direction=length>f(kNormalMinimum)?gscale(requested,inverse):G3{};
    const G3 existing=gscale(direction,gdot(direction,gscale(words3(b,12),f(kStep))));
    G3 remainder=gsub(requested,existing);
    if(gdot(remainder,requested)<0.f)remainder=G3{};
    const G3 selected=gdot(existing,requested)<0.f?requested:remainder;
    angular_displacement(b,selected);
}
void apply_angular_displacement(BodyWords& b,Vec3 displacement){angular_displacement(b,g3(displacement));}
void apply_ground_body_torque(BodyWords& b){
    const G3 world=gmul(body_basis(b),G3{0.f,ground_torque_scalar(),0.f});
    const G3 acceleration=gmul(world_inverse_inertia(b),world);
    b[40]=u(acceleration.x+f(b[40]));b[41]=u(acceleration.y+f(b[41]));b[42]=u(acceleration.z+f(b[42]));b[43]=0;
}
float total_body_mass(std::span<const float> inverse_masses){
    float even=0.f,odd=0.f;std::size_t i=0;
    for(;i+1<inverse_masses.size();i+=2){even=1.f/inverse_masses[i]+even;odd=1.f/inverse_masses[i+1]+odd;}
    const float paired=odd+even;
    return i<inverse_masses.size()?paired+1.f/inverse_masses[i]:paired+0.f;
}
bool DeckLab::queue_force(const QueuedPointForce& entry){
    if(force_count_==force_capacity)return false; // 82C03EF0 drops the new record
    forces_[force_count_++]=entry;return true;
}
// 82C03718 -> 82C037DC per record, on the deck before the shared solve.
void DeckLab::apply_deck_forces(){apply_point_forces(bodies_[deck_index_],f(inertias_[deck_index_][4]),forces(),force_point_y_offset_);}
void DeckLab::apply_angular_target(Vec3 v){apply_limited_displacement(bodies_[deck_index_],v);}
void DeckLab::apply_angular_displacement(Vec3 v){::skate3::research::apply_angular_displacement(bodies_[deck_index_],v);}
void DeckLab::apply_ground_body_torque(){::skate3::research::apply_ground_body_torque(bodies_[deck_index_]);}
void DeckLab::set_linear_drag(float drag){ // 82D9CD60, all parts (groups of four, then the tail: same value)
    const float coefficient=drag*f(0x426FFFFFu);
    for(std::size_t i=0;i<body_count_;++i)inertias_[i][8]=u(coefficient);
    drag_saved_=false; // the ground owner now holds the drag; the HOST restore is void
}
void DeckLab::set_linear_drag_coefficient(float coefficient){for(std::size_t i=0;i<body_count_;++i)inertias_[i][8]=u(coefficient);drag_saved_=false;}
void DeckLab::set_deck_angular_drag(float coefficient){inertias_[deck_index_][9]=u(coefficient);}
float DeckLab::total_mass()const{std::array<float,7> m{};for(std::size_t i=0;i<body_count_;++i)m[i]=f(inertias_[i][4]);return skate3::research::total_body_mass(std::span(m).first(body_count_));}
Vec3 DeckLab::part_linear_velocity(std::size_t part)const{const auto& b=bodies_.at(part);return {f(b[8]),f(b[9]),f(b[10])};}
void DeckLab::set_part_linear_velocity(std::size_t part,Vec3 v){auto& b=bodies_.at(part);b[8]=u(v.x);b[9]=u(v.y);b[10]=u(v.z);}
void DeckLab::set_deck_angular_velocity(Vec3 v){auto& b=bodies_[deck_index_];b[12]=u(v.x);b[13]=u(v.y);b[14]=u(v.z);}
std::array<Vec3,2> DeckLab::truck_base_translations()const{
    if(!board_)throw std::logic_error("Truck bases need a full board");
    std::array<Vec3,2> out{};for(unsigned i=0;i<2;++i){const auto& t=board_->truck_bases[i][3];out[i]={f(t[0]),f(t[1]),f(t[2])};}return out;
}
void DeckLab::set_wheel_material(const ContactMaterialWords& m){if(!board_)return;for(unsigned i=0;i<4;++i)board_->parts[i].material=m;}
}
