// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/apt_renderer.hpp"
#include <array>
#include <set>

namespace skate3::assets {
// Published scoring state, not pad/gesture recognition. The backend owns names,
// awards, timers and event edges; this class only runs the original HUD movie.
struct TrickDisplayInput {
    bool available=false;
    int sequence_score{},line_score{},sequence_timer{};
    float line_time{},line_capacity{},multiplier=1.f;
    bool clean{},sketchy{};
    std::array<bool,4> stance{};
    std::string localized_trick_name;
    std::array<AptValue,5> metrics{};
    std::vector<AptValue> context_tricks;
};
struct TrickDisplayEvents { bool new_trick{},modified_trick{},close_tricks{},context_changed{}; }; // context_changed: TrickDisplay.ContextTrickDone
class TrickDisplayScreen final:public AptHost {
public:
    explicit TrickDisplayScreen(std::shared_ptr<const AptMovieContext>);
    ~TrickDisplayScreen() override;
    void publish(TrickDisplayInput,TrickDisplayEvents={});
    void set_minimal(bool); // the trick's name without the score and the multiplier (82666BC0: states 20 / 24, 21 / 25)
    void update(double seconds);
    void render(std::vector<render::UiVertex>&,std::vector<render::UiBatch>&)const;
    AptPlayer* player()const{return player_.get();}
    std::string localize(std::string_view key)const; // the movie's localisation table (ASCII), the key itself when absent
    const std::set<std::string>& missing()const{return missing_;}
    AptValue global(std::string_view)override;
    AptValue invoke(const AptValue&,std::string_view,std::span<const AptValue>)override;
private:
    void call(std::string_view);
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    TrickDisplayInput input_;
    double clock_{};
    bool minimal_{};
    std::set<std::string> missing_;
};
}
