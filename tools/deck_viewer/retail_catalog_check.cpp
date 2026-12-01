// SPDX-License-Identifier: GPL-3.0-only
// Console check of the run-time challenge catalogue (challenge/retail_catalog.hpp) over the user's own game data.
// No file is written.
//
//   skate3_retail_catalog_check <game data folder (with big/ and content/)> [--reference <bundle.s3mission>]
//                               [--dlc-root <dir> | --no-dlc] [--show-allowed] [--warnings] [--workers N]
//
// Builds the catalogue from the retail files, prints its counts and timing, and with --reference compares it with a bundle
// packed by tools/mission_data/prepare_district.py --all-worlds (S3MIS022): mission by mission, field by field, floats bit for
// bit (the largest float difference is reported). Every difference is printed with the mission id and field; the last line is
// `RETAIL_CATALOG differences=N allowed=M`. Exit 1 when a difference is not on the allow-list below.
//
// Allow-list (deliberate differences: the retail value is kept where the Python bundle is lossy; retail_catalog.hpp). Each rule
// only admits a value the bundle LACKS and the retail data has; a value that differs is always a difference.
//   display_in_hud           the bundle has no DisplayInHUD (the packer reads `Hash_014F34B886D669A4`, an export made with the
//                            name image calls the field `DisplayInHUD`; attrib_hash64("DisplayInHUD") = 0x014F34B886D669A4).
//   dlc_local_data           challenge_start / leader_start / endpoint_indicator / spline_indicators of a DLC challenge: the
//                            export reads mission arenas from content/missions.big only; the pack's own arena is read here.
//   stale_export_local_data  the same four fields of a base-game challenge when the bundle was packed from an export that
//                            lacks mission-locators.json / mission-splines.json or the tVisualEditorData `locator` (the shared
//                            29 Oct export; the current export.py writes all three: lines 199, 377, 378). Against a bundle
//                            packed from a complete export this rule admits nothing (0 on the reference run).
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/retail_catalog.hpp"
#include "skate3/missions/runtime.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace skate3;

namespace {

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct Comparison {
    std::size_t differences = 0, allowed = 0;
    std::map<std::string, std::size_t> allowed_by_rule;
    double max_float = 0.0;
    bool show_allowed = false;
    const std::map<std::string, std::string>* dlc = nullptr; // challenge id -> package

    static std::string show(const std::string& s) {
        std::string out = "\"";
        for (const char c : s.substr(0, 90)) out += c == '\n' ? ' ' : c;
        if (s.size() > 90) out += "...";
        return out + "\"";
    }
    void differ(const std::string& where, const std::string& field, const std::string& reference, const std::string& retail, const char* rule = nullptr) {
        if (rule) {
            ++allowed;
            ++allowed_by_rule[rule];
            if (!show_allowed) return;
        } else ++differences;
        std::cout << (rule ? "ALLOWED " : "DIFF ") << where << " " << field << ": reference=" << reference << " retail=" << retail;
        if (rule) std::cout << " [" << rule << "]";
        std::cout << "\n";
    }
    void text(const std::string& where, const std::string& field, const std::string& a, const std::string& b, const char* rule = nullptr) {
        if (a != b) differ(where, field, show(a), show(b), rule);
    }
    template <class T> void value(const std::string& where, const std::string& field, const T& a, const T& b, const char* rule = nullptr) {
        if (a != b) differ(where, field, std::to_string(a), std::to_string(b), rule);
    }
    void number(const std::string& where, const std::string& field, float a, float b, const char* rule = nullptr) {
        if (std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b)) return;
        max_float = (std::max)(max_float, double(std::abs(a - b)));
        char buf[96];
        std::snprintf(buf, sizeof buf, "%.9g", a);
        const std::string ra = buf;
        std::snprintf(buf, sizeof buf, "%.9g (difference %.3g)", b, double(std::abs(a - b)));
        differ(where, field, ra, buf, rule);
    }
    template <std::size_t N> void numbers(const std::string& where, const std::string& field, const std::array<float, N>& a, const std::array<float, N>& b, const char* rule = nullptr) {
        for (std::size_t i = 0; i < N; ++i) number(where, field + "[" + std::to_string(i) + "]", a[i], b[i], rule);
    }
    template <class T, class Each> void optional(const std::string& where, const std::string& field, const std::optional<T>& a, const std::optional<T>& b, const Each& each, const char* missing_rule = nullptr) {
        if (a.has_value() != b.has_value()) return differ(where, field, a ? "present" : "absent", b ? "present" : "absent", !a && b ? missing_rule : nullptr);
        if (a) each(*a, *b);
    }
    template <class T, class Each> void list(const std::string& where, const std::string& field, const std::vector<T>& a, const std::vector<T>& b, const Each& each, const char* rule = nullptr) {
        if (a.size() != b.size()) differ(where, field + ".size", std::to_string(a.size()), std::to_string(b.size()), rule);
        for (std::size_t i = 0; i < (std::min)(a.size(), b.size()); ++i) each(field + "[" + std::to_string(i) + "]", a[i], b[i]);
    }
};

