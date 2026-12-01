#include "skate3/world_contacts.hpp"
#include "skate3/body_update.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
using namespace skate3;
using namespace skate3::research;
namespace {
unsigned checks{};
void check(bool b,const char* why){++checks;if(!b)throw std::runtime_error(why);}
std::uint32_t u(float v){return std::bit_cast<std::uint32_t>(v);}
float f(std::uint32_t v){return std::bit_cast<float>(v);}
VectorWords v(float x,float y,float z,float w=0){return {u(x),u(y),u(z),u(w)};}
void put(auto& words,std::size_t offset,const VectorWords& value){std::copy(value.begin(),value.end(),words.begin()+offset);}
UncompiledContact point(float x,float z,float depth=0){
    UncompiledContact c;put(c.words,0,v(x,depth,z));put(c.words,4,v(x,0,z));put(c.words,8,v(0,1,0));c.words[3]=1;c.words[7]=2;return c;
}
void analytic(){
    const auto q=reference_query_candidate();const auto ops=q.feature;const ContactSink sink=[](auto){};
    TempContactBuffer b;b.capacity=100;b.distance_squared_threshold=u(.25f);
    check(b.allocate(sink,ops)==0,"First slot");b.records[0]=point(0,0);
    check(!b.last_is_duplicate(ops),"First contact is not duplicate");
    b.allocate(sink,ops);b.records[1]=point(.25f,0);
    check(b.last_is_duplicate(ops)&&b.count==2&&b.dropped==1,"Duplicate caller owns decrement");
    b.records[1]=point(.5f,0);check(!b.last_is_duplicate(ops),"Distance threshold is strict");
    b.records[1]=point(0,0);b.records[1].words[7]=3;check(!b.last_is_duplicate(ops),"Both body IDs must match");
    b.records[1]=point(0,0);put(b.records[1].words,8,v(1,0,0));check(!b.last_is_duplicate(ops),"Different normals retained");
    b.distance_squared_threshold=u(-1);b.records[1]=point(0,0);check(!b.last_is_duplicate(ops),"Negative disables duplicate filtering");
    b.distance_squared_threshold=u(1);b.deferred_reduction=1;check(!b.last_is_duplicate(ops),"Deferred mode disables immediate filtering");
    b={};b.capacity=100;b.count=50;check(!b.allocate(sink,ops)&&b.full==1&&b.dropped==0,"Physical full without flush does not count first drop");
    check(!b.allocate(sink,ops)&&b.dropped==0,"Physical-full path remains distinct from total capacity");
    b.capacity=50;check(!b.allocate(sink,ops)&&b.dropped==1,"Total capacity increments dropped");
    b={};b.capacity=100;b.count=50;b.allow_flush=1;unsigned published{};
    check(b.allocate([&](auto s){published=static_cast<unsigned>(s.size());},ops)==0&&published==50&&b.flushed==50&&b.count==1,"Full physical buffer publishes before new slot");
    b={};b.count=1;b.flushed=0xffffffffu;b.capacity=1;check(b.allocate(sink,ops)==1,"Total count addition wraps as native u32");
    auto a=point(0,0),c=point(1,0,.02f);
    check(coplanar_contacts_candidate(a,c,ops),"Coplanarity uses smaller of two plane offsets");
    c.words[5]=u(.02f);check(!coplanar_contacts_candidate(a,c,ops),"Both excessive offsets reject");
    std::array<VectorWords,5> points{v(0,0,0),v(2,0,0),v(2,0,2),v(0,0,2),v(1,0,1)};
    auto other=points;other[4][1]=u(1);std::array<std::uint32_t,4> selected{77,78,79,80};
    const auto length=select_contact_points_candidate(points,other,v(0,1,0),selected,ops);
    check(length==4&&selected[0]==4,"Deepest point selected first");
    std::array<VectorWords,1> single{v(0,0,0)};selected={77,78,79,80};
    check(select_contact_points_candidate(single,single,v(0,1,0),selected,ops)==1&&selected==std::array<std::uint32_t,4>{0,78,79,80},"Single selection preserves unwritten slots");
    b={};b.count=6;for(unsigned i=0;i<6;++i)b.records[i]=point(static_cast<float>(i),0);
    b.records[5].words[3]=0x7f800001;b.records[5].words[7]=0x7f800002;b.records[5].words[23]=0x7f800003;
    b.records[5].words[33]=0x7f800004;const auto tail=b.records[5];b.reduce(ops);
    check(b.count==3,"Collinear group reduces to endpoints plus separate body pair");
    check(b.records[2].words[3]==0x7f800001&&b.records[2].words[7]==0x7f800002&&b.records[2].words[23]==0x7f800003&&b.records[2].words[33]==0x7fc00004,"Compaction quiets only floating sNaN fields");
    check(b.records[5].words==tail.words,"Discarded tail not cleared");
    ContactBodyInput ba,bb;ba.contact_id=11;bb.contact_id=22;put(ba.words,4,v(0,0,0));put(bb.words,4,v(0,0,0));
    ba.words[7]=31;bb.words[7]=32;put(ba.words,8,v(1,0,0));put(ba.words,28,v(1,0,0,1));ba.words[35]=4;
    auto contact=generate_world_contact_candidate(v(0,0,0),v(0,0,0),v(0,1,0),ba,bb,{u(.5f),u(.25f),u(.125f)},99,ops);
    check(contact.words[3]==11&&contact.words[7]==22&&contact.words[27]==31&&contact.words[31]==32&&contact.words[23]==99,"Producer IDs and workspaces copied independently");
    check(f(contact.words[20])==-1&&std::fabs(f(contact.words[14])+1)<.002f&&std::fabs(f(contact.words[16])+1)<.002f,"Point velocity B minus A and tangent orientation");
    put(ba.words,8,v(0,0,0));contact=generate_world_contact_candidate(v(0,0,0),v(0,0,0),v(0,1,0),ba,bb,{},0,ops);
    check(std::fabs(f(contact.words[12])-1)<.002f&&std::fabs(f(contact.words[18])+1)<.002f,"Native X projection fallback at zero relative velocity");
    Triangle t;t.points={Vec3{0,0,0},Vec3{0,0,4},Vec3{4,0,0}};t.has_edges=true;t.edges={0x20,0x20,0x20};t.one_sided=true;
    WorldTriangleInput tri{triangle_gp_instance(build_world_gp_triangle(t,tu3_words::crt_normal_threshold,ops),0),static_cast<std::uint16_t>(5|(9<<7))};
    WorldMovingVolume vol;vol.gp=sphere_gp_instance(v(1,.45f,1,1),u(.5f),0,0);vol.native_type=1;vol.query_box={v(0,-1,0),v(2,2,2)};
    vol.material={u(.25f),u(.75f),u(.5f)};vol.tag=0x12345678;
    WorldDispatchSettings settings;settings.world_body=bb;settings.world_material={u(.5f),u(.25f),u(.125f)};
    settings.normal_threshold=tu3_words::crt_normal_threshold;settings.maximum_separating_distance=u(.1f);
    settings.fixup={u(1),0,false,tu3_words::initial_face_tolerance,tu3_words::initial_face_tolerance};
    const std::array<ContactBodyInput,1> bodies{ba};std::array<WorldMovingVolume,1> volumes{vol};std::array<WorldTriangleInput,2> triangles{tri,tri};
    b={};b.capacity=100;b.distance_squared_threshold=u(.01f);
    auto result=dispatch_world_triangles_candidate(triangles,volumes,bodies,settings,b,sink,q);
    check(result.queried==2&&result.published==1&&result.duplicate==1&&b.count==1,"Dispatch publishes query pair and retains unique contact");
    check(b.records[0].words[23]==((vol.tag<<16)|tri.packed_surface)&&b.records[0].words[11]==u(.125f)&&b.records[0].words[15]==u(.5f)&&b.records[0].words[19]==u(.75f),"Native packed tag and material combines");
    check(b.flushed==0,"Dispatch does not flush at end");
    ContactWords compiled;check(build_contact_candidate(b.records[0],tu3_words::prediction_step,compiled,reference_contact_build_candidate()),"Accepted native world record feeds existing builder");
    ReactionWords ra{},rb{};contact_iteration_candidate(compiled,ra,rb,reference_contact_candidate());
    check(std::isfinite(f(ra[1])),"World record reaches contact iteration");
    auto updated=ba.words;updated[3]=u(1);SimulationWords simulation{};simulation[40]=tu3_words::prediction_step;simulation[41]=u(60);
    InertiaWords inertia{};inertia[0]=inertia[1]=inertia[2]=inertia[5]=u(1);inertia[6]=inertia[7]=u(100);
    dynamic_update_candidate(updated,ra,simulation,inertia,reference_body_candidate());
    check(ra==ReactionWords{}&&std::isfinite(f(updated[5])),"Dispatch to builder to solver to body consumes reactions");
    std::array<std::uint32_t,1> bits{1u<<9};WorldExclusionTable exclusion{32,bits};settings.surface_exclusions=&exclusion;
    result=dispatch_world_triangles_candidate(triangles,volumes,bodies,settings,b,sink,q);check(result.filtered==2&&result.queried==0,"Packed surface category exclusion");
    { // ==== water ==== TU3 surfcull (sub_82767D60): 21 x 14, only (7, 12) and (16, 12) set; the released board falls through water
        const auto& cull=native_surface_culling_table();
        check(cull.stride==14&&cull.words.size()==10,"Surface culling table is 21 groups x 14 surfaces");
        std::size_t set=0;for(std::uint32_t g=0;g<21;++g)for(std::uint32_t s=0;s<14;++s){const auto i=g*14+s;if(cull.words[i>>5]&(1u<<(i&31)))++set;}
        check(set==2&&(cull.words[110>>5]&(1u<<(110&31)))&&(cull.words[236>>5]&(1u<<(236&31))),"Only groups 7 and 16 cull surface 12");
        auto water=triangles;for(auto& w:water)w.packed_surface=static_cast<std::uint16_t>(0x37|(12<<7)); // University's water tag 0637
        auto ground=triangles;for(auto& w:ground)w.packed_surface=static_cast<std::uint16_t>(0x04|(1<<7));
        settings.surface_exclusions=&cull;
        for(const std::uint32_t group:{4u,5u,6u,7u,16u,17u}){auto moving=volumes;moving[0].group=group;
            b={};b.capacity=100;b.distance_squared_threshold=u(.01f);
            result=dispatch_world_triangles_candidate(water,moving,bodies,settings,b,sink,q);
            const bool culled=group==7u||group==16u;
            check(culled?(result.filtered==2&&result.queried==0&&b.count==0):(result.filtered==0&&result.queried==2&&b.count==1),"Water culled for groups 7 / 16 only");
            b={};b.capacity=100;b.distance_squared_threshold=u(.01f);
            result=dispatch_world_triangles_candidate(ground,moving,bodies,settings,b,sink,q);
            check(result.filtered==0&&result.queried==2&&b.count==1,"Ordinary ground unchanged for every group");}
        settings.surface_exclusions=nullptr;b={};b.capacity=100;b.distance_squared_threshold=u(.01f);
    }
    bits[0]=1u<<3;settings.surface_exclusions=nullptr;settings.group_exclusions=&exclusion;settings.world_group_column=3;
    result=dispatch_world_triangles_candidate(triangles,volumes,bodies,settings,b,sink,q);check(result.filtered==2,"World group column exclusion");settings.group_exclusions=nullptr;
    volumes[0].query_box={v(8,8,8),v(9,9,9)};result=dispatch_world_triangles_candidate(triangles,volumes,bodies,settings,b,sink,q);
    check(result.box_rejected==2&&result.queried==0,"Unpadded world triangle AABB gate");volumes[0]=vol;
    b={};b.capacity=0;result=dispatch_world_triangles_candidate(triangles,volumes,bodies,settings,b,sink,q);
    check(result.buffer_exhausted&&result.visited==1&&b.dropped==1,"Allocation failure returns entire dispatch immediately");
    auto skipped=vol;skipped.skip=1;std::array<WorldMovingVolume,2> multiple{vol,skipped};
    result=dispatch_world_triangles_candidate(triangles,multiple,bodies,settings,b,sink,q);check(result.filtered==4,"Eligibility false allowed only when original volume count is one");
    volumes[0].native_type=6;result=dispatch_world_triangles_candidate(triangles,volumes,bodies,settings,b,sink,q);check(result.filtered==2,"Native type six skipped before GP dispatch");
    auto second=vol;second.gp=sphere_gp_instance(v(1.5f,.45f,1,1),u(.5f),0,0);second.tag=2;second.eligible=1;
    vol.eligible=1;std::array<WorldMovingVolume,2> ordered_volumes{vol,second};auto ordered_triangles=triangles;
    ordered_triangles[0].packed_surface=11;ordered_triangles[1].packed_surface=22;
    b={};b.capacity=100;b.distance_squared_threshold=u(-1);
    result=dispatch_world_triangles_candidate(ordered_triangles,ordered_volumes,bodies,settings,b,sink,q);
    check(result.published==4&&b.records[0].words[23]==((vol.tag<<16)|11)&&b.records[1].words[23]==((2u<<16)|11)&&
          b.records[2].words[23]==((vol.tag<<16)|22)&&b.records[3].words[23]==((2u<<16)|22),"Triangle-major then moving-volume order retained");
    volumes[0]=vol;volumes[0].material.restitution=0x7f800001;settings.world_material.restitution=0x7f800123;
    settings.world_material.static_friction=0x7f800124;b={};b.capacity=100;b.distance_squared_threshold=u(-1);
    result=dispatch_world_triangles_candidate(std::span(triangles).first(1),volumes,bodies,settings,b,sink,q);
    check(result.published==1&&b.records[0].words[11]==0x7fc00123&&b.records[0].words[15]==0x7fc00124,"Unordered material selects world operand and quiets scalar sNaN stores");
}
// Deterministic, libm-free differential corpus, all words serialized BE.
void word(std::ostream& out,std::uint32_t x){for(int shift=24;shift>=0;shift-=8)out.put(static_cast<char>(x>>shift));}
std::uint32_t word(std::istream& in){std::uint32_t x{};for(unsigned i=0;i<4;++i){const int c=in.get();if(c<0)throw std::runtime_error("Truncated corpus");x=(x<<8)|static_cast<unsigned>(c);}return x;}
template<class A>void words(std::ostream& out,const A& a){for(auto x:a)word(out,x);}
template<class A>void words(std::istream& in,A& a){for(auto& x:a)x=word(in);}
struct Case {TempContactBuffer buffer;VectorWords a{},b{},normal{};ContactBodyInput ba,bb;ContactMaterialWords material;std::uint32_t tag{};};
void io(std::ostream& o,const Case& c){const auto& b=c.buffer;words(o,std::array<std::uint32_t,8>{b.count,b.flushed,b.capacity,b.dropped,b.distance_squared_threshold,b.allow_flush,b.deferred_reduction,b.full});for(const auto& r:b.records)words(o,r.words);words(o,c.a);words(o,c.b);words(o,c.normal);words(o,c.ba.words);word(o,c.ba.contact_id);words(o,c.bb.words);word(o,c.bb.contact_id);words(o,std::array<std::uint32_t,4>{c.material.static_friction,c.material.dynamic_friction,c.material.restitution,c.tag});}
Case read(std::istream& in){Case c;auto& b=c.buffer;b.count=word(in);b.flushed=word(in);b.capacity=word(in);b.dropped=word(in);b.distance_squared_threshold=word(in);b.allow_flush=static_cast<std::uint8_t>(word(in));b.deferred_reduction=static_cast<std::uint8_t>(word(in));b.full=static_cast<std::uint8_t>(word(in));for(auto& r:b.records)words(in,r.words);words(in,c.a);words(in,c.b);words(in,c.normal);words(in,c.ba.words);c.ba.contact_id=word(in);words(in,c.bb.words);c.bb.contact_id=word(in);c.material={word(in),word(in),word(in)};c.tag=word(in);return c;}
void corpus(const char* path){std::ofstream out(path,std::ios::binary);if(!out)throw std::runtime_error("Cannot write corpus");out.write("SK3WCR01",8);word(out,512);std::uint32_t state=0xa27b316d;
    auto next=[&](){state^=state<<13;state^=state>>17;state^=state<<5;return state;};
    auto val=[&](){return u(static_cast<float>(static_cast<int>(next()%513)-256)/32.f);};
    for(unsigned i=0;i<512;++i){Case c;auto& b=c.buffer;b.count=i%51;b.capacity=i%4?100:10;b.flushed=i%7?0:80;b.dropped=next();b.distance_squared_threshold=i%3?u(.0625f):u(-1);b.allow_flush=static_cast<std::uint8_t>(i%2);b.deferred_reduction=static_cast<std::uint8_t>((i/2)%2);b.full=static_cast<std::uint8_t>(i%17==0);
        for(unsigned j=0;j<50;++j){auto& r=b.records[j];for(auto& x:r.words)x=val();put(r.words,0,v(static_cast<float>(j%4),0,static_cast<float>(j/4)));put(r.words,4,v(static_cast<float>(j%4),0,static_cast<float>(j/4)));put(r.words,8,v(0,1,0));r.words[3]=j/25;r.words[7]=7;r.words[23]=next();if(j%9==0)r.words[33]=0x7f800123;}
        for(auto* body:{&c.ba,&c.bb}){for(auto& x:body->words)x=val();body->contact_id=next();body->words[7]=next();body->words[35]=4;}
        for(auto* p:{&c.a,&c.b})for(auto& x:*p)x=val();
        const std::array<VectorWords,4> normals{v(0,1,0),v(1,0,0),v(.6f,.8f,0),v(.48f,.64f,.6f)};c.normal=normals[i%4];
        if(i%8==0){put(c.ba.words,8,v(0,0,0));put(c.bb.words,8,v(0,0,0));put(c.ba.words,12,v(0,0,0));put(c.bb.words,12,v(0,0,0));}
        c.material={u(.5f),u(.25f),u(.125f)};c.tag=next();io(out,c);
    }
}
void university(const char* path,const char* output){
    const auto asset=load_collision_asset(path);const auto q=reference_query_candidate();
    TempContactBuffer history;history.capacity=100000;history.allow_flush=1;history.deferred_reduction=1;history.distance_squared_threshold=u(-1);
    unsigned flush_count{},accepted{},published{},compiled_count{};std::vector<Case> cases;
    const ContactSink sink=[&](auto records){flush_count+=static_cast<unsigned>(records.size());};
    WorldDispatchSettings settings;settings.maximum_separating_distance=u(.125f);settings.normal_threshold=tu3_words::crt_normal_threshold;
    settings.fixup={u(1),0,false,tu3_words::initial_face_tolerance,tu3_words::initial_face_tolerance};
    settings.world_material={u(.5f),u(.25f),u(.125f)};settings.world_body.contact_id=2;
    std::array<ContactBodyInput,1> bodies{};bodies[0].contact_id=1;bodies[0].words[7]=3;
    put(bodies[0].words,28,v(1,0,0,1));put(bodies[0].words,32,v(1,1,0));bodies[0].words[35]=4;
    settings.world_body.words[7]=4;
    std::uint64_t query_count{};
    for(std::size_t i=0;i<65536;++i){
        const auto& t=asset.triangles[i*asset.triangles.size()/65536];
        const auto triangle=triangle_gp_instance(build_world_gp_triangle(t,settings.normal_threshold,q.feature),0);
        const VectorWords normal{triangle.words[4],triangle.words[5],triangle.words[6],0};
        VectorWords centre{};
        const float p[3][3]={{t.points[0].x,t.points[0].y,t.points[0].z},{t.points[1].x,t.points[1].y,t.points[1].z},{t.points[2].x,t.points[2].y,t.points[2].z}};
        for(unsigned k=0;k<3;++k)centre[k]=u((p[0][k]+p[1][k]+p[2][k])/3.f+f(normal[k])*.375f);
        centre[3]=u(1);put(bodies[0].words,4,centre);bodies[0].words[7]=3;
        const std::array<VectorWords,4> velocities{v(0,0,0),v(1,-1,0),v(.5f,0,1),v(-1,.25f,.5f)};put(bodies[0].words,8,velocities[i%4]);
        WorldMovingVolume volume;volume.gp=sphere_gp_instance(centre,u(.5f),0,0);volume.native_type=1;volume.material=settings.world_material;
        volume.query_box={v(f(centre[0])-1,f(centre[1])-1,f(centre[2])-1),v(f(centre[0])+1,f(centre[1])+1,f(centre[2])+1)};
        const std::array<WorldMovingVolume,1> volumes{volume};const std::array<WorldTriangleInput,1> triangles{WorldTriangleInput{triangle,t.surface}};
        const auto before=history;
        const auto result=dispatch_world_triangles_candidate(triangles,volumes,bodies,settings,history,sink,q);
        query_count+=result.queried;accepted+=static_cast<unsigned>(result.accepted_pairs);published+=static_cast<unsigned>(result.published);
        check(!result.buffer_exhausted,"University fixture capacity not exhausted");
        if(!result.published)continue;
        const auto& record=history.records[history.count-1];
        ContactWords compiled{};check(build_contact_candidate(record,tu3_words::prediction_step,compiled,reference_contact_build_candidate()),"University generated record compiles");
        ReactionWords ra{},rb{};contact_iteration_candidate(compiled,ra,rb,reference_contact_candidate());++compiled_count;
        for(auto x:ra)check(std::isfinite(f(x)),"University contact solver reaction finite");
        auto updated=bodies[0].words;updated[3]=u(1);SimulationWords simulation{};simulation[40]=tu3_words::prediction_step;simulation[41]=u(60);
        InertiaWords inertia{};inertia[0]=inertia[1]=inertia[2]=inertia[5]=u(1);inertia[6]=inertia[7]=u(100);
        dynamic_update_candidate(updated,ra,simulation,inertia,reference_body_candidate());
        check(ra==ReactionWords{},"University body update consumes reactions");
        for(auto w:{4u,5u,6u,8u,9u,10u})check(std::isfinite(f(updated[w])),"University body position/velocity finite");
        if(cases.size()<1024){Case c;c.buffer=before;std::copy_n(record.words.begin(),4,c.a.begin());std::copy_n(record.words.begin()+4,4,c.b.begin());std::copy_n(record.words.begin()+8,4,c.normal.begin());
            c.ba=bodies[0];c.bb=settings.world_body;c.material=settings.world_material;c.tag=t.surface;cases.push_back(c);}
    }
    history.flush(sink,q.feature);
    std::ofstream out(output,std::ios::binary);if(!out)throw std::runtime_error("Cannot write University corpus");out.write("SK3WCR01",8);word(out,static_cast<std::uint32_t>(cases.size()));for(const auto& c:cases)io(out,c);
    std::cout<<"University synthetic sphere placements: visited=65536 queried="<<query_count<<" accepted="<<accepted<<" published="<<published<<" retained_flushed="<<flush_count<<" builder_solver_body="<<compiled_count<<" corpus="<<cases.size()<<'\n';
}
void evaluate(const char* input,const char* output,FeatureOps ops){std::ifstream in(input,std::ios::binary);std::ofstream out(output,std::ios::binary);char magic[8];if(!in.read(magic,8)||std::string(magic,8)!="SK3WCR01")throw std::runtime_error("Invalid corpus");const auto n=word(in);if(n>4096)throw std::runtime_error("Oversized corpus");
    for(unsigned i=0;i<n;++i){auto c=read(in);auto& b=c.buffer;std::vector<UncompiledContact> flushed;
        const auto generated=generate_world_contact_candidate(c.a,c.b,c.normal,c.ba,c.bb,c.material,c.tag,ops);
        const bool duplicate=b.count?b.last_is_duplicate(ops):false;if(duplicate)--b.count;
        const ContactSink sink=[&](auto s){flushed.insert(flushed.end(),s.begin(),s.end());};
        const auto slot=b.allocate(sink,ops);if(slot)b.records[*slot]=generated;b.flush(sink,ops);
        words(out,std::array<std::uint32_t,11>{static_cast<std::uint32_t>(duplicate),slot?static_cast<std::uint32_t>(*slot):0xffffffffu,b.count,b.flushed,b.capacity,b.dropped,b.distance_squared_threshold,b.allow_flush,b.deferred_reduction,b.full,static_cast<std::uint32_t>(flushed.size())});
        words(out,generated.words);for(const auto& r:b.records)words(out,r.words);
        flushed.resize(51);for(const auto& r:flushed)words(out,r.words);
    }
    if(in.peek()!=std::char_traits<char>::eof())throw std::runtime_error("Trailing corpus data");
}
}
int main(int argc,char** argv){try{analytic();if(argc==3&&std::string(argv[1])=="--export-corpus")corpus(argv[2]);else if(argc==4&&std::string(argv[1])=="--university")university(argv[2],argv[3]);else if(argc==4&&std::string(argv[1])=="--evaluate-corpus")evaluate(argv[2],argv[3],reference_feature_candidate());else if(argc==4&&std::string(argv[1])=="--evaluate-corpus-rust-policy")evaluate(argv[2],argv[3],rust_policy_feature_candidate());else if(argc!=1)throw std::runtime_error("Invalid arguments");std::cout<<"PASS "<<checks<<" world contact checks\n";}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
