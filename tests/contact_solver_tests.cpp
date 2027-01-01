#include "skate3/contact_solver.hpp"
#include "skate3/body_update.hpp"
#include "skate3/joint_solver.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>

namespace {
using namespace skate3::research;
unsigned checks=0;
void require(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
std::uint32_t u(float value){return std::bit_cast<std::uint32_t>(value);}
float f(std::uint32_t value){return std::bit_cast<float>(value);}
void vector(auto& words,std::size_t row,std::array<float,4> values){for(unsigned i=0;i<4;++i)words[row*4+i]=u(values[i]);}
ContactSnapshot fixture(){
    ContactSnapshot s;auto& c=s.input.contact;c[3]=0x11111111;c[7]=0x22222222;
    c[11]=0xDEADBEEF;c[15]=u(.5f);c[19]=u(.25f);
    vector(c,6,{2,0,0,1});vector(c,7,{1,0,0,0});vector(c,10,{0,1,0,0});vector(c,13,{0,0,1,0});
    c[35]=c[39]=u(1); // response row 8/9 W: inverse mass
    s.expected.contact=c;vector(s.expected.contact,5,{2,0,0,1});
    vector(s.expected.a,0,{2,0,0,0});vector(s.expected.a,1,{1,0,0,0});
    vector(s.expected.a,2,{0,0,0,2});vector(s.expected.a,3,{0,0,0,1});
    s.expected.b={u(-2.f),0x80000000,0x80000000,0x80000000,
                  u(-1.f),0x80000000,0x80000000,0x80000000,
                  0x80000000,0x80000000,0x80000000,u(-2.f),
                  0x80000000,0x80000000,0x80000000,u(-1.f)};
    return s;
}
template<class F>void rejects(F action,const char* why){bool rejected=false;try{action();}catch(const std::exception&){rejected=true;}require(rejected,why);}
void append_word(std::vector<std::uint8_t>& bytes,std::uint32_t value,bool little=false){
    for(unsigned i=0;i<4;++i)bytes.push_back(static_cast<std::uint8_t>(value>>((little?i:3-i)*8)));
}
void append_output(std::vector<std::uint8_t>& bytes,const ContactOutput& out){
    for(auto value:out.contact)append_word(bytes,value);
    for(auto value:out.a)append_word(bytes,value);
    for(auto value:out.b)append_word(bytes,value);
}
std::vector<std::uint8_t> encode(const ContactSnapshot& capture){
    std::vector<std::uint8_t> bytes={'S','K','3','C','T','C','0','1'};
    append_word(bytes,1,true);append_word(bytes,1,true);append_word(bytes,static_cast<std::uint32_t>(capture.origin),true);append_word(bytes,0,true);
    bytes.insert(bytes.end(),capture.image_sha256.begin(),capture.image_sha256.end());
    append_output(bytes,capture.input);append_output(bytes,capture.expected);return bytes;
}
void write(const std::filesystem::path& path,const std::vector<std::uint8_t>& bytes,bool fresh=false){
    if(fresh && std::filesystem::exists(path))throw std::runtime_error("Refusing existing output file");
    std::ofstream file(path,std::ios::binary|std::ios::trunc);
    if(!file.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size())))throw std::runtime_error("Cannot write test artifact");
}
struct Temporary {
    std::filesystem::path directory=std::filesystem::temp_directory_path()/("skate3-contact-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Temporary(){if(!std::filesystem::create_directory(directory))throw std::runtime_error("Temporary directory collision");}
    ~Temporary(){std::error_code ec;std::filesystem::remove(directory/"test.s3contact",ec);std::filesystem::remove(directory,ec);}
};
std::vector<ContactOutput> corpus(){
    std::vector<ContactOutput> inputs;std::uint32_t seed=0xC0FFEE;
    const auto next=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return seed;};
    // First half: dyadic values and exact cancellations. Second half: arbitrary
    // mantissas with bounded exponents to exercise FMA rounding. Not gameplay.
    for(unsigned n=0;n<128;++n){
        ContactOutput c;
        const auto fill=[&](auto& words){for(auto& word:words){
            if(n<64)word=u(static_cast<float>(static_cast<int>(next()%65)-32)/16.f);
            else {const auto bits=next();word=(bits&0x807FFFFF)|((121+next()%9)<<23);}
        }};
        fill(c.contact);fill(c.a);fill(c.b);
        c.contact[3]=0x11111111;c.contact[7]=0x22222222;
        c.contact[15]=u(.5f);c.contact[19]=u(.25f);c.contact[20]=u(1.f+static_cast<float>(n%4));
        c.contact[35]=u(1);c.contact[39]=u(.5f);
        inputs.push_back(c);
    }
    return inputs;
}
std::vector<std::uint8_t> encode_corpus(const std::vector<ContactOutput>& rows){
    std::vector<std::uint8_t> bytes={'S','K','3','C','T','R','0','1'};append_word(bytes,static_cast<std::uint32_t>(rows.size()),true);
    for(const auto& row:rows)append_output(bytes,row);return bytes;
}
std::vector<ContactOutput> read_corpus(const std::filesystem::path& path){
    std::ifstream file(path,std::ios::binary);std::array<std::uint8_t,12> header{};
    if(!file.read(reinterpret_cast<char*>(header.data()),12) || !std::equal(header.begin(),header.begin()+8,"SK3CTR01"))throw std::runtime_error("Invalid synthetic corpus header");
    const auto count=std::uint32_t(header[8])|(std::uint32_t(header[9])<<8)|(std::uint32_t(header[10])<<16)|(std::uint32_t(header[11])<<24);
    if(count>4096)throw std::runtime_error("Synthetic corpus too large");
    const auto word=[&](){std::array<std::uint8_t,4> bytes{};if(!file.read(reinterpret_cast<char*>(bytes.data()),4))throw std::runtime_error("Truncated synthetic corpus");return (std::uint32_t(bytes[0])<<24)|(std::uint32_t(bytes[1])<<16)|(std::uint32_t(bytes[2])<<8)|bytes[3];};
    std::vector<ContactOutput> rows(count);
    for(auto& row:rows){for(auto& w:row.contact)w=word();for(auto& w:row.a)w=word();for(auto& w:row.b)w=word();}
    if(file.peek()!=std::char_traits<char>::eof())throw std::runtime_error("Trailing synthetic corpus data");
    return rows;
}
// The quick rows give the reference's words: plain values, zeros / denormals / infinities / NaNs, products around the smallest normal value and
// a hair below it (where the processor's flush to zero and the reference's differ, so the row has to be done again).
void quick_rows_identical(){
    if(!reference_fast_path_active()){std::cout<<"no quick rows on this processor\n";return;}
    std::mt19937_64 g(0xC0A7AC7);bool same=true;
    for(unsigned trial=0;trial<60000;++trial){
        const auto word=[&]{
            const auto r=static_cast<std::uint32_t>(g()),pick=static_cast<std::uint32_t>(g()%1000),sign=r&0x80000000u;
            switch(trial%4){
            case 1:if(pick<100){constexpr std::array<std::uint32_t,4> keep{0x007FFFFF,0,0,0x007FFFFF},set{0,0,0x7F800000,0x7F800001};return sign|(r&keep[pick%4])|set[pick%4];}break;
            case 2:return pick<250?sign:(r&0x807FFFFFu)|((58+pick%12)<<23);
            case 3:return pick<500?sign:pick<750?sign|(64u<<23):sign|(63u<<23)|(0x7FFFF0u+r%16);
            default:break;}
            return (r&0x807FFFFFu)|((112+pick%30)<<23);};
        std::array<ReactionWords,3> slow{};for(auto& reaction:slow)for(auto& w:reaction)w=word();
        std::array<ContactConstraint,3> rows{};
        for(unsigned i=0;i<3;++i){for(auto& w:rows[i].words)w=word();rows[i].reaction_a=i;rows[i].reaction_b=(i+1)%3;}
        auto quick=slow;auto quick_rows=rows;
        set_reference_fast_path(false);solve_contact_pass(rows,slow,reference_contact_candidate());
        set_reference_fast_path(true);solve_contact_pass(quick_rows,quick,reference_contact_candidate());
        same=same&&slow==quick;for(unsigned i=0;i<3;++i)same=same&&rows[i].words==quick_rows[i].words;
    }
    require(same,"Quick contact rows give the reference's words");
}
}
int main(int argc,char** argv){
    try{
        const bool export_snapshot=argc==3 && std::string(argv[1])=="--export-synthetic";
        const bool export_corpus=argc==3 && std::string(argv[1])=="--export-corpus";
        const bool rust_policy=argc==4 && std::string(argv[1])=="--evaluate-corpus-rust-policy";
        const bool evaluate=argc==4 && (std::string(argv[1])=="--evaluate-corpus" || rust_policy);
        if(argc!=1 && !export_snapshot && !export_corpus && !evaluate)throw std::runtime_error("Usage: skate3_contact_tests [--export-synthetic NEW_FILE | --export-corpus NEW_FILE | --evaluate-corpus INPUT NEW_OUTPUT | --evaluate-corpus-rust-policy INPUT NEW_OUTPUT]");
        quick_rows_identical();
        const auto ops=reference_contact_candidate();const auto sample=fixture();
        const auto actual=replay_contact(sample,ops);
        const auto golden_diff=compare(sample.expected,actual);
        if(!golden_diff.empty())std::cerr<<"golden mismatch word "<<golden_diff[0].output_word<<" expected "<<std::hex<<golden_diff[0].expected<<" actual "<<golden_diff[0].actual<<std::dec<<'\n';
        require(golden_diff.empty(),"Independent exact 96-word contact/reaction fixture");
        for(unsigned i=0;i<64;++i)if(i<20 || i>=24)require(actual.contact[i]==sample.input.contact[i],"All non-accumulation compiled words preserved bit-for-bit");
        for(float target:{-3.f,-2.f,-1.f,0.f,1.f,2.f,3.f}){
            auto s=sample;s.input.contact[20]=u(4);s.input.contact[25]=u(target);
            auto c=s.input.contact;auto a=s.input.a;auto b=s.input.b;
            const auto trace=contact_iteration_candidate(c,a,b,ops);
            require(trace.next[0]==u(6),"Normal impulse updates independently of tangential selection");
            const float expected=target < -2?-1:target>2?1:target;
            require(f(trace.next[1])==expected,"Static-to-dynamic friction transition uses previous normal impulse");
            require(f(trace.static_high[1])==2 && f(trace.dynamic_high[1])==1,"Friction does not use new normal of 6");
        }
        auto pure=sample;pure.input.contact[24]=u(-2);pure.input.contact[27]=u(-1);
        const auto separated=replay_contact(pure,ops);
        require(f(separated.contact[20])==0 && f(separated.contact[23])==0,"Both normal lanes clamp negative impulses without conflating position and velocity");
        auto nan=sample;nan.input.contact[20]=u(4);nan.input.contact[25]=0x7FC00000;
        require(replay_contact(nan,ops).contact[21]==u(1),"Ordered VSEL comparisons select dynamic high for unordered candidate");
        auto point=sample;vector(point.input.contact,0,{1,2,3,0});
        vector(point.input.a,0,{7,8,9,0});vector(point.input.a,1,{1,2,3,0});
        vector(point.input.a,2,{4,5,6,0});vector(point.input.a,3,{2,3,4,0});
        auto pc=point.input.contact;auto pa=point.input.a;auto pb=point.input.b;
        const auto pt=contact_iteration_candidate(pc,pa,pb,ops);
        require(f(pt.position_error[0])==-2 && f(pt.position_error[1])==0 && f(pt.position_error[2])==-4,"Fused angular-cross-arm position correction");
        require(f(pt.total_error[0])==-12 && f(pt.total_error[1])==-2 && f(pt.total_error[2])==-16,"Combined velocity and positional error signs");
        auto fused=sample;fused.input.contact[2]=u(0x1.fffffcp-1f);fused.input.a[0]=u(-1);
        fused.input.a[9]=u(0x1.000002p0f);
        auto fc=fused.input.contact;auto fa=fused.input.a;auto fb=fused.input.b;
        const auto ft=contact_iteration_candidate(fc,fa,fb,ops);
        require(ft.total_error[0]==u(0x1p-46f),"Point correction fuses angular product into linear correction before subtraction");
        auto coefficient=sample;coefficient.input.contact[8]=u(1);coefficient.input.contact[20]=u(4);
        coefficient.input.contact[11]=0x7FC00000;vector(coefficient.input.b,1,{1,0,0,0});
        auto cc=coefficient.input.contact;auto ca=coefficient.input.a;auto cb=coefficient.input.b;
        const auto ct=contact_iteration_candidate(cc,ca,cb,ops);
        require(f(ct.candidate[0])==7 && f(ct.candidate[3])==2,"Fourth impulse lane duplicates normal coefficients, never packed W metadata");
        auto base=sample.input.contact;base[8]=u(1);base[27]=0;
        std::array<ContactConstraint,2> contacts={ContactConstraint{base,0,1},ContactConstraint{base,1,2}};
        std::array<ReactionWords,3> reactions{};
        solve_contact_pass(contacts,reactions,ops);
        require(contacts[0].words[20]==u(2) && contacts[1].words[20]==u(4),"One ordered pass shares earlier reaction writes");
        auto reverse=std::array<ContactConstraint,2>{ContactConstraint{base,1,2},ContactConstraint{base,0,1}};
        std::array<ReactionWords,3> reversed_reactions{};solve_contact_pass(reverse,reversed_reactions,ops);
        require(reactions!=reversed_reactions && reversed_reactions[0][0]==u(4),"Contact order is observable, not sorted/parallelized");
        // Integration contract, not a gameplay contact: solver reactions are
        // consumed directly by the recovered body updater, then fully cleared.
        auto integrated=replay_contact(sample,ops);
        BodyWords body_a{},body_b{};body_a[3]=body_b[3]=u(1);body_a[31]=body_b[31]=u(1);
        SimulationWords simulation{};simulation[40]=u(.5f);simulation[41]=u(2);simulation[42]=10;simulation[43]=u(1);
        InertiaWords inertia{};inertia[0]=inertia[1]=inertia[2]=u(1);inertia[6]=inertia[7]=u(100);
        dynamic_update_candidate(body_a,integrated.a,simulation,inertia,reference_body_candidate());
        dynamic_update_candidate(body_b,integrated.b,simulation,inertia,reference_body_candidate());
        require(body_a[4]==u(3) && body_b[4]==u(-3),"Contact velocity and positional reactions reach the native body prefix separately");
        require(body_a[8]==u(4) && body_b[8]==u(-4),"Body frequency conversion consumes contact velocity reaction");
        require(integrated.a==ReactionWords{} && integrated.b==ReactionWords{},"Body update clears both solver reaction workspaces after consumption");
        auto invalid=std::array<ContactConstraint,2>{ContactConstraint{base,0,1},ContactConstraint{base,1,99}};
        const auto saved=invalid;std::array<ReactionWords,3> untouched{};
        rejects([&]{solve_contact_pass(invalid,untouched,ops);},"Invalid later binding rejected before first row executes");
        require(invalid[0].words==saved[0].words && invalid[1].words==saved[1].words && untouched==std::array<ReactionWords,3>{},"Preflight failure preserves all rows/reactions");
        auto alias=sample.input.contact;auto reaction=sample.input.a;
        rejects([&]{contact_iteration_candidate(alias,reaction,reaction,ops);},"Unsupported aliased host reaction buffers rejected");
        require(alias==sample.input.contact && reaction==sample.input.a,"Alias rejection before writes");
        auto missing=ops;missing.greater_equal=nullptr;
        auto other_reaction=sample.input.b;
        rejects([&]{contact_iteration_candidate(alias,reaction,other_reaction,missing);},"Missing comparison backend rejected");
        const auto bytes=encode(sample);require(bytes.size()==824,"Contact capture fixed length includes ALL output words");
        Temporary temp;const auto file=temp.directory/"test.s3contact";write(file,bytes);
        const auto loaded=read_contact_snapshot(file);
        require(compare(loaded.expected,replay_contact(loaded,ops)).empty(),"Contact snapshot big-endian exact replay");
        for(const auto length:{std::size_t(0),std::size_t(8),std::size_t(823)}){write(file,{bytes.begin(),bytes.begin()+length});rejects([&]{read_contact_snapshot(file);},"Truncated contact capture rejected");}
        for(const auto offset:{std::size_t(0),std::size_t(8),std::size_t(12),std::size_t(16),std::size_t(20)}){auto bad=bytes;bad[offset]=0xFF;write(file,bad);rejects([&]{read_contact_snapshot(file);},"Invalid capture header rejected");}
        auto extra=bytes;extra.push_back(0);write(file,extra);rejects([&]{read_contact_snapshot(file);},"Trailing contact bytes rejected");
        auto external=sample;external.origin=Origin::external_unverified;write(file,encode(external));rejects([&]{read_contact_snapshot(file);},"External contact capture needs image hash");
        external.image_sha256[0]=0x74;write(file,encode(external));require(read_contact_snapshot(file).origin==Origin::external_unverified,"External captures never promoted by a match");
        auto changed=actual;changed.contact[3]^=1;changed.a[15]^=1;changed.b[15]^=1;
        const auto differences=compare(actual,changed);
        require(differences.size()==3 && differences[0].output_word==3 && differences[1].output_word==79 && differences[2].output_word==95,"Comparator covers metadata and both complete reaction buffers");
        if(export_snapshot){write(argv[2],bytes,true);std::cout<<"Wrote SYNTHETIC contact snapshot (not Xbox capture)\n";}
        if(export_corpus){write(argv[2],encode_corpus(corpus()),true);std::cout<<"Wrote 128 SYNTHETIC contact inputs\n";}
        if(evaluate){
            auto evaluator=ops;
            // Differential diagnostic only. Never change the runtime default to
            // make a comparison pass. This matches Rust's (-a).mul_add(b,c).
            if(rust_policy)evaluator.negative_multiply_subtract=[](float a,float b,float c){return std::fma(-a,b,c);};
            auto rows=read_corpus(argv[2]);for(auto& row:rows)contact_iteration_candidate(row.contact,row.a,row.b,evaluator);
            write(argv[3],encode_corpus(rows),true);
            std::cout<<"Evaluated "<<rows.size()<<" synthetic rows with C++ "<<(rust_policy?"Rust-policy differential evaluator":"reference contact candidate")<<'\n';
        }
        std::cout<<"PASS "<<checks<<" contact solver checks (reference candidate, no Xbox parity claim)\n";return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<'\n';return 1;}
}