void compare_events(Comparison& c, const std::string& where, const std::string& field, const std::vector<missions::PresentationEvent>& a,
                    const std::vector<missions::PresentationEvent>& b) {
    c.list(where, field, a, b, [&](const std::string& f, const missions::PresentationEvent& x, const missions::PresentationEvent& y) {
        c.value(where, f + ".type", x.type, y.type);
        c.text(where, f + ".arg1", x.arg1, y.arg1);
        c.text(where, f + ".arg2", x.arg2, y.arg2);
    });
}

template <class T> bool same_bits(const T& a, const T& b) { return std::memcmp(&a, &b, sizeof(T)) == 0; }
bool same_indicator(const missions::Mission::SplineIndicator& x, const missions::Mission::SplineIndicator& y) {
    if (x.objective != y.objective || x.source != y.source || x.spline_guid != y.spline_guid || !same_bits(x.transform, y.transform) ||
        x.segments.size() != y.segments.size())
        return false;
    for (std::size_t i = 0; i < x.segments.size(); ++i)
        if (!same_bits(x.segments[i], y.segments[i])) return false;
    return true;
}
// Every indicator of `reference` is in `retail`, in order (the bundle lacks some, none differs).
bool indicators_subset(const std::vector<missions::Mission::SplineIndicator>& reference, const std::vector<missions::Mission::SplineIndicator>& retail) {
    std::size_t at = 0;
    for (const auto& x : reference) {
        while (at < retail.size() && !same_indicator(x, retail[at])) ++at;
        if (at == retail.size()) return false;
        ++at;
    }
    return true;
}

