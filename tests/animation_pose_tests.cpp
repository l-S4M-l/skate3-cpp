#include "skate3/animation_pose.hpp"
#include "skate3/deck_lab.hpp"
#include "skate3/ollie_graph.hpp"
#include <bit>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <iomanip>
#include <random>
using namespace skate3;using namespace skate3::research;
namespace {
unsigned checks{};float f(std::uint32_t w){return std::bit_cast<float>(w);}std::uint32_t u(float x){return std::bit_cast<std::uint32_t>(x);}
void require(bool b,const char* name){++checks;if(!b)throw std::runtime_error(name);}
template<class F>void rejects(F action,const char* name){bool bad=false;try{action();}catch(const std::exception&){bad=true;}require(bad,name);}
BoardPose identity(){return {VectorWords{u(1),0,0,0},VectorWords{0,u(1),0,0},VectorWords{0,0,u(1),0},VectorWords{}};}
void unit(){
    // One file per run: animation_pose_candidate and animation_pose_stock run this exe in parallel under ctest -j.
    const auto path=std::filesystem::temp_directory_path()/("skate3-animation-pose-tests-"+std::to_string(std::random_device{}())+".txt");
    const auto save=[&](const std::string& text){std::ofstream out(path);out<<text;};
    const std::string header="S3POSE02\nREFERENCE RIG_TPOSE\nSOURCE "+std::string(64,'a')+"\n";
    std::ostringstream sample;sample<<"FRAME ";
    for(float value:{-.0f,1.f,2.f, 1.f,0.f,0.f, 0.f,1.f,0.f, 0.f,0.f,1.f, 0.f,0.f,0.f})
        sample<<std::hex<<std::setw(8)<<std::setfill('0')<<u(value)<<' ';
    sample<<'\n';const auto frame=sample.str();
    save(header+"CLIP TEST 42700000 2\n"+frame+frame);
    const auto lib=AnimationPoseLibrary::read(path);
    require(lib.clips.at("TEST").frames.size()==2,"Pose count preserved");
    require(lib.key("TEST",0).com[0]==0x80000000u,"Negative zero preserved word-exactly");
    require(&lib.key("TEST",1.f/60.f)==&lib.clips.at("TEST").frames[1],"60Hz clock selects second key");
    require(&lib.key("TEST",100)==&lib.clips.at("TEST").frames.back(),"Terminal pose holds final key");
    rejects([&]{lib.key("MISSING",0);},"Missing pose clip is refused");
    rejects([&]{lib.key("TEST",-1);},"Negative sample time refused");
    auto carrier=identity();carrier[3]={u(10),u(20),u(30),0};
    const auto world=animation_pose_to_world(lib.key("TEST",0),carrier,reference_query_candidate());
    require(f(world.com[0])==10&&f(world.com[1])==21&&f(world.com[2])==32,"COM uses explicit affine carrier");
    require(f(world.board[3][1])==20,"Board origin separately transformed");
    require(world.board[0]==carrier[0],"Directions exclude translation");
    carrier[1]={0,0,u(1),0};carrier[2]={0,u(-1),0,0};
    const auto rotated=animation_pose_to_world(lib.key("TEST",0),carrier,reference_query_candidate());
    require(f(rotated.com[0])==10&&f(rotated.com[1])==18&&f(rotated.com[2])==31,"COM rotates in the explicit carrier before translation");
#if defined(SKATE3_HAS_HOOK_DRIVE)
    const auto q=animation_board_quaternion(identity(),reference_joint_build_candidate());
    require(std::abs(f(q[3])-1.f)<1.e-5f,"Recovered matrix-to-quaternion helper used");
    const auto quarter=animation_board_quaternion(carrier,reference_joint_build_candidate());
    require(std::abs(f(quarter[0])-.70710678f)<1.e-5f&&std::abs(f(quarter[3])-.70710678f)<1.e-5f,"Recovered converter preserves positive X rotation convention");
#endif
    save("S3POSE01\n");rejects([&]{AnimationPoseLibrary::read(path);},"Unbound legacy export refused");
    save(header+"CLIP BAD 00000000 1\n"+frame);rejects([&]{AnimationPoseLibrary::read(path);},"Zero FPS refused");
    save(header+"CLIP BAD 42700000 2\n"+frame);rejects([&]{AnimationPoseLibrary::read(path);},"Missing frame refused");
    save(header+"CLIP BAD 42700000 1\nFRAME 7fc00000\n");rejects([&]{AnimationPoseLibrary::read(path);},"Nonfinite samples refused");
    save(header+"CLIP TEST 42700000 1\n"+frame+"CLIP TEST 42700000 1\n"+frame);rejects([&]{AnimationPoseLibrary::read(path);},"Duplicate clips refused");
    std::filesystem::remove(path);
}
#if defined(SKATE3_HAS_HOOK_DRIVE) && defined(SKATE3_HAS_GROUND_JUMP) && defined(SKATE3_HAS_DRIVE_BUILDER) && defined(SKATE3_HAS_JOINT_BUILDER)
void stock(const char* poses,const char* profile_path,const char* clips_path,float speed=0.f){
    auto library=AnimationPoseLibrary::read(poses);const auto profile=read_deck_profile(profile_path);auto clips=ClipLibrary::read(clips_path);
    for(const auto& [name,clip]:library.clips){(void)name;for(const auto& frame:clip.frames)
        require(f(frame.com[1])-f(frame.board[3][1])>0.f,"Bind-composed stock COM is above board");}
    CollisionAsset a;Triangle t;t.points={Vec3{-100,0,-100},Vec3{0,0,100},Vec3{100,0,-100}};t.one_sided=t.has_edges=true;t.edges={0x20,0x20,0x20};a.triangles.push_back(t);CollisionWorld world(std::move(a));
    DeckLab lab(profile);lab.reset({0,1,0});for(unsigned i=0;i<600;++i)lab.tick(world);
    lab.add_velocity({0,0,speed});
    const float rest=f(lab.body()[5]);float apex=rest,tilt=0,actual_pop=0,deck_only_pop=0,com_height=0;
    BoardPose carrier=identity();for(unsigned c=0;c<3;++c)for(unsigned k=0;k<3;++k)carrier[c][k]=lab.body()[16+4*c+k];
    OllieRunner run(clips,{});run.start({{"Ollie",1.f},{"GestureSpeed",1.f}},1.f);
    // Same free-board takeoff policy as the viewer. A moving regression is
    // essential: a static linear animation target silently braked the board.
    lab.enter_air();int launch=-1,land=-1;float prelaunch_speed=0,flight_min=std::abs(speed);
    for(int tick=1;tick<=300&&land<0;++tick){
        const auto event=run.tick(lab.timestep());const auto& frame=library.key(run.clip_name(),run.clip_time());
        const auto& d=lab.body();carrier[3]={d[4],d[5],d[6],0};
        const auto pose=animation_pose_to_world(frame,carrier,reference_query_candidate());
        lab.set_hook_target(animation_board_quaternion(pose.board,reference_joint_build_candidate()),pose.board);
        if(launch<0&&event.jump){
            auto in=lab.jump_inputs(0);const auto put=[&](unsigned offset,VectorWords v){for(unsigned k=0;k<3;++k)in.processed[offset/4+k]=v[k];};
            put(160,{d[24],d[25],d[26],0});put(352,{d[24],d[25],d[26],0});put(400,{d[8],d[9],d[10],0});put(704,{d[8],d[9],d[10],0});
            put(480,{d[4],d[5],d[6],0});put(544,{0,u(1),0,0});put(576,{0,u(1),0,0});put(592,{d[4],d[5],d[6],0});
            in.processed[2468/4]=0x00400000;in.processed[2624/4]=u(event.jump_strength);in.processed[2648/4]=d[37];
            deck_only_pop=f(ground_jump_candidate(in,reference_joint_build_candidate())[1]);
            put(592,pose.com);com_height=f(pose.com[1])-f(d[5]);
            const auto vx=d[8],vz=d[10];prelaunch_speed=f(vz);
            const auto jump=lab.launch_jump(in);require(ground_jump_active(jump),"Stock COM launch remains active");
            require(jump[0]==vx&&jump[2]==vz,"Flat-ground pop preserves both horizontal velocity words");
            actual_pop=f(jump[1]);lab.enter_air();launch=tick;
        }
        lab.tick(world);apex=std::max(apex,f(lab.body()[5]));tilt=std::max(tilt,std::abs(f(lab.body()[25])));
        if(speed!=0.f&&launch>0&&tick>=launch+6&&tick<=launch+25)
            flight_min=std::min(flight_min,std::copysign(1.f,speed)*f(lab.body()[10]));
        if(launch>=0&&tick>launch+10)for(const auto& contact:lab.last_contacts())if(contact.body_a<4&&contact.normal.y>.5f){lab.enter_ground();lab.restore_linear_drag();land=tick;break;}
    }
    std::cout<<"POSE_OLLIE launch="<<launch<<" land="<<land<<" com_height="<<com_height<<" pop="<<actual_pop<<" deck_only="<<deck_only_pop<<" rise="<<apex-rest<<" max_tilt="<<tilt<<'\n';
    require(launch>0&&land>launch,"Pose-driven board launches and lands");
    require(actual_pop<deck_only_pop&&actual_pop>0.f,"Real COM reduces pop through unchanged jump kernel");
    require(tilt>.05f,"Animated hook changes board orientation");
    if(speed!=0.f){
        std::cout<<"MOVING_OLLIE initial="<<speed<<" prelaunch="<<prelaunch_speed<<" flight_min="<<flight_min<<'\n';
        require(std::copysign(1.f,speed)*prelaunch_speed>.8f*std::abs(speed),"Takeoff retains rolling momentum without holding push");
        require(flight_min>.7f*std::abs(speed),"Flight retains rolling direction and momentum");
    }
}
#endif
}
int main(int argc,char**argv){try{unit();if(argc==5&&std::string(argv[1])=="--stock") {
#if defined(SKATE3_HAS_HOOK_DRIVE) && defined(SKATE3_HAS_GROUND_JUMP) && defined(SKATE3_HAS_DRIVE_BUILDER) && defined(SKATE3_HAS_JOINT_BUILDER)
stock(argv[2],argv[3],argv[4]);stock(argv[2],argv[3],argv[4],5.f);stock(argv[2],argv[3],argv[4],-5.f);
#else
throw std::runtime_error("Stock trajectory requires private hook/jump/joint/drive builders");
#endif
}else if(argc!=1)throw std::runtime_error("Usage: animation_pose_tests [--stock POSES PROFILE CLIPS]");std::cout<<"PASS "<<checks<<" pose checks [candidate; not Xbox captures]\n";}catch(const std::exception&e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}}
