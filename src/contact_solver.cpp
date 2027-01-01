#include "skate3/contact_solver.hpp"
#include "skate3/rotation_probe.hpp"
#include "vmx_reference_fast.hpp"
#include <bit>
#include <stdexcept>

namespace skate3::research {
namespace {
using V=VectorWords;
float f(std::uint32_t value){return std::bit_cast<float>(value);}
std::uint32_t u(float value){return std::bit_cast<std::uint32_t>(value);}
float flush(float value){const auto bits=u(value);return f((bits&0x7F800000)==0?bits&0x80000000:bits);}
bool ge(float a,float b){return flush(a)>=flush(b);}
void validate(ContactOps ops){
    if(!ops.vector.add || !ops.vector.multiply || !ops.vector.fused_multiply_add ||
       !ops.negative_multiply_subtract || !ops.greater_equal)
        throw std::invalid_argument("Incomplete contact arithmetic backend");
}
V load(const auto& words,std::size_t row){const auto i=row*4;return {words[i],words[i+1],words[i+2],words[i+3]};}
void store(auto& words,std::size_t row,const V& value){for(unsigned i=0;i<4;++i)words[row*4+i]=value[i];}
struct Ops {
    ContactOps ops;
    float add(float a,float b)const{return ops.vector.add(a,b);}
    float sub(float a,float b)const{return add(a,f(u(b)^0x80000000));}
    float madd(float a,float b,float c)const{return ops.vector.fused_multiply_add(a,b,c);}
    float nmsub(float a,float b,float c)const{return ops.negative_multiply_subtract(a,b,c);}
    bool ge(float a,float b)const{return ops.greater_equal(a,b);}
    V point(V arm,V linear,V angular)const{
        V out{};
        for(unsigned i=0;i<4;++i){
            const auto next=i==3?3:(i+1)%3,previous=i==3?3:(i+2)%3;
            const float first=madd(f(angular[next]),f(arm[previous]),f(linear[i]));
            out[i]=u(nmsub(f(angular[previous]),f(arm[next]),first));
        }
        return out;
    }
};
// HOST performance (vmx_reference_fast.hpp, research/PERFORMANCE.md): the reference backend's operations inline (no per-lane calls
// through function pointers); NaN operands take the backend's own functions. Bit-identical to Ops over reference_contact_candidate().
struct FastOps {
    ContactOps ops;
    fast::Scalar<ContactOps> s{ops};
    FastOps(ContactOps o):ops(o){}
    FastOps(const FastOps&)=delete; // s refers to this object's ops
    float add(float a,float b)const{return s.add(a,b);}
    float sub(float a,float b)const{return add(a,f(u(b)^0x80000000));}
    float madd(float a,float b,float c)const{return s.fused(a,b,c);}
    float nmsub(float a,float b,float c)const{return s.nmsub(a,b,c);}
    bool ge(float a,float b)const{return flush(a)>=flush(b);}
    V point(V arm,V linear,V angular)const{
        V out{};
        for(unsigned i=0;i<4;++i){
            const auto next=i==3?3:(i+1)%3,previous=i==3?3:(i+2)%3;
            const float first=madd(f(angular[next]),f(arm[previous]),f(linear[i]));
            out[i]=u(nmsub(f(angular[previous]),f(arm[next]),first));
        }
        return out;
    }
};
template<class O> ContactTrace contact_iteration(const O& op,ContactWords& record,ReactionWords& a,ReactionWords& b);
bool fast_reference(const ContactOps& o){
    if(!fast::active())return false;
    static const ContactOps r=reference_contact_candidate();
    return o.vector.add==r.vector.add && o.vector.multiply==r.vector.multiply && o.vector.fused_multiply_add==r.vector.fused_multiply_add &&
           o.negative_multiply_subtract==r.negative_multiply_subtract && o.greater_equal==r.greater_equal;
}
}
ContactOps reference_contact_candidate(){
    const auto reference=reference_rotation_candidate();
    return {reference.scalar,reference.negative_multiply_subtract,ge};
}
ContactTrace contact_iteration_candidate(ContactWords& record,ReactionWords& a,ReactionWords& b,ContactOps backend){
    validate(backend);
    if(&a==&b)throw std::invalid_argument("Aliased contact reaction binding is unsupported by host API");
    return contact_iteration(Ops{backend},record,a,b);
}
namespace {
template<class O> ContactTrace contact_iteration(const O& op,ContactWords& record,ReactionWords& a,ReactionWords& b){
    const V arm_a=load(record,0),arm_b=load(record,1),old=load(record,5),target=load(record,6);
    const auto position_a=op.point(arm_a,load(a,1),load(a,3));
    const auto position_b=op.point(arm_b,load(b,1),load(b,3));
    const auto velocity_a=op.point(arm_a,load(a,0),load(a,2));
    const auto velocity_b=op.point(arm_b,load(b,0),load(b,2));
    ContactTrace trace;
    for(unsigned i=0;i<4;++i){
        trace.position_error[i]=u(op.sub(f(position_b[i]),f(position_a[i])));
        const float velocity=op.sub(f(velocity_b[i]),f(velocity_a[i]));
        trace.total_error[i]=u(op.add(velocity,f(trace.position_error[i])));
    }
    for(unsigned lane=0;lane<4;++lane){
        const auto& error=lane==3?trace.position_error:trace.total_error;
        float impulse=op.add(f(old[lane]),f(target[lane]));
        // Native VPERM duplicates the normal coefficient into the fourth
        // impulse lane. Packed friction/state W fields are NOT coefficients.
        const auto coefficient_lane=lane==3?0:lane;
        for(unsigned component=0;component<3;++component)
            impulse=op.madd(f(record[(2+component)*4+coefficient_lane]),f(error[component]),impulse);
        trace.candidate[lane]=u(impulse);
        // Friction uses the OLD normal impulse, never this pass's candidate.
        const float normal=lane==1 || lane==2?f(old[0]):0.f;
        const float upper=lane==0 || lane==3?f(0x7F7FFFFF):0.f;
        trace.static_low[lane]=u(op.nmsub(f(record[15]),normal,0.f));
        trace.static_high[lane]=u(op.madd(f(record[15]),normal,upper));
        trace.dynamic_low[lane]=u(op.nmsub(f(record[19]),normal,0.f));
        trace.dynamic_high[lane]=u(op.madd(f(record[19]),normal,upper));
        const auto low=op.ge(impulse,f(trace.static_low[lane]))?trace.candidate[lane]:trace.dynamic_low[lane];
        trace.next[lane]=op.ge(f(trace.static_high[lane]),impulse)?low:trace.dynamic_high[lane];
        trace.change[lane]=u(op.sub(f(trace.next[lane]),f(old[lane])));
    }
    store(record,5,trace.next);
    const auto apply=[&](ReactionWords& reaction,bool body_a){
        const auto response_row=body_a?8u:9u;
        const float inverse_mass=f(record[response_row*4+3]);
        auto linear=load(reaction,0),position=load(reaction,1),angular=load(reaction,2),orientation=load(reaction,3);
        for(unsigned lane=0;lane<4;++lane){
            float impulse=0.f;
            for(unsigned axis=0;axis<3;++axis)
                impulse=op.madd(f(record[(7+3*axis)*4+lane]),f(trace.change[axis]),impulse);
            const float position_impulse=op.madd(f(record[7*4+lane]),f(trace.change[3]),0.f);
            const auto apply_impulse=[&](float x,float scale,float previous){
                return body_a?op.madd(x,scale,previous):op.nmsub(x,scale,previous);
            };
            for(unsigned axis=0;axis<3;++axis)
                angular[lane]=u(apply_impulse(f(record[(response_row+3*axis)*4+lane]),f(trace.change[axis]),f(angular[lane])));
            orientation[lane]=u(apply_impulse(f(record[response_row*4+lane]),f(trace.change[3]),f(orientation[lane])));
            linear[lane]=u(apply_impulse(impulse,inverse_mass,f(linear[lane])));
            position[lane]=u(apply_impulse(position_impulse,inverse_mass,f(position[lane])));
        }
        store(reaction,0,linear);store(reaction,1,position);store(reaction,2,angular);store(reaction,3,orientation);
    };
    apply(a,true);apply(b,false);
    return trace;
}
// HOST performance (research/PERFORMANCE.md 9): contact_iteration's steps on four lanes at once, every value in a register. False: not clean (a NaN; for QuickRow an underflow too), nothing written (the pass then does the row with Row, after it with FastOps).
template<class Row> bool contact_row(ContactWords& record,ReactionWords& a,ReactionWords& b){
    using fast::kernel::zxy;using fast::kernel::yzx;using fast::kernel::splat;using fast::kernel::store;
    Row r;
    const auto row=[&](std::size_t n){return r.load(&record[4*n]);};
    const auto point=[&](__m128 arm,__m128 linear,__m128 angular){return r.nmsub(zxy(angular),yzx(arm),r.madd(yzx(angular),zxy(arm),linear));};
    const __m128 arm_a=row(0),arm_b=row(1),old=row(5);
    const __m128 linear_a=r.load(&a[0]),position_a=r.load(&a[4]),angular_a=r.load(&a[8]),orientation_a=r.load(&a[12]);
    const __m128 linear_b=r.load(&b[0]),position_b=r.load(&b[4]),angular_b=r.load(&b[8]),orientation_b=r.load(&b[12]);
    const __m128 position=r.sub(point(arm_b,position_b,orientation_b),point(arm_a,position_a,orientation_a));
    const __m128 total=r.add(r.sub(point(arm_b,linear_b,angular_b),point(arm_a,linear_a,angular_a)),position);
    // Lane 3 is the position impulse: the normal's coefficient, the position error.
    const auto add_axis=[&](__m128 coefficients,__m128 error,__m128 position_error,__m128 impulse){
        return r.madd(_mm_shuffle_ps(coefficients,coefficients,_MM_SHUFFLE(0,2,1,0)),_mm_blend_ps(error,position_error,8),impulse);};
    const __m128 c0=row(2),c1=row(3),c2=row(4);
    const __m128 impulse=add_axis(c2,splat<2>(total),splat<2>(position),add_axis(c1,splat<1>(total),splat<1>(position),
                         add_axis(c0,splat<0>(total),splat<0>(position),r.add(old,row(6)))));
    // Friction (lanes 1 and 2) uses the OLD normal impulse; the normal and the position lane go from 0 up.
    const __m128 normal=_mm_blend_ps(r.zero,splat<0>(old),6),upper=_mm_blend_ps(r.zero,fast::ps(_mm_set1_epi32(0x7F7FFFFF)),9);
    const __m128 static_low=r.nmsub(splat<3>(c1),normal,r.zero),static_high=r.madd(splat<3>(c1),normal,upper);
    const __m128 dynamic_low=r.nmsub(splat<3>(c2),normal,r.zero),dynamic_high=r.madd(splat<3>(c2),normal,upper);
    const __m128 low=_mm_blendv_ps(dynamic_low,impulse,_mm_cmpge_ps(impulse,static_low));
    const __m128 next=_mm_blendv_ps(dynamic_high,low,_mm_cmpge_ps(static_high,impulse));
    const __m128 change=r.sub(next,old);
    const __m128 n0=row(7),n1=row(10),n2=row(13);
    const __m128 push=r.madd(n2,splat<2>(change),r.madd(n1,splat<1>(change),r.madd(n0,splat<0>(change),r.zero)));
    const __m128 shift=r.madd(n0,splat<3>(change),r.zero);
    const __m128 a0=row(8),a1=row(11),a2=row(14),b0=row(9),b1=row(12),b2=row(15);
    const __m128 out_a[]{r.madd(push,splat<3>(a0),linear_a),r.madd(shift,splat<3>(a0),position_a),
        r.madd(a2,splat<2>(change),r.madd(a1,splat<1>(change),r.madd(a0,splat<0>(change),angular_a))),r.madd(a0,splat<3>(change),orientation_a)};
    const __m128 out_b[]{r.nmsub(push,splat<3>(b0),linear_b),r.nmsub(shift,splat<3>(b0),position_b),
        r.nmsub(b2,splat<2>(change),r.nmsub(b1,splat<1>(change),r.nmsub(b0,splat<0>(change),angular_b))),r.nmsub(b0,splat<3>(change),orientation_b)};
    if(!r.clean(impulse,static_low,static_high,dynamic_low,dynamic_high,next,out_a[0],out_a[1],out_a[2],out_a[3],out_b[0],out_b[1],out_b[2],out_b[3]))return false;
    store(&record[20],next);
    for(std::size_t i=0;i<4;++i){store(&a[4*i],out_a[i]);store(&b[4*i],out_b[i]);}
    return true;
}
}
void solve_contact_pass(std::span<ContactConstraint> contacts,std::span<ReactionWords> reactions,ContactOps ops){
    validate(ops);
    for(const auto& contact:contacts)
        if(contact.reaction_a>=reactions.size() || contact.reaction_b>=reactions.size() || contact.reaction_a==contact.reaction_b)
            throw std::invalid_argument("Invalid host contact reaction binding");
    if(fast_reference(ops)){
        const FastOps op{ops};
        const auto solve=[&](ContactConstraint& contact){
            auto& a=reactions[contact.reaction_a];auto& b=reactions[contact.reaction_b];
            if(!contact_row<fast::kernel::Row>(contact.words,a,b))contact_iteration(op,contact.words,a,b);
        };
        if(!fast::has_fma3){for(auto& contact:contacts)solve(contact);return;}
        const unsigned usual=_mm_getcsr(),quick=fast::kernel::quick_mxcsr(usual);
        _mm_setcsr(quick);
        for(auto& contact:contacts){
            if(contact_row<fast::kernel::QuickRow>(contact.words,reactions[contact.reaction_a],reactions[contact.reaction_b]))continue;
            _mm_setcsr(usual);solve(contact);_mm_setcsr(quick);
        }
        _mm_setcsr(usual);
        return;
    }
    for(auto& contact:contacts)
        contact_iteration_candidate(contact.words,reactions[contact.reaction_a],reactions[contact.reaction_b],ops);
}
ContactOutput replay_contact(const ContactSnapshot& capture,ContactOps ops){
    auto out=capture.input;contact_iteration_candidate(out.contact,out.a,out.b,ops);return out;
}
std::vector<WordDifference> compare(const ContactOutput& expected,const ContactOutput& actual){
    std::vector<WordDifference> differences;std::uint32_t word=0;
    const auto section=[&](const auto& a,const auto& b){for(std::size_t i=0;i<a.size();++i,++word)if(a[i]!=b[i])differences.push_back({word,a[i],b[i]});};
    section(expected.contact,actual.contact);section(expected.a,actual.a);section(expected.b,actual.b);
    return differences;
}
}