void compare_mission(Comparison& c, const missions::Mission& a, const missions::Mission& b) {
    const std::string w = a.id;
    const bool dlc = c.dlc && c.dlc->contains(a.id);
    const char* local_rule = dlc ? "dlc_local_data" : "stale_export_local_data";
    c.text(w, "title", a.title, b.title);
    c.text(w, "description", a.description, b.description);
    c.text(w, "family", a.family, b.family);
    c.text(w, "district", a.district, b.district);
    const auto opt_float = [&](const char* field, const std::optional<float>& x, const std::optional<float>& y) {
        c.optional(w, field, x, y, [&](float p, float q) { c.number(w, field, p, q); });
    };
    opt_float("follow_max_distance_meters", a.follow_max_distance_meters, b.follow_max_distance_meters);
    opt_float("countdown_delay_seconds", a.countdown_delay_seconds, b.countdown_delay_seconds);
    opt_float("team_introduction_delay_seconds", a.team_introduction_delay_seconds, b.team_introduction_delay_seconds);
    opt_float("out_of_bounds_seconds", a.out_of_bounds_seconds, b.out_of_bounds_seconds);
    opt_float("replay_wait_seconds", a.replay_wait_seconds, b.replay_wait_seconds);
    c.value(w, "spawn_offboard", a.spawn_offboard, b.spawn_offboard);
    c.value(w, "reset_ai_lines_on_bail", a.reset_ai_lines_on_bail, b.reset_ai_lines_on_bail);
    c.value(w, "reset_ai_lines_on_session_marker", a.reset_ai_lines_on_session_marker, b.reset_ai_lines_on_session_marker);
    c.value(w, "reset_objectives_on_session_marker", a.reset_objectives_on_session_marker, b.reset_objectives_on_session_marker);
    c.text(w, "central_complete", a.central_complete, b.central_complete);
    c.text(w, "central_failed", a.central_failed, b.central_failed);
    c.text(w, "central_return_to_area", a.central_return_to_area, b.central_return_to_area);
    c.text(w, "central_team_indication", a.central_team_indication, b.central_team_indication);
    c.text(w, "audio_player_restart", a.audio_player_restart, b.audio_player_restart);
    c.text(w, "audio_player_failed", a.audio_player_failed, b.audio_player_failed);
    c.text(w, "audio_player_quit", a.audio_player_quit, b.audio_player_quit);
    c.text(w, "audio_player_succeed", a.audio_player_succeed, b.audio_player_succeed);
    c.text(w, "audio_player_won", a.audio_player_won, b.audio_player_won);
    c.value(w, "challenge_type", a.challenge_type, b.challenge_type);
    c.list(w, "map_tags", a.map_tags, b.map_tags, [&](const std::string& f, const std::string& x, const std::string& y) { c.text(w, f, x, y); });
    c.optional(w, "spot", a.spot, b.spot, [&](const missions::Mission::SpotRequirements& x, const missions::Mission::SpotRequirements& y) {
        c.number(w, "spot.own", x.own, y.own);
        c.number(w, "spot.kill", x.kill, y.kill);
    });
    c.number(w, "signup_half_extent", a.signup_half_extent, b.signup_half_extent);
    const auto opt_matrix = [&](const char* field, const std::optional<std::array<float, 16>>& x, const std::optional<std::array<float, 16>>& y, const char* rule) {
        c.optional(w, field, x, y, [&](const std::array<float, 16>& p, const std::array<float, 16>& q) { c.numbers(w, field, p, q); }, rule);
    };
    opt_matrix("start", a.start, b.start, nullptr);
    opt_matrix("challenge_start", a.challenge_start, b.challenge_start, local_rule);
    opt_matrix("leader_start", a.leader_start, b.leader_start, local_rule);
    c.optional(w, "endpoint_indicator", a.endpoint_indicator, b.endpoint_indicator,
               [&](const missions::Mission::EndpointIndicator& x, const missions::Mission::EndpointIndicator& y) {
                   c.value(w, "endpoint_indicator.spline_guid", x.spline_guid, y.spline_guid);
                   c.numbers(w, "endpoint_indicator.transform", x.transform, y.transform);
               }, local_rule);
    if (a.spline_indicators.size() < b.spline_indicators.size() && indicators_subset(a.spline_indicators, b.spline_indicators))
        c.differ(w, "spline_indicators.size", std::to_string(a.spline_indicators.size()), std::to_string(b.spline_indicators.size()), local_rule);
    else
        c.list(w, "spline_indicators", a.spline_indicators, b.spline_indicators,
               [&](const std::string& f, const missions::Mission::SplineIndicator& x, const missions::Mission::SplineIndicator& y) {
                   c.value(w, f + ".objective", x.objective, y.objective);
                   c.value(w, f + ".source", x.source, y.source);
                   c.value(w, f + ".spline_guid", x.spline_guid, y.spline_guid);
                   c.numbers(w, f + ".transform", x.transform, y.transform);
                   c.list(w, f + ".segments", x.segments, y.segments, [&](const std::string& g, const auto& s, const auto& t) {
                       for (std::size_t i = 0; i < 4; ++i) c.numbers(w, g + "[" + std::to_string(i) + "]", s[i], t[i]);
                   });
               });
    c.optional(w, "signup_camera", a.signup_camera, b.signup_camera, [&](const missions::Mission::SignupCamera& x, const missions::Mission::SignupCamera& y) {
        c.numbers(w, "signup_camera.location", x.location, y.location);
        c.numbers(w, "signup_camera.direction", x.direction, y.direction);
        c.number(w, "signup_camera.fov_degrees", x.fov_degrees, y.fov_degrees);
    });
    c.optional(w, "follow_end_volume_id", a.follow_end_volume_id, b.follow_end_volume_id,
               [&](std::uint64_t x, std::uint64_t y) { c.value(w, "follow_end_volume_id", x, y); });
    c.list(w, "volumes", a.volumes, b.volumes, [&](const std::string& f, const missions::Volume& x, const missions::Volume& y) {
        c.value(w, f + ".id", x.id, y.id);
        c.text(w, f + ".name", x.name, y.name);
        c.value(w, f + ".supported", x.supported, y.supported);
        c.text(w, f + ".unsupported_reason", x.unsupported_reason, y.unsupported_reason);
        c.numbers(w, f + ".center", x.center, y.center);
        for (std::size_t i = 0; i < 3; ++i) c.numbers(w, f + ".axes[" + std::to_string(i) + "]", x.axes[i], y.axes[i]);
        c.numbers(w, f + ".half", x.half, y.half);
    });
    c.list(w, "objectives", a.objectives, b.objectives, [&](const std::string& f, const missions::Objective& x, const missions::Objective& y) {
        c.text(w, f + ".id", x.id, y.id);
        c.text(w, f + ".name", x.name, y.name);
        c.text(w, f + ".label_hint", x.label_hint, y.label_hint);
        c.text(w, f + ".source", x.source, y.source);
        c.text(w, f + ".source_record", x.source_record, y.source_record);
        c.value(w, f + ".checkbox_row", x.checkbox_row, y.checkbox_row);
        c.optional(w, f + ".trigger_activation_mode", x.trigger_activation_mode, y.trigger_activation_mode,
                   [&](std::uint32_t p, std::uint32_t q) { c.value(w, f + ".trigger_activation_mode", p, q); });
        c.optional(w, f + ".display_in_hud", x.display_in_hud, y.display_in_hud, [&](bool p, bool q) { c.value(w, f + ".display_in_hud", p, q); }, "display_in_hud");
        c.value(w, f + ".hints_first", x.hints_first, y.hints_first);
        compare_events(c, w, f + ".activation_events", x.activation_events, y.activation_events);
        c.list(w, f + ".hints", x.hints, y.hints, [&](const std::string& g, const missions::HintObjective& p, const missions::HintObjective& q) {
            c.text(w, g + ".name", p.name, q.name);
            c.text(w, g + ".source", p.source, q.source);
            compare_events(c, w, g + ".events", p.events, q.events);
        });
        c.list(w, f + ".failures", x.failures, y.failures, [&](const std::string& g, const missions::Objective::Failure& p, const missions::Objective::Failure& q) {
            c.text(w, g + ".name", p.name, q.name);
            c.text(w, g + ".source", p.source, q.source);
            c.text(w, g + ".text", p.text, q.text);
        });
    });
    c.list(w, "owned_objectives", a.owned_objectives, b.owned_objectives, [&](const std::string& f, std::uint32_t x, std::uint32_t y) { c.value(w, f, x, y); });
    c.value(w, "owned_point_requirement", a.owned_point_requirement, b.owned_point_requirement);
    c.list(w, "killed_it_groups", a.killed_it_groups, b.killed_it_groups,
           [&](const std::string& f, const missions::Mission::ObjectiveGroup& x, const missions::Mission::ObjectiveGroup& y) {
               c.value(w, f + ".point_requirement", x.point_requirement, y.point_requirement);
               c.list(w, f + ".objectives", x.objectives, y.objectives, [&](const std::string& g, std::uint32_t p, std::uint32_t q) { c.value(w, g, p, q); });
           });
    c.optional(w, "teleport", a.teleport, b.teleport, [&](const missions::Mission::TeleportExit& x, const missions::Mission::TeleportExit& y) {
        c.text(w, "teleport.world", x.world, y.world);
        c.text(w, "teleport.stream", x.stream, y.stream);
        c.text(w, "teleport.locator", x.locator, y.locator);
        c.numbers(w, "teleport.transform", x.transform, y.transform);
        c.value(w, "teleport.volume", x.volume, y.volume);
    });
    c.text(w, "world", a.world, b.world);
    c.text(w, "asset_group", a.asset_group, b.asset_group);
    c.value(w, "flow_type", a.flow_type, b.flow_type);
    c.value(w, "flow_count", a.flow_count, b.flow_count);
}

