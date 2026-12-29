// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/missions/entry.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace skate3::missions {
void EntryController::update(Point point){
    for(float f:point)if(!std::isfinite(f))throw std::invalid_argument("Invalid mission entry position");
    if(state_!=State::roaming)return;
    nearby_.clear();signups_.clear();
    for(const auto& m:catalog_.missions){
        if(admission_&&!admission_(m.id))continue;
        if(walk_in_&&!walk_in_(m.id))continue;
        // Only source-backed objective entries in this initial local test flow;
        // online/mode/teleport-only definitions require different admission.
        if(m.start_district()!=district_||!m.start||!startable(m)||m.signup_half_extent<=0)continue;
        signups_.push_back(&m);
        const auto& s=*m.start;const auto h=m.signup_half_extent;
        // the skater's box (GenerateTesterBBox 82DD7F68: his base -/+ 0.29 m, 1.74 m tall) against the sign-up's cube
        if(std::abs(point[0]-s[12])<=h+0.29f&&std::abs(point[2]-s[14])<=h+0.29f&&point[1]<=s[13]+h&&point[1]+1.74f>=s[13]-h)nearby_.push_back(&m);
    }
    const auto distance=[&](const Mission* m){const auto& s=*m->start;double d=0;for(unsigned i=0;i<3;++i){const double v=double(point[i])-s[12+i];d+=v*v;}return d;};
    std::stable_sort(nearby_.begin(),nearby_.end(),[&](auto* a,auto* b){return distance(a)<distance(b);});
    selected_=nearby_.empty()?nullptr:nearby_.front();
}
bool EntryController::open(){if(state_!=State::roaming||!selected_)return false;state_=State::confirmation;return true;}
bool EntryController::open(std::string_view id){
    const auto* m=catalog_.find(id);if(state_!=State::roaming||!m||(admission_&&!admission_(id))||!startable(*m))return false;
    if(!m->start_district().empty()&&((m->start_district()!=district_&&m->district!=district_)||!m->start))return false; // (an anywhere photo or film has no place: it opens where the player is)
    selected_=m;state_=State::confirmation;return true;}
bool EntryController::accept(){if(state_!=State::confirmation||!selected_)return false;state_=State::active;return true;}
void EntryController::decline(){if(state_==State::confirmation)state_=State::roaming;}
void EntryController::leave(){state_=State::roaming;selected_=nullptr;nearby_.clear();signups_.clear();}
}
