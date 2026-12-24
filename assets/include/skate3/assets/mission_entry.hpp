// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/retail_screen.hpp"
#include <array>
namespace skate3::assets {
struct MissionEntryModel {
    enum class View { hidden, nearby, confirmation, dmo } view=View::hidden;
    // ==== object dropper ==== the object HUD (the SignUpHUD's type 1 in hud2/actionoverlay2, kActionOverlayState_DMOGrab = 4): the
    // movie's InitDMOHUD reads HUDComponents.DMO_GetParams (8265D2E0) = [cannot upright, cannot reset, a session marker is placed,
    // the object is on the marker, false] (RECOVERED, side-session notes ce-object-dropper-ida-a.md).
    std::array<bool,5> dmo_params{};
    std::string title,description,family;
    std::vector<std::string> objectives;
    // ==== career story ==== the Kill It list and the challenge's standing (controls/challenge_info, session notes
    // poster-killit-report.md): HUDComponents.SignUp_GetNumObjectives(killed) / SignUp_GetObjectiveTitle(index, killed),
    // Mission.IsChallengeKillable / IsChallengeOwned / IsChallengeKilled. Killable and not owned: the two lists cross-fade
    // ("Own it:" / "Kill it:"); killable and owned: the Kill it list alone; not killable: Own it alone.
    std::vector<std::string> killed_objectives;
    bool killable=false,owned=false,killed=false;
    // Mission.AreRewardsShownForChallenge / GetBoardSalesReward(isMap, killedBlock): the board sales of the Owned and the
    // Killed block; the movie's InitRewards shows a line while its amount is > 0 and not earned yet.
    bool rewards_shown=false;std::uint32_t owned_reward=0,killed_reward=0;
    bool can_accept=false;
    // ==== career story ==== a team challenge's teammates (controls/pick_teammate + challenge_info.InitTeammates; session
    // notes pick-teammate-report.md). RECOVERED shapes: TeammateSelect.GetSelectedTeammates / GetAvailableTeammates =
    // [count, name ...] (plain names), GetNumTeammatesForChallenge = 1 or 2, GetTeamName, Mission.ShowCareerTeammates,
    // Mission.HasUnlockedEnoughTeammatesForChallenge. INFERRED: the number needed = Competitors.Count - 1 of a `Teams`
    // challenge; the teammates who come along = the first of the roster (the interactive chooser, states 30 / 22, is not
    // entered: which host event opens it and when the pick is final are not recovered).
    bool team_challenge=false;int teammate_slots=0;std::string team_name;std::vector<std::string> teammates;
    // The chooser (the poster's state 30 = controls/pick_teammate in mode 1), host-owned: `picking` shows it, `picks` are the
    // roster indices chosen so far, `pick_key` is an Apt key code to hand the movie this frame (UpdateInput). `picked` is
    // the movie's answer: the roster index of Game.OnMenuSelect(menu, value, text) (value - 1), -1 none.
    bool picking=false;std::vector<int> picks;std::uint32_t pick_key=0;int picked=-1;
    // The chooser's highlight: Mission.SetTeammateMenuIndex(isMap, index), the 0-based teammate the menu stands on, which
    // the control reports after every UpdateInput; -1: not reported since the last fill.
    int menu_index=-1;
    // ChallengeObjectivesScreen: which goals of both lists are done, and whether the challenge is replayed from the map to kill it.
    std::vector<bool> done,killed_done;bool kill_replay=false;
};
// Plays the original actionoverlay2/challenge_signup movies and imported controls.
// Does not synthesize UI geometry, positions, icons, animation or button art.
class MissionEntryScreen {
public:
    using TextureLookup=std::function<const AptTextureBinding*(std::string_view)>;
    MissionEntryScreen(std::shared_ptr<const AptMovieContext> overlay,std::shared_ptr<const AptMovieContext> poster,MissionEntryModel&,TextureLookup);
    ~MissionEntryScreen();
    void update(double seconds);
    void render(std::vector<render::UiVertex>&,std::vector<render::UiBatch>&)const;
    std::vector<std::string> warnings()const;
    std::vector<std::u16string> visible_texts()const;
    // The Apt key table (CrossbarTables::apt_keys): the poster's controls compare UpdateInput's key with the globals
    // AptUp / AptDown / AptNext (controls/menu_picker, the teammate chooser's menu).
    void set_apt_keys(std::map<std::string,std::uint32_t,std::less<>> keys);
    AptPlayer* poster_player() const;
    AptPlayer* overlay_player() const;
private:
    struct Movie;
    std::unique_ptr<Movie> overlay_,poster_;
    MissionEntryModel& model_;
    MissionEntryModel::View previous_=MissionEntryModel::View::hidden;
};
// The pause menu's "Challenge Objectives" (FE state 70, screen 61 challenge/challenge_objectives): the running challenge's goals, a tick
// at each one done, and the board sales still to earn. Only B does something (8260AF60): back to the pause menu.
class ChallengeObjectivesScreen final : public RetailScreen {
public:
    ChallengeObjectivesScreen(std::shared_ptr<const AptMovieContext>,const MissionEntryModel&);
protected:
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object,std::string_view method,std::span<const AptValue> args) override;
private:
    const MissionEntryModel& model_;
};
}