void compare_location(Comparison& c, const std::string& where, const missions::MapLocation& a, const missions::MapLocation& b) {
    c.text(where, "id", a.id, b.id);
    c.text(where, "title", a.title, b.title);
    c.text(where, "description", a.description, b.description);
    c.text(where, "locator", a.locator, b.locator);
    c.numbers(where, "transform", a.transform, b.transform);
}

void compare_operations(Comparison& c, const std::string& where, const std::vector<missions::ProgressionOperation>& a, const std::vector<missions::ProgressionOperation>& b) {
    c.list(where, "operations", a, b, [&](const std::string& f, const missions::ProgressionOperation& x, const missions::ProgressionOperation& y) {
        c.text(where, f + ".method", x.method, y.method);
        c.text(where, f + ".target", x.target, y.target);
    });
}

void compare(Comparison& c, const missions::Catalog& a, const missions::Catalog& b) {
    c.text("catalog", "district", a.district, b.district);
    c.value("catalog", "format_version", a.format_version, b.format_version);
    c.value("catalog", "missions.size", a.missions.size(), b.missions.size());
    // by id, then the order
    std::map<std::string, const missions::Mission*> retail;
    for (const auto& m : b.missions) retail[m.id] = &m;
    std::set<std::string> seen;
    for (const auto& m : a.missions) {
        seen.insert(m.id);
        const auto it = retail.find(m.id);
        if (it == retail.end()) {
            c.differ(m.id, "mission", "present", "absent");
            continue;
        }
        compare_mission(c, m, *it->second);
    }
    for (const auto& m : b.missions)
        if (!seen.contains(m.id)) c.differ(m.id, "mission", "absent", "present");
    for (std::size_t i = 0; i < (std::min)(a.missions.size(), b.missions.size()); ++i)
        if (a.missions[i].id != b.missions[i].id) {
            c.differ("catalog", "missions[" + std::to_string(i) + "].id (order)", a.missions[i].id, b.missions[i].id);
            break;
        }
    c.list("catalog", "locations", a.locations, b.locations,
           [&](const std::string& f, const missions::MapLocation& x, const missions::MapLocation& y) { compare_location(c, "catalog." + f, x, y); });
    c.list("catalog", "map_filters", a.map_filters, b.map_filters, [&](const std::string& f, const missions::MapFilter& x, const missions::MapFilter& y) {
        c.text("catalog." + f, "id", x.id, y.id);
        c.text("catalog." + f, "label", x.label, y.label);
        c.text("catalog." + f, "helper", x.helper, y.helper);
        c.text("catalog." + f, "source", x.source, y.source);
    });
    c.text("catalog", "location_category_title", a.location_category_title, b.location_category_title);
    c.list("catalog", "map_districts", a.map_districts, b.map_districts, [&](const std::string& f, const missions::MapDistrict& x, const missions::MapDistrict& y) {
        const std::string w = "catalog." + f;
        c.text(w, "world", x.world, y.world);
        c.text(w, "title", x.title, y.title);
        c.text(w, "helper", x.helper, y.helper);
        c.list(w, "locations", x.locations, y.locations,
               [&](const std::string& g, const missions::MapLocation& p, const missions::MapLocation& q) { compare_location(c, w + "." + g, p, q); });
    });
    compare_operations(c, "career_start", a.career_start, b.career_start);
    std::map<std::string, const missions::CompletionAction*> actions;
    for (const auto& action : b.completion_actions) actions[action.id] = &action;
    std::set<std::string> seen_actions;
    c.value("catalog", "completion_actions.size", a.completion_actions.size(), b.completion_actions.size());
    for (const auto& action : a.completion_actions) {
        seen_actions.insert(action.id);
        const auto it = actions.find(action.id);
        const std::string w = "action " + action.id;
        if (it == actions.end()) {
            c.differ(w, "action", "present", "absent");
            continue;
        }
        const auto& other = *it->second;
        c.text(w, "mission", action.mission, other.mission);
        c.text(w, "source", action.source, other.source);
        compare_operations(c, w, action.operations, other.operations);
        c.list(w, "triggers", action.triggers, other.triggers, [&](const std::string& f, const missions::ObservatoryTrigger& x, const missions::ObservatoryTrigger& y) {
            c.value(w, f + ".kind", x.kind, y.kind);
            c.value(w, f + ".value", x.value, y.value);
            c.list(w, f + ".ids", x.ids, y.ids, [&](const std::string& g, const std::string& p, const std::string& q) { c.text(w, g, p, q); });
        });
    }
    for (const auto& action : b.completion_actions)
        if (!seen_actions.contains(action.id)) c.differ("action " + action.id, "action", "absent", "present");
    for (std::size_t i = 0; i < (std::min)(a.completion_actions.size(), b.completion_actions.size()); ++i)
        if (a.completion_actions[i].id != b.completion_actions[i].id) {
            c.differ("catalog", "completion_actions[" + std::to_string(i) + "].id (order)", a.completion_actions[i].id, b.completion_actions[i].id);
            break;
        }
}

