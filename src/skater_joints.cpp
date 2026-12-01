#include "skate3/skater_joints.hpp"
#include "skate3/io/long_path.hpp"
#include "listing_machine.hpp"
#include "feature_vmx.hpp"
#include "skater_frames.hpp"
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace skate3::research {
namespace {
using namespace vmx;
using namespace skater_frames;
PoseWords orientation(const PhysicsBoneRecord& b,unsigned word,const SkaterSpawnOps& o){
    PhysicsBoneRecord q;std::copy_n(b.words.begin()+word,4,q.words.begin()+12);return physics_bone_frame(q,o);
}
// 82473930 standalone cosine, existing board-record polynomial order.
std::uint32_t cosine(std::uint32_t angle,const Ops& o){
    const auto t=f(o.mul(angle,0x3e22f983)),fl=std::floor(t),d=t-fl;
    const auto turns=d>.5f||(d==.5f&&std::fmod(fl,2.f)!=0.f)?fl+1.f:fl;
    const auto x=o.madd(0xc0c90fdb,u(turns),angle),x2=o.mul(x,x),x4=o.mul(x2,x2),x6=o.mul(x4,x2),x8=o.mul(x4,x4),x10=o.mul(x6,x4),x12=o.mul(x6,x6),x14=o.mul(x8,x6),x16=o.mul(x8,x8),x18=o.mul(x10,x8),x20=o.mul(x10,x10),x22=o.mul(x12,x10);
    const std::array<std::uint32_t,11> powers{x2,x4,x6,x8,x10,x12,x14,x16,x18,x20,x22};
    constexpr std::uint32_t coefficients[]{0xbf000000,0x3d2aaaab,0xbab60b61,0x37d00d01,0xb493f27e,0x310f76c8,0xad49cba5,0x29573f9f,0xa53413c3,0x20f2a15d,0x9c8671cb};
    auto result=one;for(unsigned i=0;i<11;++i)result=o.madd(coefficients[i],powers[i],result);return result;
}
listing::Machine machine(const SkaterSpawnOps& o){
    if(!o.vector.feature.vector.multiply||!o.vector.feature.vector.add||!o.vector.feature.vector.fused_multiply_add||
       !o.vector.feature.negative_multiply_subtract||!o.vector.feature.scalar.multiply||!o.vector.feature.scalar.add||
       !o.vector.feature.reciprocal_estimate||!o.vector.feature.reciprocal_sqrt_estimate||!o.vector.feature.greater)
        throw std::invalid_argument("Incomplete skater joint numerical backend");
    return listing::Machine{o.vector};
}
void validate(const SkaterJointTopology& t){
    unsigned count=0;
    for(int parent:t.parents)if(parent<-1||parent>=24)throw std::invalid_argument("Invalid physical joint parent");
    for(unsigned child=0;child<24;++child){
        if(t.parents[child]<-1||t.parents[child]>=24)throw std::invalid_argument("Invalid physical joint parent");
        if(t.parents[child]>=0)++count;
        int p=static_cast<int>(child);unsigned depth=0;
        while(p!=-1){if(depth++>=24)throw std::invalid_argument("Cyclic physical joint hierarchy");p=t.parents[static_cast<unsigned>(p)];}
    }
    if(count!=22)throw std::invalid_argument("Physical skeleton requires 22 joints");
}
}
SkaterJointTopology SkaterJointTopology::read(const std::filesystem::path& path,const SkaterProfile& profile){
    skate3::io::ifstream in(path);std::string line;SkaterJointTopology out;
    if(!std::getline(in,line)||line!="S3PAREN01")throw std::runtime_error("Bad skater joint topology header");
    if(!std::getline(in,line)||line.rfind("SOURCE ",0)!=0)throw std::runtime_error("Topology needs bank provenance");
    out.source_sha256=line.substr(7);
    if(out.source_sha256.size()!=64||out.source_sha256.find_first_not_of("0123456789abcdefABCDEF")!=std::string::npos)throw std::runtime_error("Invalid topology bank hash");
    std::array<bool,24> seen{};
    while(std::getline(in,line)){std::istringstream s(line);std::string kind,name,extra;unsigned part;int parent;
        if(!(s>>kind>>part>>name>>parent)||kind!="PART"||part>=24||seen[part]||profile.bones.size()!=24||profile.bones[part].name!=name||s>>extra)
            throw std::runtime_error("Bad skater topology part");
        out.parents[part]=parent;seen[part]=true;}
    for(bool b:seen)if(!b)throw std::runtime_error("Missing skater topology part");
    validate(out);return out;
}
void set_skater_normal_joint_limits(SkaterJoints& joints,const SkaterProfile& profile,const SkaterSpawnOps& ops){
    if(profile.bones.size()!=24)throw std::invalid_argument("Joint limits require 24 bones");
    const auto m=machine(ops);const Ops v{ops.vector.feature};
    for(unsigned i=0;i<22;++i){auto& j=joints[i];if(j.child>=24)throw std::invalid_argument("Joint child outside skeleton");
        const auto& b=profile.bones[j.child].words;const auto offset=skeleton_joint_data_offsets[i]/4;
        const auto swing=m.fmuls(b[21],profile.skeleton_joints[offset+1]),twist=m.fmuls(b[20],profile.skeleton_joints[offset+2]);
        // 82BE5928/592C and 5948/5958: fsel floors even unordered values.
        j.parameters[10]=m.fsel(m.fsubs(swing,0x3c23d70a),swing,0x3c23d70a);
        j.parameters[12]=cosine(j.parameters[10],v);
        j.parameters[11]=m.fsel(m.fsubs(twist,0x3c23d70a),twist,0x3c23d70a);
        j.parameters[13]=cosine(j.parameters[11],v);
    }
}
SkaterJoints build_skater_joints(const SkaterProfile& p,const SkaterRigPose& rig,const SkaterJointTopology& t,const SkaterSpawnOps& ops){
    validate(t);if(p.bones.size()!=24||!p.joint_free_modes)throw std::invalid_argument("Skater joints require 24 bones and explicit S3SKEL03 free modes");
    if(rig.source_sha256!=t.source_sha256)throw std::invalid_argument("Rig and topology bank provenance differ");
    const auto m=machine(ops);const Ops v{ops.vector.feature};SkaterJoints out{};unsigned index=0;
    for(unsigned child=0;child<24;++child){if(t.parents[child]==-1)continue;
        const auto parent=static_cast<unsigned>(t.parents[child]);auto& j=out[index];j.child=child;j.parent=parent;
        const auto child_inverse=inverse(m,physics_bone_frame(p.bones[child],ops));
        const auto parent_inverse=inverse(m,physics_bone_frame(p.bones[parent],ops));
        const auto parent_joint=compose(m,parent_inverse,inverse(m,orientation(p.bones[child],0,ops)));
        const auto relative=compose(m,inverse(m,rig.parts[parent]),rig.parts[child]);
        const auto parent_anchor=row(compose(m,parent_inverse,relative),3);
        const auto joint_orientation=orientation(p.bones[child],4,ops);
        const auto child_frame=compose(m,child_inverse,joint_orientation),parent_frame=compose(m,parent_joint,joint_orientation);
        const auto cq=quaternion(child_frame,v),pq=quaternion(parent_frame,v);
        std::copy(cq.begin(),cq.end(),j.frames.begin());std::copy_n(child_inverse.begin()+12,4,j.frames.begin()+4);
        std::copy(pq.begin(),pq.end(),j.frames.begin()+8);std::copy(parent_anchor.begin(),parent_anchor.end(),j.frames.begin()+12);
        j.frames[19]=one; // SetLinearFrame82BD3858(identity), 82BE6520
        const auto frequency=v.reciprocal2(0x3c888889); // 820849C8, 82BE6590..65B8
        for(unsigned k=0;k<4;++k)j.parameters[4+k]=v.mul(frequency,p.skeleton[4+k]);
        j.parameters[8]=m.fmuls(p.skeleton[112/4],0x426fffff);j.parameters[9]=m.fmuls(p.skeleton[136/4],0x426fffff);
        const bool ball=(p.skeleton_joints[skeleton_joint_data_offsets[index]/4]>>24)!=0;
        j.parameters[14]=ball||((*p.joint_free_modes)[0]>>24)!=0?4u:1u;
        j.parameters[15]=ball||((*p.joint_free_modes)[1]>>24)!=0?2u:1u;
        ++index;
    }
    set_skater_normal_joint_limits(out,p,ops);return out;
}
std::vector<JointConstraint> build_skater_joint_rows(const SkaterJoints& joints,const SkaterSpawn& skater,std::size_t base,const SimulationWords& context,const JointBuildOps& ops){
    std::vector<JointConstraint> rows;
    for(const auto& j:joints){
        if(j.child>=26||j.parent>=26)throw std::invalid_argument("Skater joint body outside assembly");
        const auto& a=skater.parts[j.child].body;const auto& b=skater.parts[j.parent].body;
        if(!((a[35]|b[35])&4))continue;
        JointBuildInputs in;in.frames=j.frames;in.parameters=j.parameters;in.body_a=a;in.body_b=b;in.context=context;
        rows.push_back({build_joint_row_candidate(in,ops),base+j.child,base+j.parent});
    }
    return rows;
}
}
