// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/challenge_map.hpp"
#include <array>
#include <map>
#include <memory>
#include <set>
namespace skate3::assets {
// Original Welcome state backend. Profile delivery/persistence remains owned by
// the startup host; this controller never silently creates a completed career.
struct WelcomeSetupModel {int difficulty=0; int camera_height=0; bool welcome_complete=false;};
class WelcomeSetupScreen final : public AptHost {
public:
    WelcomeSetupScreen(std::shared_ptr<const AptMovieContext>,WelcomeSetupModel&);
    void open();
    bool input(FeInput);
    void update(double seconds);
    void render(std::vector<render::UiVertex>&,std::vector<render::UiBatch>&) const;
    // Native826099C0 waits for BOTH preview producers to release before pop.
    void preview_released(unsigned producer);
    int state() const {return state_;}
    bool is_open() const {return open_;}
    bool leaving() const {return leaving_;} // answered: the outro plays
    bool ready() const {return open_&&intro_complete_&&!leaving_;}
    AptPlayer* player() const {return player_.get();}
    const std::set<std::string>& missing() const {return missing_;}
    AptValue global(std::string_view) override;
    AptValue invoke(const AptValue&,std::string_view,std::span<const AptValue>) override;
    std::function<const AptTextureBinding*(std::string_view)> textures;
    std::function<void(const std::string&)> sound_sink; // the host's FE sound queue (Audio.PlaySound)
    const AptTextureBinding* image_texture(std::string_view name) const override;
    int key_up=12,key_down=13;
private:
    void present_state(int);
    void fit_description();
    void leave();
    std::shared_ptr<const AptMovieContext> movie_;
    WelcomeSetupModel& model_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    int state_=0;
    double clock_=0;
    bool open_=false,intro_complete_=false,leaving_=false;
    std::array<bool,2> released_{};
    std::size_t next_image_index_=0;
    std::map<std::string,const AptTextureBinding*,std::less<>> image_slots_;
    std::set<std::string> missing_;
    mutable std::set<std::string> texture_requests_;
};
}