void print_counts(const missions::Catalog& catalog) {
    std::map<std::string, std::size_t> by_district, by_family;
    std::size_t objectives = 0, volumes = 0, supported = 0, hints = 0, failures = 0, events = 0, starts = 0, local_starts = 0, leader_starts = 0, cameras = 0,
                indicators = 0, teleports = 0, kill_groups = 0, spots = 0, shown = 0;
    for (const auto& m : catalog.missions) {
        ++by_district[m.district.empty() ? "(none)" : m.district];
        ++by_family[m.family];
        objectives += m.objectives.size();
        volumes += m.volumes.size();
        for (const auto& v : m.volumes) supported += v.supported;
        for (const auto& o : m.objectives) {
            hints += o.hints.size();
            failures += o.failures.size();
            events += o.activation_events.size();
            for (const auto& h : o.hints) events += h.events.size();
            shown += o.display_in_hud.has_value();
        }
        starts += m.start.has_value();
        local_starts += m.challenge_start.has_value();
        leader_starts += m.leader_start.has_value();
        cameras += m.signup_camera.has_value();
        indicators += m.spline_indicators.size();
        teleports += m.teleport.has_value();
        kill_groups += m.killed_it_groups.size();
        spots += m.spot.has_value();
    }
    std::cout << "RETAIL_CATALOG format=" << catalog.format_version << " district=" << catalog.district << " missions=" << catalog.missions.size()
              << " objectives=" << objectives << " volumes=" << volumes << " (boxes " << supported << ")\n";
    std::cout << "RETAIL_CATALOG districts:";
    for (const auto& [name, n] : by_district) std::cout << " " << name << "=" << n;
    std::cout << "\nRETAIL_CATALOG families:";
    for (const auto& [name, n] : by_family) std::cout << " " << name << "=" << n;
    std::cout << "\nRETAIL_CATALOG starts=" << starts << " local_starts=" << local_starts << " leader_starts=" << leader_starts << " signup_cameras=" << cameras
              << " spline_indicators=" << indicators << " teleports=" << teleports << " spots=" << spots << " kill_it_groups=" << kill_groups << " hints=" << hints
              << " failure_objectives=" << failures << " presentation_events=" << events << " display_in_hud=" << shown << "\n";
    std::size_t district_locations = 0, operations = catalog.career_start.size(), triggers = 0;
    for (const auto& d : catalog.map_districts) district_locations += d.locations.size();
    for (const auto& a : catalog.completion_actions) {
        operations += a.operations.size();
        triggers += a.triggers.size();
    }
    std::cout << "RETAIL_CATALOG locations=" << catalog.locations.size() << " filters=" << catalog.map_filters.size() << " map_districts=" << catalog.map_districts.size()
              << " (locations " << district_locations << ") category_title=\"" << catalog.location_category_title << "\" career_start=" << catalog.career_start.size()
              << " completion_actions=" << catalog.completion_actions.size() << " (operations " << operations << ", triggers " << triggers << ")\n";
}

} // namespace

