#include "skate3/world_contacts.hpp"
#include "feature_vmx.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <vector>

namespace skate3::research {
namespace {
using namespace vmx;
V load(const std::uint32_t* p) { return {p[0],p[1],p[2],p[3]}; }
void store(std::uint32_t* p, const V& v) { std::copy(v.begin(),v.end(),p); }
void valid_count(std::uint32_t n) { if (n > 50) throw std::out_of_range("TempContactBuffer count exceeds physical storage"); }
// ==== nate pop ==== SKATE3_WORLD_GATE_TRACE=1: print every world pair query whose separation is under 3 cm: the volume's tag,
// its body's velocity, the separation gate (limit = predicted approach + padding) and whether a contact came out (HOST diagnostic).
bool world_gate_trace() {
    static const bool on = [] {
        char* e = nullptr; std::size_t n = 0;
        const bool v = _dupenv_s(&e, &n, "SKATE3_WORLD_GATE_TRACE") == 0 && e && *e == '1';
        std::free(e);
        return v;
    }();
    return on;
}
// ==== nate pop ==== SKATE3_WORLD_FIXUP_TRACE=1: print every accepted world contact whose normal is more than 45 degrees off
// its triangle's face normal, with the fix-up's decision (HOST diagnostic).
bool world_fixup_trace() {
    static const bool on = [] {
        char* e = nullptr; std::size_t n = 0;
        const bool v = _dupenv_s(&e, &n, "SKATE3_WORLD_FIXUP_TRACE") == 0 && e && *e == '1';
        std::free(e);
        return v;
    }();
    return on;
}
void validate(FeatureOps o) {
    if (!o.vector.add || !o.vector.multiply || !o.vector.fused_multiply_add || !o.negative_multiply_subtract ||
        !o.dot3 || !o.reciprocal_sqrt_estimate || !o.greater || !o.greater_equal || !o.scalar.add)
        throw std::invalid_argument("Incomplete world-contact numerical backend");
}
}
bool coplanar_contacts_candidate(const UncompiledContact& a, const UncompiledContact& b, FeatureOps backend) {
    validate(backend);
    const Ops op{backend}; const auto n = load(a.words.data()+8);
    if (op.gt(0x3f7fbe77, op.dot(n,load(b.words.data()+8)))) return false;
    const auto da = op.dot(n,op.vsub(load(a.words.data()),load(b.words.data()))) & 0x7fffffffu;
    const auto db = op.dot(n,op.vsub(load(a.words.data()+4),load(b.words.data()+4))) & 0x7fffffffu;
    // fsubs / fsel / fcmpu: scalar policy, not VMX selection.
    const auto delta = backend.scalar.add(f(da),-f(db));
    const auto selected = delta >= 0.f ? db : da;
    return f(selected) < f(0x3c23d70a);
}
std::uint32_t select_contact_points_candidate(std::span<const V> a, std::span<const V> b, const V& normal,
                                               std::array<std::uint32_t,4>& out, FeatureOps backend) {
    if (a.empty() || a.size()!=b.size() || a.size()>50) throw std::invalid_argument("Invalid contact selection inputs");
    validate(backend);
    const Ops op{backend}; std::uint32_t first=0,far=0,third=0;
    auto origin=a[0]; auto depth=op.dot(normal,op.vsub(a[0],b[0]));
    for (std::uint32_t i=1;i<a.size();++i) {
        const auto d=op.dot(normal,op.vsub(a[i],b[i]));
        if(op.gt(depth,d)){depth=d;first=i;origin=a[i];}
    }
    auto third_delta=op.vsub(a[0],origin),far_delta=third_delta;
    auto distance=op.dot(far_delta,far_delta);
    for(std::uint32_t i=1;i<a.size();++i){
        const auto d=op.vsub(a[i],origin);const auto candidate=op.dot(d,d);
        if(op.gt(candidate,distance)){distance=candidate;far=i;far_delta=d;}
    }
    if(first==far){out[0]=first;return 1;}
    auto area_vector=op.cross(third_delta,far_delta);auto area=op.dot(area_vector,area_vector);
    for(std::uint32_t i=1;i<a.size();++i){
        const auto d=op.vsub(a[i],origin),c=op.cross(d,far_delta);const auto candidate=op.dot(c,c);
        if(op.gt(candidate,area)){area=candidate;third=i;third_delta=d;}
    }
    out[0]=first;out[1]=far;out[2]=third;
    if(third==first||third==far)return 2;
    const auto side=op.cross(normal,far_delta);
    const auto sign=op.ge(op.dot(side,third_delta),0)?one:0xbf800000u;
    const auto far_side=op.scaled(side,sign),third_side=op.scaled(op.cross(normal,third_delta),sign);
    const auto edge=op.vsub(third_delta,far_delta);
    std::uint32_t fourth=9999,best=0xbf800000u;
    for(std::uint32_t i=0;i<a.size();++i){
        const auto delta=op.vsub(a[i],origin);
        const auto selected=op.gt(op.dot(delta,far_side),0)?
            (op.gt(op.dot(delta,third_side),0)?op.cross(delta,third_delta):op.cross(op.vsub(delta,far_delta),edge)):
            op.cross(delta,far_delta);
        const auto candidate=op.dot(selected,selected);
        if(op.gt(candidate,best)){best=candidate;fourth=i;}
    }
    out[3]=fourth;
    return 3u+static_cast<std::uint32_t>(fourth!=first&&fourth!=far&&fourth!=third&&fourth!=9999);
}
void TempContactBuffer::reduce(FeatureOps backend) {
    validate(backend);
    valid_count(count);const auto original=count;
    std::array<bool,50> assigned{};std::vector<std::uint32_t> retained;
    for(std::uint32_t first=0;first<original;++first){
        if(assigned[first])continue;
        assigned[first]=true;std::vector<std::uint32_t> group{first};
        for(std::uint32_t next=first+1;next<original;++next)
            if(!assigned[next]&&records[first].words[3]==records[next].words[3]&&records[first].words[7]==records[next].words[7]&&
                coplanar_contacts_candidate(records[first],records[next],backend)){
                assigned[next]=true;group.push_back(next);
            }
        if(group.size()<=4)retained.insert(retained.end(),group.begin(),group.end());
        else{
            std::vector<V> a,b;
            for(auto index:group){a.push_back(load(records[index].words.data()));b.push_back(load(records[index].words.data()+4));}
            std::array<std::uint32_t,4> selected{0,1,2,3};
            const auto length=select_contact_points_candidate(a,b,load(records[first].words.data()+8),selected,backend);
            for(std::uint32_t i=0;i<length;++i)retained.push_back(group[selected[i]]);
        }
    }
    if(retained.size()<original){
        std::sort(retained.begin(),retained.end());count=static_cast<std::uint32_t>(retained.size());
        for(std::size_t dest=0;dest<retained.size();++dest){
            const auto source=retained[dest];if(dest==source)continue;
            records[dest]=records[source];
            // 8277A300 field-wise lfs/stfs quiets sNaN; only these three fields use lwz/stw.
            for(std::size_t w=0;w<64;++w)if(w!=3&&w!=7&&w!=23){
                auto& x=records[dest].words[w];
                if((x&0x7f800000u)==0x7f800000u&&(x&0x007fffffu))x|=0x00400000u;
            }
        }
    }
}
std::optional<std::size_t> TempContactBuffer::allocate(const ContactSink& sink,FeatureOps backend){
    validate(backend);
    valid_count(count);
    if(count+flushed>=capacity){
        if(!full){if(deferred_reduction)reduce(backend);if(count+flushed>=capacity)full=1;}
        if(full){++dropped;return std::nullopt;}
    }
    if(count>=50){if(!allow_flush){full=1;return std::nullopt;}flush(sink,backend);}
    return count++;
}
bool TempContactBuffer::last_is_duplicate(FeatureOps backend){
    validate(backend);
    if(f(distance_squared_threshold)<0.f||deferred_reduction)return false;
    valid_count(count);if(!count)throw std::invalid_argument("No last contact to test");
    const Ops op{backend};const auto& current=records[count-1].words;
    for(std::uint32_t i=0;i+1<count;++i){
        const auto& previous=records[i].words;
        if(previous[3]!=current[3]||previous[7]!=current[7])continue;
        const auto a=op.vsub(load(previous.data()),load(current.data()));
        const auto b=op.vsub(load(previous.data()+4),load(current.data()+4));
        if(op.gt(distance_squared_threshold,op.dot(a,a))&&f(op.dot(b,b))<f(distance_squared_threshold)&&
           static_cast<double>(f(op.dot(load(previous.data()+8),load(current.data()+8))))>std::bit_cast<double>(0x3fee147ae147ae14ull)){
            ++dropped;return true;
        }
    }
    return false;
}
void TempContactBuffer::flush(const ContactSink& sink,FeatureOps backend){
    validate(backend);
    valid_count(count);if(!count)return;
    if(!sink)throw std::invalid_argument("Contact flush requires publication callback");
    if(deferred_reduction)reduce(backend);
    sink(std::span(records.data(),count));flushed+=count;count=0;
}
UncompiledContact generate_world_contact_candidate(const V& a,const V& b,const V& normal,
    const ContactBodyInput& body_a,const ContactBodyInput& body_b,ContactMaterialWords material,std::uint32_t tag,FeatureOps backend){
    validate(backend);
    const Ops op{backend};UncompiledContact record;auto& w=record.words;
    const auto point_rate=[&](const ContactBodyInput& body,const V& point){
        const auto arm=op.vsub(point,load(body.words.data()+4));
        const auto omega=load(body.words.data()+12),linear=load(body.words.data()+8);
        V result{};
        for(unsigned k=0;k<3;++k){const auto y=(k+1)%3,z=(k+2)%3;
            result[k]=op.madd(arm[z],omega[y],op.nmsub(arm[y],omega[z],linear[k]));}
        return result;
    };
    const auto relative=op.vsub(point_rate(body_b,b),point_rate(body_a,a));
    V tangent{};
    for(unsigned k=0;k<3;++k){const auto y=(k+1)%3,z=(k+2)%3;
        tangent[k]=op.madd(relative[y],normal[z],op.nmsub(relative[z],normal[y],0));}
    const auto squared=op.madd(tangent[2],tangent[2],op.madd(tangent[1],tangent[1],op.madd(tangent[0],tangent[0],0)));
    std::uint32_t length=squared;
    if(!op.ge(squared,0x00800000)){
        V x{},z{};
        for(unsigned k=0;k<3;++k){x[k]=op.nmsub(normal[k],normal[0],k==0?one:0);z[k]=op.nmsub(normal[k],normal[2],k==2?one:0);}
        if(op.ge(op.nmsub(normal[0],normal[0],half),0x80000000u)){tangent=x;length=x[0];}
        else{tangent=negate(z);length=z[2];}
    }
    const auto inverse=backend.reciprocal_sqrt_estimate(length);
    V t0{},t1{};
    for(unsigned k=0;k<3;++k){const auto y=(k+1)%3,z=(k+2)%3;
        t0[k]=op.madd(tangent[k],inverse,0);
        const auto cross=op.nmsub(tangent[y],normal[z],op.madd(tangent[z],normal[y],0));
        t1[k]=op.madd(cross,inverse,0);
    }
    store(w.data(),a);store(w.data()+4,b);store(w.data()+8,normal);
    store(w.data()+12,t0);store(w.data()+16,t1);store(w.data()+20,relative);
    w[3]=body_a.contact_id;w[7]=body_b.contact_id;w[11]=material.restitution;
    w[15]=material.static_friction;w[19]=material.dynamic_friction;w[23]=tag;
    for(unsigned i=0;i<5;++i){const auto source=i==0?4u:28u+4u*(i-1);
        store(w.data()+24+8*i,load(body_a.words.data()+source));
        store(w.data()+28+8*i,load(body_b.words.data()+source));}
    return record;
}
namespace {
bool excluded(const WorldExclusionTable* table,std::uint32_t group,std::uint32_t column){
    if(!table)return false;
    const std::uint32_t index=table->stride*group+column;
    if((index>>5)>=table->words.size())throw std::out_of_range("Exclusion table host storage is incomplete");
    return (table->words[index>>5]&(1u<<(index&31)))!=0;
}
std::uint32_t scalar_store(std::uint32_t word) {
    return (word & 0x7f800000u) == 0x7f800000u && (word & 0x007fffffu) ? word | 0x00400000u : word;
}
bool overlaps(const WorldQueryBox& box,const GpInstance& triangle,QueryOps backend){
    const Ops op{backend.feature};
    for(unsigned k=0;k<3;++k){
        const auto minimum=backend.vector_min(triangle.words[k],backend.vector_min(triangle.words[8+k],triangle.words[12+k]));
        const auto maximum=backend.vector_max(triangle.words[k],backend.vector_max(triangle.words[8+k],triangle.words[12+k]));
        if(op.gt(minimum,box.maximum[k])||op.gt(box.minimum[k],maximum))return false;
    }
    return true;
}
}
const WorldExclusionTable& native_surface_culling_table(){ // ==== water ==== sub_82767D60 (82767E54..82767EF4)
    static const auto words=[]{
        std::array<std::uint32_t,(kSurfaceCullGroups*kSurfaceCullSurfaces+31)/32> w{};
        for(const std::uint32_t group:{7u,16u}){const std::uint32_t index=group*kSurfaceCullSurfaces+kWaterSurface;w[index>>5]|=1u<<(index&31u);}
        return w;}();
    static const WorldExclusionTable table{kSurfaceCullSurfaces,words};
    return table;
}
WorldDispatchResult dispatch_world_triangles_candidate(std::span<const WorldTriangleInput> triangles,
    std::span<const WorldMovingVolume> volumes,std::span<const ContactBodyInput> bodies,const WorldDispatchSettings& settings,
    TempContactBuffer& buffer,const ContactSink& sink,QueryOps backend){
    validate(backend.feature);
    if(!backend.vector_min||!backend.vector_max)throw std::invalid_argument("Incomplete world-dispatch min/max backend");
    WorldDispatchResult result;
    for(const auto& triangle:triangles){
        if(triangle.gp.type()!=GpType::triangle)throw std::domain_error("World dispatch requires world triangle GP instances");
        for(const auto& volume:volumes){
            ++result.visited;
            if(volume.skip||volume.native_type==6||excluded(settings.group_exclusions,volume.group,settings.world_group_column)||
               excluded(settings.surface_exclusions,volume.group,(triangle.packed_surface>>7)&31u)){
                ++result.filtered;continue;
            }
            if(volume.body>=bodies.size())throw std::out_of_range("Moving volume body binding missing");
            const auto& body=bodies[volume.body];
            if(body.words[35]==1||(!volume.eligible&&volumes.size()!=1)){++result.filtered;continue;}
            if(!overlaps(volume.query_box,triangle.gp,backend)){++result.box_rejected;
                if(world_gate_trace()){ // HOST diagnostic: the swept box missed a triangle that lies under / over it (x and z overlap, y within 5 cm)
                    const auto& t=triangle.gp.words;const auto lo=[&](unsigned k){return std::min(f(t[k]),std::min(f(t[8+k]),f(t[12+k])));};
                    const auto hi=[&](unsigned k){return std::max(f(t[k]),std::max(f(t[8+k]),f(t[12+k])));};
                    const auto& b=volume.query_box;
                    if(lo(0)<=f(b.maximum[0])&&hi(0)>=f(b.minimum[0])&&lo(2)<=f(b.maximum[2])&&hi(2)>=f(b.minimum[2])&&hi(1)>f(b.minimum[1])-0.05f&&lo(1)<f(b.maximum[1])+0.05f)
                        std::printf("WORLD_GATE_BOX tag %u type %u body %u v y %g | box y %g .. %g | tri y %g .. %g (miss %g)\n",volume.tag,volume.native_type,
                                    static_cast<unsigned>(volume.body),f(body.words[9]),f(b.minimum[1]),f(b.maximum[1]),lo(1),hi(1),f(b.minimum[1])-hi(1));
                }
                continue;}
            const ContactMaterialWords material{
                scalar_store(f(volume.material.static_friction)>f(settings.world_material.static_friction)?volume.material.static_friction:settings.world_material.static_friction),
                scalar_store(f(volume.material.dynamic_friction)>f(settings.world_material.dynamic_friction)?volume.material.dynamic_friction:settings.world_material.dynamic_friction),
                scalar_store(f(volume.material.restitution)<f(settings.world_material.restitution)?volume.material.restitution:settings.world_material.restitution)};
            const auto limit=world_separation_limit_candidate(load(body.words.data()+8),load(triangle.gp.words.data()+4),
                volume.padding,settings.maximum_separating_distance,backend.feature);
            PairQueryRecord pairs;++result.queried;
            auto scratch=volume.scratch;
            const auto query=world_pair_query_candidate(volume.gp,triangle.gp,limit,settings.fixup,settings.normal_threshold,pairs,backend,&scratch);
            result.accepted_pairs+=query.native_return;
            if(world_gate_trace()&&f(query.trace.separation)-f(volume.gp.words[32])-f(triangle.gp.words[32])<0.03f) // HOST diagnostic: gap under 3 cm
                std::printf("WORLD_GATE tag %u type %u body %u v %g %g %g | tri n %g %g %g | sep %g gap %g limit %g (padding %g max %g) fat %g / %g | rejected %d prism %u fixup %d ret %u path %u | contacts %u\n",
                            volume.tag,volume.native_type,static_cast<unsigned>(volume.body),f(body.words[8]),f(body.words[9]),f(body.words[10]),
                            f(triangle.gp.words[4]),f(triangle.gp.words[5]),f(triangle.gp.words[6]),f(query.trace.separation),
                            f(query.trace.separation)-f(volume.gp.words[32])-f(triangle.gp.words[32]),f(limit),f(volume.padding),
                            f(settings.maximum_separating_distance),f(volume.gp.words[32]),f(triangle.gp.words[32]),int(query.trace.separation_rejected),
                            query.trace.prism_return,int(query.trace.fixup_called),query.trace.fixup.native_return,unsigned(query.trace.fixup.trace.path),query.native_return);
            if(query.native_return&&world_fixup_trace()){ // HOST diagnostic (SKATE3_WORLD_FIXUP_TRACE=1): accepted contacts whose normal leaves the triangle's
                const auto& t=triangle.gp.words;const auto& tr=query.trace;const auto& n=tr.final_normal;
                const float along=f(n[0])*f(t[4])+f(n[1])*f(t[5])+f(n[2])*f(t[6]);
                if((along>-0.7f&&along<0.7f)||(f(t[5])>-0.5f&&f(t[5])<0.5f)) // ... or whose triangle is steeper than 60 degrees
                    std::printf("WORLD_FIXUP tag %u pairs %u | tri n %g %g %g flags %08X cos %g %g %g fat %g v0 %g %g %g v1 %g %g %g v2 %g %g %g | sep %g limit %g init n %g %g %g prism %u refined %d | "
                                "fixup called %d ret %u region %u classified %d path %u proj %g bent %d toward %g %g %g | final n %g %g %g\n",
                                volume.tag,query.native_return,f(t[4]),f(t[5]),f(t[6]),t[37],f(t[38]),f(t[39]),f(t[40]),f(t[32]),f(t[0]),f(t[1]),f(t[2]),f(t[8]),f(t[9]),f(t[10]),
                                f(t[12]),f(t[13]),f(t[14]),f(tr.separation),f(limit),f(tr.initial_normal[0]),f(tr.initial_normal[1]),f(tr.initial_normal[2]),tr.prism_return,int(tr.refined),
                                int(tr.fixup_called),tr.fixup.native_return,unsigned(tr.fixup.trace.region),int(tr.fixup.trace.classified),unsigned(tr.fixup.trace.path),
                                f(tr.fixup.trace.projection),int(tr.fixup.trace.bent),f(tr.fixup.trace.toward[0]),f(tr.fixup.trace.toward[1]),f(tr.fixup.trace.toward[2]),f(n[0]),f(n[1]),f(n[2]));
            }
            for(std::uint32_t i=0;i<query.native_return;++i){
                const auto slot=buffer.allocate(sink,backend.feature);
                if(!slot){result.buffer_exhausted=true;return result;}
                buffer.records[*slot]=generate_world_contact_candidate(load(pairs.words.data()+12+8*i),load(pairs.words.data()+16+8*i),
                    load(pairs.words.data()+8),body,settings.world_body,material,(volume.tag<<16)|triangle.packed_surface,backend.feature);
                if(buffer.last_is_duplicate(backend.feature)){--buffer.count;++result.duplicate;}
                else ++result.published;
            }
        }
    }
    return result;
}
} // namespace skate3::research
