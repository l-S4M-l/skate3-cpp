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
}
void solve_contact_pass(std::span<ContactConstraint> contacts,std::span<ReactionWords> reactions,ContactOps ops){
    validate(ops);
    for(const auto& contact:contacts)
        if(contact.reaction_a>=reactions.size() || contact.reaction_b>=reactions.size() || contact.reaction_a==contact.reaction_b)
            throw std::invalid_argument("Invalid host contact reaction binding");
    if(fast_reference(ops)){
        const FastOps op{ops};
        for(auto& contact:contacts)contact_iteration(op,contact.words,reactions[contact.reaction_a],reactions[contact.reaction_b]);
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
