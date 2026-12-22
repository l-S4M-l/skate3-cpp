// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/missions/runtime.hpp"
#include "skate3/io/long_path.hpp"
#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <unordered_set>

namespace skate3::missions {
namespace {
class Reader {
    std::vector<unsigned char> bytes_; std::size_t at_{};
public:
    explicit Reader(const std::filesystem::path& p) {
        skate3::io::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("Mission bundle not found: "+p.string());
        f.seekg(0,std::ios::end);const auto size=f.tellg();
        if(size<0||size>128*1024*1024)throw std::runtime_error("Mission bundle size invalid");
        f.seekg(0);bytes_.resize(static_cast<std::size_t>(size));f.read(reinterpret_cast<char*>(bytes_.data()),size);
        if(!f)throw std::runtime_error("Mission bundle read failed");
    }
    void need(std::size_t n)const{if(n>bytes_.size()-at_)throw std::runtime_error("Truncated mission bundle");}
    std::uint32_t u32(){need(4);std::uint32_t v=0;for(unsigned i=0;i<4;++i)v|=std::uint32_t(bytes_[at_++])<<(8*i);return v;}
    std::uint64_t u64(){const auto lo=u32();return lo|(std::uint64_t(u32())<<32);}
    float number(){const auto v=std::bit_cast<float>(u32());if(!std::isfinite(v))throw std::runtime_error("Nonfinite mission coordinate");return v;}
    std::uint32_t count(){const auto n=u32();if(n>100000)throw std::runtime_error("Mission count limit exceeded");return n;}
    std::string text(){const auto n=u32();if(n>16*1024*1024)throw std::runtime_error("Mission string limit exceeded");need(n);std::string s(reinterpret_cast<const char*>(bytes_.data()+at_),n);at_+=n;return s;}
    unsigned magic(){need(8);unsigned version=0;if(!std::memcmp(bytes_.data(),"S3MIS001",8))version=1;else if(!std::memcmp(bytes_.data(),"S3MIS002",8))version=2;else if(!std::memcmp(bytes_.data(),"S3MIS003",8))version=3;else if(!std::memcmp(bytes_.data(),"S3MIS004",8))version=4;else if(!std::memcmp(bytes_.data(),"S3MIS005",8))version=5;else if(!std::memcmp(bytes_.data(),"S3MIS006",8))version=6;else if(!std::memcmp(bytes_.data(),"S3MIS007",8))version=7;else if(!std::memcmp(bytes_.data(),"S3MIS008",8))version=8;else if(!std::memcmp(bytes_.data(),"S3MIS009",8))version=9;else if(!std::memcmp(bytes_.data(),"S3MIS010",8))version=10;else if(!std::memcmp(bytes_.data(),"S3MIS011",8))version=11;else if(!std::memcmp(bytes_.data(),"S3MIS012",8))version=12;else if(!std::memcmp(bytes_.data(),"S3MIS013",8))version=13;else if(!std::memcmp(bytes_.data(),"S3MIS014",8))version=14;else if(!std::memcmp(bytes_.data(),"S3MIS015",8))version=15;else if(!std::memcmp(bytes_.data(),"S3MIS016",8))version=16;else if(!std::memcmp(bytes_.data(),"S3MIS017",8))version=17;else if(!std::memcmp(bytes_.data(),"S3MIS018",8))version=18;else if(!std::memcmp(bytes_.data(),"S3MIS019",8))version=19;else if(!std::memcmp(bytes_.data(),"S3MIS020",8))version=20;else if(!std::memcmp(bytes_.data(),"S3MIS021",8))version=21;else if(!std::memcmp(bytes_.data(),"S3MIS022",8))version=22;else throw std::runtime_error("Unsupported mission bundle");at_=8;return version;}
    bool done()const{return at_==bytes_.size();}
};
std::array<double,3> cross(const Point& a,const Point& b){return {double(a[1])*b[2]-double(a[2])*b[1],double(a[2])*b[0]-double(a[0])*b[2],double(a[0])*b[1]-double(a[1])*b[0]};}
double dot(const Point& a,const std::array<double,3>& b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
}
bool Volume::contains(Point point)const{
    if(!supported)throw std::runtime_error("Unsupported mission volume: "+name+": "+unsupported_reason);
    Point delta{};for(unsigned i=0;i<3;++i)delta[i]=point[i]-center[i];
    const auto yz=cross(axes[1],axes[2]),zx=cross(axes[2],axes[0]),xy=cross(axes[0],axes[1]);
    const double determinant=dot(axes[0],yz);
    if(!std::isfinite(determinant)||determinant==0)throw std::runtime_error("Singular mission volume: "+name);
    return std::abs(dot(delta,yz)/determinant)<=half[0]&&std::abs(dot(delta,zx)/determinant)<=half[1]&&std::abs(dot(delta,xy)/determinant)<=half[2];
}
bool Volume::overlaps_box(Point box_center,const std::array<Point,3>& box_axes,Point box_half)const{
    if(!supported)throw std::runtime_error("Unsupported mission volume: "+name+": "+unsupported_reason);
    using V=std::array<double,3>;
    const auto vdot=[](const V& x,const V& y){return x[0]*y[0]+x[1]*y[1]+x[2]*y[2];};
    const auto vcross=[](const V& x,const V& y){return V{x[1]*y[2]-x[2]*y[1],x[2]*y[0]-x[0]*y[2],x[0]*y[1]-x[1]*y[0]};};
    const auto of=[](const Point& p){return V{p[0],p[1],p[2]};};
    // the volume's own axes as unit vectors and half extents along them (its authored axes may carry a scale)
    std::array<V,3> a{},b{};V ha{},hb{};
    for(unsigned i=0;i<3;++i){const V ax=of(axes[i]);const double len=std::sqrt(vdot(ax,ax));if(len<=0)throw std::runtime_error("Singular mission volume: "+name);
        for(unsigned k=0;k<3;++k)a[i][k]=ax[k]/len;ha[i]=half[i]*len;
        b[i]=of(box_axes[i]);hb[i]=box_half[i];}
    V d{};for(unsigned k=0;k<3;++k)d[k]=double(box_center[k])-center[k];
    const auto separated=[&](const V& axis){ // the two boxes' radii along `axis` against the centres' distance
        double ra=0,rb=0;for(unsigned i=0;i<3;++i){ra+=ha[i]*std::abs(vdot(a[i],axis));rb+=hb[i]*std::abs(vdot(b[i],axis));}
        return std::abs(vdot(d,axis))>ra+rb;};
    for(unsigned i=0;i<3;++i)if(separated(a[i])||separated(b[i]))return false;
    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){const auto c=vcross(a[i],b[j]);if(vdot(c,c)>1e-12&&separated(c))return false;}
    return true;
}
bool Volume::overlaps(Point from,Point to,float radius,float below,float above)const{
    if(!supported)throw std::runtime_error("Unsupported mission volume: "+name+": "+unsupported_reason);
    const auto yz=cross(axes[1],axes[2]),zx=cross(axes[2],axes[0]),xy=cross(axes[0],axes[1]);
    const double determinant=dot(axes[0],yz);
    if(!std::isfinite(determinant)||determinant==0)throw std::runtime_error("Singular mission volume: "+name);
    const std::array<double,3> rows[3]{{yz[0]/determinant,yz[1]/determinant,yz[2]/determinant},{zx[0]/determinant,zx[1]/determinant,zx[2]/determinant},{xy[0]/determinant,xy[1]/determinant,xy[2]/determinant}};
    const auto local=[&](const Point& p,std::array<double,3>& out){Point d{};for(unsigned i=0;i<3;++i)d[i]=p[i]-center[i];for(unsigned a=0;a<3;++a)out[a]=dot(d,rows[a]);};
    // The box inflated by the radius (the authored axes are unit length), then the swept capsule axis as a set of
    // vertical segments: sub-steps of at most 5 cm along the motion, each a slab test of its segment against the box.
    double grow[3];for(unsigned a=0;a<3;++a)grow[a]=double(half[a])+radius;
    const double dx=double(to[0])-from[0],dy=double(to[1])-from[1],dz=double(to[2])-from[2];
    const double dist=std::sqrt(dx*dx+dy*dy+dz*dz);
    const int steps=std::clamp(static_cast<int>(std::ceil(dist/0.05)),1,256);
    for(int s=0;s<=steps;++s){
        const double t=double(s)/steps;
        Point lo{float(from[0]+dx*t),float(from[1]+dy*t-below),float(from[2]+dz*t)},hi=lo;hi[1]=float(lo[1]+below+above);
        std::array<double,3> a{},b{};local(lo,a);local(hi,b);
        double t0=0,t1=1;bool hit=true;
        for(unsigned k=0;k<3&&hit;++k){
            const double d=b[k]-a[k];
            if(std::abs(d)<1e-12){if(std::abs(a[k])>grow[k])hit=false;continue;}
            double u0=(-grow[k]-a[k])/d,u1=(grow[k]-a[k])/d;if(u0>u1)std::swap(u0,u1);
            t0=(std::max)(t0,u0);t1=(std::min)(t1,u1);if(t0>t1)hit=false;
        }
        if(hit)return true;
    }
    return false;
}
Catalog Catalog::read(const std::filesystem::path& path){
    Reader r(path);const auto version=r.magic();Catalog c;c.format_version=version;c.district=r.text();const auto n=r.count();std::unordered_set<std::string> ids;
    for(std::uint32_t i=0;i<n;++i){
        Mission m;m.id=r.text();m.title=r.text();m.description=r.text();m.family=r.text();m.district=r.text();
        if(version>=9){const auto distance=r.number();if(distance>0.f)m.follow_max_distance_meters=distance;}
        if(version>=10){
            const auto read_optional=[&]()->std::optional<float>{const auto value=r.number();return value>=0.f?std::optional<float>(value):std::nullopt;};
            m.countdown_delay_seconds=read_optional();m.team_introduction_delay_seconds=read_optional();
            m.out_of_bounds_seconds=read_optional();m.replay_wait_seconds=read_optional();
            const auto read_bool=[&](){const auto value=r.u32();if(value>1)throw std::runtime_error("Invalid FTL local-data boolean");return value!=0;};
            m.spawn_offboard=read_bool();m.reset_ai_lines_on_bail=read_bool();m.reset_ai_lines_on_session_marker=read_bool();m.reset_objectives_on_session_marker=read_bool();
            m.central_complete=r.text();m.central_failed=r.text();m.central_return_to_area=r.text();m.central_team_indication=r.text();
            m.audio_player_restart=r.text();m.audio_player_failed=r.text();m.audio_player_quit=r.text();m.audio_player_succeed=r.text();m.audio_player_won=r.text();
        }
        if(version>=11){
            const auto present=r.u32();
            if(present>1)throw std::runtime_error("Invalid mission-local start flag");
            if(present){
                std::array<float,16> transform{};
                for(auto& value:transform)value=r.number();
                m.challenge_start=transform;
            }
        }
        if(version>=12){
            const auto present=r.u32();
            if(present>1)throw std::runtime_error("Invalid endpoint indicator flag");
            if(present){
                Mission::EndpointIndicator endpoint{};
                endpoint.spline_guid=r.u64();
                if(!endpoint.spline_guid)throw std::runtime_error("Invalid endpoint spline GUID");
                for(auto& value:endpoint.transform)value=r.number();
                m.endpoint_indicator=endpoint;
            }
        }
        if(version>=13){
            const auto present=r.u32();
            if(present>1)throw std::runtime_error("Invalid signup camera flag");
            if(present){Mission::SignupCamera camera{};for(auto& v:camera.location)v=r.number();for(auto& v:camera.direction)v=r.number();camera.fov_degrees=r.number();
                if(!(camera.fov_degrees>0.f&&camera.fov_degrees<180.f))throw std::runtime_error("Invalid signup camera FOV");m.signup_camera=camera;}
        }
        if(version>=14){const auto present=r.u32();if(present>1)throw std::runtime_error("Invalid FTL end-volume flag");if(present){const auto id=r.u64();if(!id)throw std::runtime_error("Invalid FTL end-volume GUID");m.follow_end_volume_id=id;}}
        if(version>=15){const auto present=r.u32();if(present>1)throw std::runtime_error("Invalid Reda spawn-slot flag");if(present){std::array<float,16> transform{};for(auto& value:transform)value=r.number();m.leader_start=transform;}}
        if(version>=16){const auto indicators=r.count();for(std::uint32_t k=0;k<indicators;++k){Mission::SplineIndicator v;v.objective=r.u32();v.source=r.u32();if(v.source>1)throw std::runtime_error("Invalid spline indicator source");v.spline_guid=r.u64();if(!v.spline_guid)throw std::runtime_error("Invalid spline indicator GUID");for(auto& value:v.transform)value=r.number();const auto segments=r.u32();if(segments>64)throw std::runtime_error("Invalid spline indicator segments");v.segments.resize(segments);for(auto& seg:v.segments)for(auto& coefficient:seg)for(auto& value:coefficient)value=r.number();m.spline_indicators.push_back(v);}}
        if(version>=6){m.challenge_type=r.u32();const auto tags=r.count();for(std::uint32_t tag=0;tag<tags;++tag)m.map_tags.push_back(r.text());}
        if(version>=2){m.signup_half_extent=r.number();if(m.signup_half_extent<=0)throw std::runtime_error("Invalid signup extent");}
        if(version>=3){const auto spot=r.u32();if(spot>1)throw std::runtime_error("Invalid spot flag");if(spot){Mission::SpotRequirements values{r.number(),r.number()};if(values.own<0||values.kill<0)throw std::runtime_error("Invalid spot requirements");m.spot=values;}}
        if((version<5&&m.district!=c.district)||(m.district.empty()&&m.family!="anywhere_photos"&&m.family!="anywhere_films")||!ids.insert(m.id).second)throw std::runtime_error("Mission district/identity conflict");
        const auto has_start=r.u32();if(has_start>1)throw std::runtime_error("Invalid mission locator flag");
        if(has_start){std::array<float,16> start{};for(auto& v:start)v=r.number();m.start=start;}
        const auto volumes=r.count();std::unordered_set<std::uint64_t> volume_ids;
        for(std::uint32_t j=0;j<volumes;++j){
            Volume v;v.id=r.u64();v.name=r.text();const auto supported=r.u32();if(supported>1)throw std::runtime_error("Invalid volume flag");v.supported=supported!=0;v.unsupported_reason=r.text();
            if(!volume_ids.insert(v.id).second)throw std::runtime_error("Duplicate mission volume GUID");
            if(v.supported){for(auto& f:v.center)f=r.number();for(auto& axis:v.axes)for(auto& f:axis)f=r.number();for(auto& f:v.half){f=r.number();if(f<0)throw std::runtime_error("Negative volume extent");}}
            m.volumes.push_back(std::move(v));
        }
        const auto objectives=r.count();
        for(std::uint32_t j=0;j<objectives;++j){Objective o;o.id=r.text();o.name=r.text();o.label_hint=r.text();o.source=r.text();o.source_record=r.text();if(version>=18){const auto checkbox=r.u32();if(checkbox>1)throw std::runtime_error("Invalid objective HUD row type");o.checkbox_row=checkbox!=0;}if(version>=19){const auto present=r.u32();if(present>1)throw std::runtime_error("Invalid objective activation-mode presence flag");const auto mode=r.u32();if(present)o.trigger_activation_mode=mode;}m.objectives.push_back(std::move(o));}
        const auto owned=r.count();for(std::uint32_t j=0;j<owned;++j){const auto index=r.u32();if(index>=m.objectives.size())throw std::runtime_error("Owned objective index out of range");m.owned_objectives.push_back(index);}
        if(version>=17){const auto has_exit=r.u32();if(has_exit>1)throw std::runtime_error("Invalid teleport flag");
            if(has_exit){Mission::TeleportExit t;t.world=r.text();t.stream=r.text();t.locator=r.text();for(auto& v:t.transform)v=r.number();t.volume=r.u64();
                if(t.world.empty()||t.stream.empty()||std::none_of(m.volumes.begin(),m.volumes.end(),[&](const Volume& v){return v.id==t.volume;}))throw std::runtime_error("Teleport exit without world or trigger volume: "+m.id);
                m.teleport=std::move(t);}}
        if(version>=20){
            m.world=r.text();m.asset_group=r.text();m.flow_type=r.u32();m.flow_count=r.u32();
            if(m.flow_type>2)throw std::runtime_error("Invalid objective flow type: "+m.id);
            const auto events=[&](std::vector<PresentationEvent>& out){const auto n=r.count();for(std::uint32_t k=0;k<n;++k){PresentationEvent e;e.type=r.u32();e.arg1=r.text();e.arg2=r.text();out.push_back(std::move(e));}};
            for(auto& o:m.objectives){
                const auto present=r.u32(),shown=r.u32();if(present>1||shown>1)throw std::runtime_error("Invalid DisplayInHUD flag");
                if(present)o.display_in_hud=shown!=0;
                const auto first=r.u32();if(first>1)throw std::runtime_error("Invalid hint order flag");o.hints_first=first!=0;
                events(o.activation_events);
                const auto hints=r.count();
                for(std::uint32_t k=0;k<hints;++k){HintObjective h;h.name=r.text();h.source=r.text();events(h.events);o.hints.push_back(std::move(h));}
                const auto failures=r.count();
                for(std::uint32_t k=0;k<failures;++k){Objective::Failure f;f.name=r.text();f.source=r.text();f.text=r.text();o.failures.push_back(std::move(f));}
            }
        }
        if(version>=21){
            m.owned_point_requirement=r.u32();
            const auto groups=r.count();
            for(std::uint32_t g=0;g<groups;++g){
                Mission::ObjectiveGroup group;
                group.point_requirement=r.u32();
                const auto members=r.count();
                for(std::uint32_t j=0;j<members;++j){
                    const auto index=r.u32();
                    if(index>=m.objectives.size())throw std::runtime_error("Kill It objective index out of range: "+m.id);
                    group.objectives.push_back(index);
                }
                m.killed_it_groups.push_back(std::move(group));
            }
        }
        c.missions.push_back(std::move(m));
    }
    if(version>=4){const auto nlocations=r.count();std::unordered_set<std::string> location_ids;
        for(std::uint32_t i=0;i<nlocations;++i){MapLocation location;location.id=r.text();location.title=r.text();location.description=r.text();location.locator=r.text();for(auto& v:location.transform)v=r.number();if(!location_ids.insert(location.id).second)throw std::runtime_error("Duplicate map location");c.locations.push_back(std::move(location));}}
    if(version>=6){const auto filters=r.count();for(std::uint32_t i=0;i<filters;++i){MapFilter filter;filter.id=r.text();filter.label=r.text();filter.helper=r.text();filter.source=r.text();c.map_filters.push_back(std::move(filter));}}
    if(version>=7){
        c.location_category_title=r.text();
        if(version>=8){const auto nd=r.count();for(std::uint32_t i=0;i<nd;++i){MapDistrict d;d.world=r.text();d.title=r.text();d.helper=r.text();const auto nl=r.count();for(std::uint32_t j=0;j<nl;++j){MapLocation location;location.id=r.text();location.title=r.text();location.description=r.text();location.locator=r.text();for(auto& v:location.transform)v=r.number();d.locations.push_back(std::move(location));}c.map_districts.push_back(std::move(d));}}
        const auto operations=[&](){std::vector<ProgressionOperation> result;const auto count=r.count();for(std::uint32_t i=0;i<count;++i){ProgressionOperation op;op.method=r.text();op.target=r.text();if(op.method!="SignUp.SetAutoSignUp"&&op.method!="ChallengeStatus.ActivateChallenge"&&op.method!="ChallengeStatus.DeactivateChallenge"&&op.method!="Actions.ActivateAction"&&op.method!="Unlock.UnlockProgressionReward")throw std::runtime_error("Unknown career operation");result.push_back(std::move(op));}return result;};
        c.career_start=operations();const auto actions=r.count();std::unordered_set<std::string> action_ids;
        for(std::uint32_t i=0;i<actions;++i){CompletionAction action;action.id=r.text();action.mission=r.text();action.source=r.text();action.operations=operations();
            if(version>=22){const auto ntriggers=r.count();for(std::uint32_t t=0;t<ntriggers;++t){ObservatoryTrigger trigger;trigger.kind=r.u32();trigger.value=r.u32();trigger.value|=std::uint64_t(r.u32())<<32;const auto nids=r.count();for(std::uint32_t k=0;k<nids;++k)trigger.ids.push_back(r.text());action.triggers.push_back(std::move(trigger));}}
            else action.triggers.push_back({2u,0u,{action.mission}});
            if(!action_ids.insert(action.id).second)throw std::runtime_error("Duplicate career action");c.completion_actions.push_back(std::move(action));}
    }
    if(!r.done())throw std::runtime_error("Trailing mission bundle bytes");return c;
}
const Mission* Catalog::find(std::string_view id)const{const auto i=std::find_if(missions.begin(),missions.end(),[&](const auto& m){return m.id==id;});return i==missions.end()?nullptr:&*i;}
namespace {
std::string lower_case(std::string_view text){std::string out(text);for(auto& c:out)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return out;}
// (a record names a locator that begins with a digit with a leading underscore: `_1up_univ_01_startlocator_round_1`)
std::string locator_key(std::string_view name){if(name.starts_with('_'))name.remove_prefix(1);return lower_case(name);}
}
void Catalog::add_locator(std::string_view name,Locator locator){locator.scope=lower_case(locator.scope);locators_[locator_key(name)].push_back(std::move(locator));}
const Locator* Catalog::locator(const Mission& mission,std::string_view name)const{
    const auto found=locators_.find(locator_key(name));if(found==locators_.end())return nullptr;
    const auto id=lower_case(mission.id),home=lower_case(mission.district);
    const auto own=[&](const Locator& l){return !l.global&&(l.scope==id||l.scope=="_"+id||l.scope==lower_case(mission.asset_group)
        ||std::find(mission.required_hulls.begin(),mission.required_hulls.end(),l.scope)!=mission.required_hulls.end());};
    const Locator* best=nullptr;int rank=0;
    for(const auto& l:found->second)
        if(const int r=own(l)?3:l.global&&l.scope==home?2:!l.global?1:0;r>rank){best=&l;rank=r;} // the first record of the best kind
    return best;
}
std::optional<std::array<float,16>> Catalog::place(const Mission& mission,std::string_view name,int slot)const{
    const auto* l=locator(mission,name);if(!l)return std::nullopt;
    if(slot>=0&&static_cast<std::size_t>(slot)<l->slots.size())return l->slots[static_cast<std::size_t>(slot)];
    auto out=l->slots.empty()?l->matrix:l->slots.front();
    out[14]-=5.f*static_cast<float>(slot); // a skater past the list: 5 m apart along the world's Z
    return out;
}
} // namespace skate3::missions
