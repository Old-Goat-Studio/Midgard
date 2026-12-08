// SPDX-License-Identifier: Apache-2.0
// The player's stats, scores and counters (milestone 6.0, midgard/stats.h).
#include <doctest/doctest.h>

#include <nlohmann/json.hpp>

#include "midgard/game_settings.h"
#include "midgard/stats.h"

using namespace midgard::stats;

namespace {

Stats project_stats() {
    Stats s;
    s.define({stat_from_json("health", "Health",
                             R"({"kind": "stat", "max": 100, "regen": 2, "delay": 3})"),
              stat_from_json("stamina", "Stamina", R"({"max": 50, "regen": 10})"),
              stat_from_json("score", "Score", R"({"kind": "score"})"),
              stat_from_json("keys", "Keys", R"({"kind": "counter", "max": 5})"),
              stat_from_json("coins", "Coins", R"({"kind": "counter"})")});
    return s;
}

}  // namespace

TEST_CASE("stats are read from their table's JSON, with their kind's defaults") {
    const StatDef health = stat_from_json("health", "Health", "{}");
    CHECK(health.kind == Kind::stat);
    CHECK(health.min == 0.0);
    CHECK(health.max == 100.0);
    CHECK(health.start == 100.0);  // (a stat starts full)
    const StatDef score = stat_from_json("score", "Score", R"({"kind": "score"})");
    CHECK(score.start == 0.0);
    CHECK_FALSE(score.capped());
    const StatDef keys = stat_from_json("keys", "Keys", R"({"kind": "counter", "max": 5.4})");
    CHECK(keys.max == 5.0);  // (whole)
    CHECK(keys.capped());
    CHECK_FALSE(stat_from_json("c", "C", R"({"kind": "counter"})").capped());  // (no target)
    // A start outside the range is brought into it.
    CHECK(stat_from_json("m", "Mana", R"({"max": 20, "start": 50})").start == 20.0);
    CHECK_THROWS_WITH_AS(stat_from_json("x", "Luck", R"({"kind": "dice"})"),
                         "Stat 'Luck' has an unknown kind 'dice'", StatError);
    CHECK_THROWS_AS(stat_from_json("x", "Luck", R"({"min": 10, "max": 5})"), StatError);
    CHECK_THROWS_AS(stat_from_json("x", "Luck", R"({"max": "lots"})"), StatError);
    CHECK_THROWS_AS(stat_from_json("x", "Luck", "[1]"), StatError);
}

TEST_CASE("stats stay in their range; scores and counters are whole") {
    Stats s = project_stats();
    CHECK(s.get("health") == 100.0);
    CHECK(s.get("Health") == 100.0);  // (by name too, case ignored)
    CHECK(s.get("HEALTH") == 100.0);
    CHECK_FALSE(s.get("luck"));
    CHECK(s.add("health", -30) == 70.0);
    CHECK(s.add("health", -500) == 0.0);
    CHECK(s.set("health", 1e9) == 100.0);
    CHECK(s.add("score", 10.6) == 11.0);
    CHECK(s.add("score", -100) == 0.0);  // (never below its least)
    CHECK(s.add("score", 1e6) == 1e6);   // (no most)
    CHECK(s.add("keys", 9) == 5.0);      // (up to its target)
    CHECK(s.add("coins", 999) == 999.0);
    CHECK_FALSE(s.set("luck", 1));
}