int main(int argc, char** argv) try {
    if (argc < 2) {
        std::cerr << "usage: skate3_retail_catalog_check <game data folder> [--reference <bundle.s3mission>] [--dlc-root <dir> | --no-dlc] [--show-allowed] "
                     "[--warnings] [--workers N]\n";
        return 2;
    }
    const std::filesystem::path data = argv[1];
    std::filesystem::path reference, dlc_root;
    bool no_dlc = false, show_allowed = false, show_warnings = false; bool show_left_out = false;
    unsigned workers = 0;
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--reference" && i + 1 < argc) reference = argv[++i];
        else if (arg == "--dlc-root" && i + 1 < argc) dlc_root = argv[++i];
        else if (arg == "--no-dlc") no_dlc = true;
        else if (arg == "--show-allowed") show_allowed = true;
        else if (arg == "--warnings") show_warnings = true;
        else if (arg == "--left-out") show_left_out = true;
        else if (arg == "--workers" && i + 1 < argc) workers = static_cast<unsigned>(std::atoi(argv[++i]));
        else {
            std::cerr << "unknown argument " << arg << "\n";
            return 2;
        }
    }
    std::vector<std::filesystem::path> packs;
    if (!no_dlc) packs = dlc_root.empty() ? assets::find_dlc_bigs() : assets::dlc_bigs_in(dlc_root);

    const double t0 = now_ms();
    const assets::ChallengeDb db(data / "big" / "db.big", packs);
    const double t1 = now_ms();
    challenge::RetailCatalogOptions options;
    options.game_data = data;
    options.dlc_bigs = packs;
    options.workers = workers;
    std::vector<std::string> warnings;
    challenge::RetailCatalogStats stats;
    const auto catalog = challenge::build_retail_catalog(db, options, &warnings, &stats);
    const double t2 = now_ms();
    // a second build over the same database: the vaults are parsed already (what a later rebuild in the game costs)
    challenge::RetailCatalogStats again;
    const auto second = challenge::build_retail_catalog(db, options, nullptr, &again);
    const double t3 = now_ms();

    std::cout << "RETAIL_CATALOG packs=" << packs.size() << " vaults=" << stats.vaults << " rows=" << stats.rows << " trigger_volumes=" << stats.trigger_volumes
              << " mission_locators=" << stats.mission_locators << " mission_splines=" << stats.mission_splines << " global_locators=" << stats.global_locators
              << " dlc_missions=" << stats.mission_package.size() << " lua_chunk_errors=" << stats.lua_chunk_errors << " warnings=" << warnings.size() << "\n";
    print_counts(catalog);
    if (show_left_out) { // every `challenges` row the catalogue does not hold: its template, world and stream
        std::set<std::string> held;
        for (const auto& m : catalog.missions) held.insert(m.id);
        std::size_t left = 0;
        for (const auto& spot : stats.spots)
            if (!held.contains(spot.id)) {
                ++left;
                std::cout << "RETAIL_CATALOG left out: " << spot.id << " template=" << spot.template_name << " world=" << spot.world << " stream=" << spot.world_stream
                          << " package=" << spot.package << (spot.shipped ? "" : " (stream not shipped)") << '\n';
            }
        std::cout << "RETAIL_CATALOG left out " << left << " of " << stats.spots.size() << " challenge rows\n";
    }
    std::printf("RETAIL_CATALOG time: database index %.0f ms, build %.0f ms (vaults %.0f | spatial %.0f, in parallel; strings %.0f, missions %.0f, map %.0f, "
                "progression %.0f), rebuild %.0f ms\n",
                t1 - t0, t2 - t1, stats.vaults_ms, stats.spatial_ms, stats.strings_ms, stats.missions_ms, stats.map_ms, stats.progression_ms, t3 - t2);
    if (second.missions.size() != catalog.missions.size() || second.completion_actions.size() != catalog.completion_actions.size())
        std::cout << "RETAIL_CATALOG PROBLEM: a second build gave another catalogue\n";
    if (show_warnings)
        for (const auto& text : warnings) std::cout << "WARNING " << text << "\n";

    if (reference.empty()) return 0;
    const auto packed = missions::Catalog::read(reference);
    Comparison comparison;
    comparison.show_allowed = show_allowed;
    comparison.dlc = &stats.mission_package;
    compare(comparison, packed, catalog);
    for (const auto& [rule, n] : comparison.allowed_by_rule) std::cout << "RETAIL_CATALOG allowed " << rule << "=" << n << "\n";
    if (comparison.max_float > 0) std::printf("RETAIL_CATALOG largest float difference %.9g\n", comparison.max_float);
    std::cout << "RETAIL_CATALOG differences=" << comparison.differences << " allowed=" << comparison.allowed << "\n";
    return comparison.differences ? 1 : 0;
} catch (const std::exception& error) {
    std::cerr << "skate3_retail_catalog_check: " << error.what() << "\n";
    return 2;
}
