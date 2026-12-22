// SPDX-License-Identifier: GPL-3.0-only
// The queue rules of the challenges' presentation groups (research/PRESENTATION_DIRECTOR.md section 1).
#include "../../viewer/examples/presentation_director.hpp"
#include <cstdlib>
#include <iostream>
#include <string>

using skate3::viewer::host::PresentationDirector;

static void check(bool ok, const char* what) {
    if (!ok) { std::cerr << "FAIL: " << what << '\n'; std::exit(1); }
}

int main() {
    std::string log;
    PresentationDirector director;
    director.run = [&](const PresentationDirector::Group& group, const PresentationDirector::Event& event) -> PresentationDirector::Wait {
        log += group.name + event.arg1 + " ";
        if (event.type != 4) return {};
        return [left = 1.f](float seconds) mutable { return (left -= seconds) <= 0.f; };
    };
    const auto say = [](std::string text) { return PresentationDirector::Event{3, std::move(text), ""}; };
    const PresentationDirector::Event wait{4, "w", ""};
    const auto took = [&] { return std::exchange(log, {}); };

    director.start({"A", {say("1"), wait, say("2")}});
    check(took() == "A1 Aw ", "an idle director runs a group at once, up to its first wait");
    director.start({"A", {say("again")}});
    director.start({"B", {say("1"), wait}});
    director.start({"B", {say("again")}});
    director.start({"A", {say("behind B")}});
    check(took().empty() && director.has("A") && director.has("B") && !director.has("C"), "one group runs, the others stand in line");
    director.update(.5f);
    check(took().empty(), "the wait holds the group");
    director.update(.5f);
    check(took() == "A2 B1 Bw ", "the wait is over: the group's end, then the next in line");
    director.update(1.f);
    check(took() == "Abehind B " && !director.has("A") && !director.has("B"), "neither the running nor the last waiting group was taken twice");

    director.start({"0", {wait}});
    for (char name = '1'; name <= '9'; ++name) director.start({std::string(1, name), {say("")}});
    took();
    director.update(1.f);
    check(took() == "1 2 3 4 5 6 7 8 ", "eight groups wait at most");

    director.start({"A", {wait, say("1")}});
    director.start({"B", {say("1")}});
    director.clear();
    director.update(9.f);
    check(took() == "Aw " && !director.has("A"), "a cleared director says nothing more");
    director.start({"B", {say("1")}});
    check(took() == "B1 ", "and starts afresh");
    std::cout << "PASS: presentation director\n";
}