TEST_CASE("a stat refills after its delay, and a script can raise its most") {
    Stats s = project_stats();
    s.add("health", -50);
    s.update(2.0);
    CHECK(s.get("health") == 50.0);  // (still within its 3 second delay)
    s.update(2.0);                   // 4 s since it dropped: refilling at 2 a second
    CHECK(s.get("health") == doctest::Approx(54.0));
    s.update(100.0);
    CHECK(s.get("health") == 100.0);
    CHECK(s.set_max("health", 150));
    CHECK(s.find("health")->max == 150.0);
    s.update(10.0);
    CHECK(s.get("health") == 120.0);
    CHECK_FALSE(s.set_max("score", 10));   // (a score has no most)
    CHECK_FALSE(s.set_max("health", -5));  // (not below its least)
    CHECK(s.set_max("health", 80));        // (lowered: the value follows)
    CHECK(s.get("health") == 80.0);
    CHECK(s.reset("health"));  // back to its start and its designed most
    CHECK(s.find("health")->max == 100.0);
    CHECK(s.get("health") == 100.0);
}

TEST_CASE("a frame's changes are told once a stat, before and after") {
    Stats s = project_stats();
    s.take_changes();
    s.add("score", 5);
    s.add("score", 5);
    s.add("health", -10);
    s.add("health", 10);  // (back where it was: no change)
    s.set("keys", 0);     // (it was 0)
    const auto changes = s.take_changes();
    REQUIRE(changes.size() == 1);
    CHECK(changes[0].id == "score");
    CHECK(changes[0].before == 0.0);
    CHECK(changes[0].after == 10.0);
    CHECK(s.take_changes().empty());
}

TEST_CASE("defining again keeps values, fitted; a saved world brings them back") {
    Stats s = project_stats();
    s.add("health", -40);
    s.add("score", 25);
    s.set_max("stamina", 80);
    // The designer lowers Health's most and removes Coins while the game runs.
    s.define({stat_from_json("health", "Health", R"({"max": 50})"),
              stat_from_json("stamina", "Stamina", R"({"max": 50, "regen": 10})"),
              stat_from_json("score", "Score", R"({"kind": "score"})"),
              stat_from_json("keys", "Keys", R"({"kind": "counter", "max": 5})"),
              stat_from_json("gems", "Gems", R"({"kind": "counter", "start": 3})")});
    CHECK(s.get("health") == 50.0);
    CHECK(s.get("score") == 25.0);
    CHECK(s.find("stamina")->max == 80.0);  // (its design didn't change: the script's most stays)
    CHECK_FALSE(s.get("coins"));
    CHECK(s.get("gems") == 3.0);

    const nlohmann::json saved = s.save();
    Stats fresh = project_stats();
    fresh.restore(saved);
    CHECK(fresh.get("score") == 25.0);
    CHECK(fresh.get("health") == 50.0);
    CHECK(fresh.find("stamina")->max == 80.0);
    CHECK(fresh.get("coins") == 0.0);  // (not in the save: as it starts)
    CHECK(fresh.take_changes().empty());
    fresh.restore(nlohmann::json("nonsense"));  // (a damaged save changes nothing)
    CHECK(fresh.get("score") == 25.0);
}

TEST_CASE("a position and a clock only show on the HUD: they have no value") {
    Stats s;
    s.define({stat_from_json("health", "Health", R"({"max": 100})"),
              stat_from_json("where", "Position", R"({"kind": "position"})"),
              stat_from_json("when", "Date", R"({"kind": "clock", "show": ["time", "season"]})"),
              stat_from_json("all", "Clock", R"({"kind": "clock"})")});
    const StatDef* where = s.find("Position");
    REQUIRE(where);
    CHECK(where->display());
    CHECK(std::string(kind_name(where->kind)) == "position");
    CHECK_FALSE(s.find("health")->display());
    // The parts in their own order, whatever order they were listed in; all but the weekday
    // by default.
    CHECK(s.find("when")->show == std::vector<std::string>{"season", "time"});
    CHECK(s.find("all")->show == clock_default_parts());
    // No value to read or change, and none saved.
    CHECK_FALSE(s.get("where"));
    CHECK_FALSE(s.set("where", 5.0));
    CHECK_FALSE(s.add("when", 1.0));
    CHECK_FALSE(s.set_max("when", 10.0));
    CHECK_FALSE(s.reset("where"));
    s.reset_all();
    s.update(1.0);
    const nlohmann::json saved = s.save();
    CHECK(saved.contains("health"));
    CHECK_FALSE(saved.contains("where"));
    s.restore(R"({"where": {"value": 3}})"_json);
    CHECK_FALSE(s.get("where"));
    // A part a clock can't show, or a show that isn't a list, is an error.
    CHECK_THROWS_AS(stat_from_json("x", "X", R"({"kind": "clock", "show": ["fortnight"]})"),
                    StatError);
    CHECK_THROWS_AS(stat_from_json("x", "X", R"({"kind": "clock", "show": "time"})"), StatError);
}

