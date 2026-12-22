// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/missions/runtime.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
using namespace skate3::missions;
namespace {
std::string quote(std::string_view s){std::string out="\"";for(unsigned char c:s){switch(c){case '\\':out+="\\\\";break;case '"':out+="\\\"";break;case '\n':out+="\\n";break;case '\r':out+="\\r";break;case '\t':out+="\\t";break;default:if(c<32)out+='?';else out+=char(c);}}return out+'"';}
std::optional<bool> boolean(const std::string& s){if(s=="?")return {};if(s=="0")return false;if(s=="1")return true;throw std::runtime_error("Trace boolean must be 0, 1 or ?");}
std::set<std::string> groups(const std::string& s){std::set<std::string> out;if(s!="-"&&s!="?"){std::istringstream list(s);std::string item;while(std::getline(list,item,','))out.insert(item);}return out;}
}
int main(int argc,char** argv){try{
    if(argc<2)throw std::runtime_error("Usage: skate3_mission_lab BUNDLE [--mission ID --trace TSV | --audit]");
    const auto catalog=Catalog::read(argv[1]);std::string id,trace;bool audit=false;
    for(int i=2;i<argc;++i){const std::string arg=argv[i];if(arg=="--mission"&&i+1<argc)id=argv[++i];else if(arg=="--trace"&&i+1<argc)trace=argv[++i];else if(arg=="--audit")audit=true;else throw std::runtime_error("Unknown/incomplete argument: "+arg);}
    if(audit){std::size_t count=0,blocked=0,compile_errors=0,volumes=0;Frame frame;frame.in_sequence=frame.sequence_completed=frame.went_off_board=frame.wiping_out=frame.used_session_marker=false;
        for(const auto& mission:catalog.missions){ObjectiveRuntime runtime(mission);volumes+=mission.volumes.size();for(const auto& result:runtime.update(frame)){++count;if(!result.error.empty()){++blocked;if(result.error.starts_with("compile:"))++compile_errors;std::cerr<<mission.id<<'/'<<result.objective<<": "<<result.error<<'\n';}}}
        std::cout<<"{\"missions\":"<<catalog.missions.size()<<",\"objectives\":"<<count<<",\"triggers\":"<<volumes<<",\"compile_errors\":"<<compile_errors<<",\"blocked_on_empty_telemetry_or_unported_api\":"<<blocked-compile_errors<<"}\n";return compile_errors?2:0;
    }
    if(id=="@spots"){
        for(const auto& m:catalog.missions)if(m.spot)std::cout<<"{\"id\":"<<quote(m.id)<<",\"own\":"<<m.spot->own<<",\"kill\":"<<m.spot->kill<<"}\n";
        return 0;
    }
    if(id.empty()){for(const auto& m:catalog.missions)std::cout<<m.id<<'\t'<<m.title<<'\t'<<m.family<<'\t'<<m.objectives.size()<<" predicates\t"<<m.volumes.size()<<" triggers\n";return 0;}
    const auto* mission=catalog.find(id);if(!mission)throw std::runtime_error("Mission not in authored district: "+id);ObjectiveRuntime runtime(*mission);
    std::cerr<<"HOST objective probe: "<<mission->title<<"; original Lua source; native mission scheduling/progression not implemented.\n";
    if(trace.empty())return 0;
    std::ifstream input(trace);if(!input)throw std::runtime_error("Cannot open trace");std::string line;unsigned line_number=0;
    while(std::getline(input,line)){++line_number;if(line.empty()||line[0]=='#')continue;std::istringstream in(line);std::uint64_t tick;Frame frame;std::string seq,end,off,wipe,marker,current,recent,extra;
        if(!(in>>tick>>frame.position[0]>>frame.position[1]>>frame.position[2]>>seq>>end>>off>>wipe>>marker>>current>>recent)||(in>>extra))throw std::runtime_error("Invalid trace row "+std::to_string(line_number));
        frame.in_sequence=boolean(seq);frame.sequence_completed=boolean(end);frame.went_off_board=boolean(off);frame.wiping_out=boolean(wipe);frame.used_session_marker=boolean(marker);Frame::Trick trick;for(const auto& column:{current,recent})trick.groups.merge(groups(column));if(!trick.groups.empty())frame.tricks.push_back(std::move(trick)); // both columns are tricks done by now
        const auto result=runtime.update(frame);std::cout<<"{\"tick\":"<<tick<<",\"predicates\":[";bool first=true;
        for(const auto& r:result){if(!first)std::cout<<',';first=false;std::cout<<"{\"objective\":"<<quote(r.objective)<<",\"value\":"<<(r.value?(*r.value?"true":"false"):"null")<<",\"error\":"<<quote(r.error)<<'}';}std::cout<<"]}\n";
    }return 0;
}catch(const std::exception& e){std::cerr<<"ERROR: "<<e.what()<<'\n';return 1;}}
