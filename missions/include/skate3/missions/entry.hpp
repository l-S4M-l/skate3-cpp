// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/missions/runtime.hpp"
#include <functional>
namespace skate3::missions {
// HOST entry lifecycle: the sign-ups the skater's box stands in, and the open sign-up page (research/CAREER_STORY.md 58). Who is admitted is the
// career's to say (set_admission).
class EntryController {
public:
    enum class State { roaming, confirmation, active };
    explicit EntryController(const Catalog& catalog,std::string district={}):catalog_(catalog),district_(district.empty()?catalog.district:std::move(district)){}
    void update(Point point);
    bool open();
    bool open(std::string_view id);
    bool accept();
    void decline();
    void leave();
    void set_admission(std::function<bool(std::string_view)> check){admission_=std::move(check);}
    // Walk-in sign-ups only (update): e.g. completed challenges are left out there but stay open to the Challenge Map (open(id)).
    void set_walk_in_filter(std::function<bool(std::string_view)> check){walk_in_=std::move(check);}
    // ==== career story ==== which challenges have a sign-up at all. Default (none set): the ones with authored owned objectives
    // (and the tutorials), which is all the host's own flow can run; with the retail state graphs every challenge type can start.
    void set_startable(std::function<bool(const Mission&)> check){startable_=std::move(check);}
    bool startable(const Mission& m)const{return startable_?startable_(m):!m.lot_parent_key&&!m.graph_group&&!(m.owned_objectives.empty()&&(m.family!="tutorial"||m.objectives.empty()));} // an Own the Lot activity has no sign-up of its own: its lot starts it
    State state()const{return state_;}
    const Mission* selected()const{return selected_;}
    const std::vector<const Mission*>& nearby()const{return nearby_;}
    const std::vector<const Mission*>& signups()const{return signups_;} // every one that can be walked into in the district (roaming)
private:
    const Catalog& catalog_;
    std::string district_;
    State state_=State::roaming;
    const Mission* selected_{};
    std::vector<const Mission*> nearby_,signups_;
    std::function<bool(std::string_view)> admission_;
    std::function<bool(std::string_view)> walk_in_;
    std::function<bool(const Mission&)> startable_;
};
}