TEST_CASE("a stat's looks and group: read, said as CSS, a bad look refused by name") {
    const StatDef d = stat_from_json(
        "health", "Health",
        R"({"group": "vitals", "label_style": {"font_size": 22, "color": [1, 0, 0], "bold": true},
            "value_style": {"font": "OpenDyslexic", "italic": true}})");
    CHECK(d.group == "vitals");
    CHECK(*d.label_style.font_size == 22.0);
    CHECK(d.label_style.bold);
    const std::string label = midgard::text_style_css(d.label_style);
    CHECK(label.find("font-size: 22dp") != std::string::npos);
    CHECK(label.find("color: #ff0000ff") != std::string::npos);
    CHECK(label.find("font-weight: bold") != std::string::npos);
    const std::string value = midgard::text_style_css(d.value_style);
    CHECK(value.find("font-family: OpenDyslexic") != std::string::npos);
    CHECK(value.find("font-style: italic") != std::string::npos);
    CHECK(midgard::text_style_css(StatDef{}.label_style).empty());
    // A language pack's font and a Library font go by the family name the UI loaded them under.
    midgard::ScreenStyle pack_font;
    pack_font.font = "lang:ko";
    CHECK(midgard::text_style_css(pack_font) == "font-family: font_lang_ko; ");
    pack_font.font = "ui:fonts/Fancy";
    CHECK(midgard::text_style_css(pack_font) == "font-family: font_ui_fonts_Fancy; ");
    // A clock (no numbers) keeps its looks too.
    CHECK(stat_from_json("c", "Clock", R"({"kind": "clock", "label_style": {"bold": true}})")
              .label_style.bold);
    CHECK_THROWS_WITH_AS(stat_from_json("h", "Health", R"({"value_style": {"font": "Comic"}})"),
                         doctest::Contains("Health"), StatError);
    CHECK_THROWS_AS(stat_from_json("h", "Health", R"({"label_style": {"color": "red"}})"),
                    StatError);
}

TEST_CASE("the HUD's groups: Midgard's two, or the game's, each stat finding its own") {
    const midgard::GameSettings none = midgard::game_settings_from_json("{}");
    REQUIRE(none.hud_groups.size() == 2);
    CHECK(none.hud_groups[0].anchor == "top_left");
    CHECK(none.hud_groups[1].anchor == "top_right");
    const midgard::GameSettings s = midgard::game_settings_from_json(
        R"({"hud_groups": [{"id": "vitals", "name": "Vitals", "anchor": "bottom_left",
                            "panel": true, "background": [0, 0, 1, 0.5]},
                           {"id": "points", "anchor": "nowhere"}]})");
    REQUIRE(s.hud_groups.size() == 2);
    CHECK(s.hud_groups[0].panel);
    CHECK((*s.hud_groups[0].background)[3] == 0.5);
    CHECK(s.hud_groups[1].anchor == "top_left");  // (an unknown place: the first)
    CHECK(s.hud_groups[1].name == "points");
    CHECK(midgard::hud_group_for(s.hud_groups, "points", true)->id == "points");
    CHECK(midgard::hud_group_for(s.hud_groups, "", true)->id == "vitals");       // (a bar: first)
    CHECK(midgard::hud_group_for(s.hud_groups, "gone", false)->id == "points");  // (last)
}
