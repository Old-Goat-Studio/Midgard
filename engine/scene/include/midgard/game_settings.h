// SPDX-License-Identifier: Apache-2.0
// The game's own settings for its screens (milestone 6.0), set on the editor's Project Page and
// kept in the database's meta table as "game.settings":
//
//   {"crosshair": "ui:...",                     the crosshair's picture ("": Midgard's dot)
//    "crosshair_views": "all",                  when it shows: "first" (first person, as it
//                                               starts), "all" (every view) or "none"
//    "crosshair_size": 32,                      dp across
//    "pointer": "ui:...",                       the mouse pointer over menus ("": the system's)
//    "menu_music": "mus_menu",                  a playlist that plays while a menu shows ("":
//                                               none; a screen can say not to)
//    "touch": {"buttons": [...]},               the touch controls' buttons (6.1;
//                                               midgard/touch_layout.h); none: Midgard's
//    "window": "windowed",                      how the game starts on a computer: "windowed"
//                                               or "fullscreen" (F11 or Alt+Enter switches)
//    "hud_groups": [{"id": "bars",              the HUD's groups of stats, in order: each where
//                    "name": "Bars",            on the screen it stands ("anchor": top_left,
//                    "anchor": "top_left",      top, top_right, left, center, right,
//                    "panel": true,             bottom_left, bottom, bottom_right), and a panel
//                    "background": [r,g,b,a]}]} behind it or none; groups at one place stack.
//                                               None: Midgard's two, bars top left and numbers
//                                               top right (default_hud_groups)
//    "new_world": {"shapes": ["sphere_outside"],  what a player's New World may choose (milestone
//                  "size_min": 1000,              6.2): the home world's shapes (none: any its
//                  "size_max": 8000,              World Type allows), the least and most size in
//                  "seed": true},                 metres (none: the World Type's), and whether
//                                               the seed is shown (false: always a new one)
//    "difficulties": [{"id": "normal",          the difficulty levels a world can be played at
//                      "name": "Normal",        (none: just Midgard's Normal): how much damage
//                      "damage_taken": 1.0,     the player takes (midgard.stats.damage) and
//                      "damage_dealt": 1.0,     deals (for scripts), how fast draining stats
//                      "survival_scale": 1.0,   drain (hunger, thirst), and the designer's own
//                      "values": {"loot": 2}}], numbers for scripts
//    "difficulty": "normal",                    the level a new world starts at (none: the
//                                               first)
//    "saves": {"autosave_room_change": true,   when the game saves by itself (milestone 6.3):
//              "autosave_minutes": 5,           on a change of scene; every so many minutes
//              "autosave_quit": true,           of play (0: never); on quitting. How many
//              "keep_autosaves": 3,             autosaves stay (1 to 20); whether there is a
//              "quicksave": true,               quicksave; how many named slots the player
//              "manual_slots": 10,              may fill (0 to 100); and a picture in each
//              "thumbnails": true}              slot
//    "fonts": {"captions": "ui:...",            the default fonts (midgard/screen.h's
//              "text": "", "entries": "",       DefaultFonts) for the text on buttons and
//              "values": ""}}                   ticks, text, text boxes and lists, and the
//                                               HUD's stat values: "", "Inconsolata",
//                                               "OpenDyslexic" or an Asset Library font
//
// Pictures are "ui:" content (PNG or JPEG from the Asset Library's GUI section), packed in
// game.pak. The splash is a screen (midgard/screen.h's role "splash"): the runtime reads it,
// its pictures and fonts before the game itself has loaded, so it shows while the rest loads.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "midgard/manifest.h"
#include "midgard/save_migrate.h"
#include "midgard/screen.h"
#include "midgard/touch_layout.h"
#include "midgard/ui_design.h"

namespace midgard {

// One of the HUD's groups of stats (each stat names its group: midgard/stats.h).
struct HudGroup {
    std::string id, name;
    std::string anchor = "top_left";
    bool panel = false;
    std::optional<Rgba> background;  // the panel's colour (none: Midgard's)
    bool operator==(const HudGroup&) const = default;
};
// Midgard's own: "bars" top left (stats' bars) and "numbers" top right (scores, counters, the
// position and the date), as the HUD has always shown them.
const std::vector<HudGroup>& default_hud_groups();
// The group a stat shows in: its own, if there's such a group; else its kind's ("bars" for a
// stat's bar, "numbers" for the rest), else the first group (the last, for numbers).
const HudGroup* hud_group_for(const std::vector<HudGroup>& groups, const std::string& group,
                              bool bar);

// What a player's New World may choose (milestone 6.2).
struct NewWorldOptions {
    std::vector<std::string> shapes;  // midgard/body.h's shape names; empty: any allowed
    std::optional<double> size_min, size_max;
    bool seed = true;  // the seed shown (and chosen) on New World
    bool operator==(const NewWorldOptions&) const = default;
};

// A difficulty level (milestone 6.2).
struct Difficulty {
    std::string id = "normal", name = "Normal";
    double damage_taken = 1.0, damage_dealt = 1.0, survival_scale = 1.0;
    std::vector<std::pair<std::string, double>> values;  // the designer's own, in their order
    bool operator==(const Difficulty&) const = default;
};

// When the game saves by itself, and what the player may keep (milestone 6.3; save_slots.h).
struct SaveSettings {
    bool autosave_room_change = true;
    int autosave_minutes = 5;  // of play; 0: not on a timer
    bool autosave_quit = true;
    int keep_autosaves = 3;
    bool quicksave = true;
    int manual_slots = 10;
    bool thumbnails = true;
    // The save format the game writes, the oldest it still loads, and the steps from each format
    // to the next (midgard/save_migrate.h).
    int format = 1;
    int oldest = 1;
    std::vector<save_migrate::Migration> migrations;
    bool operator==(const SaveSettings&) const = default;
};

struct GameSettings {
    std::string crosshair;
    std::string crosshair_views = "first";
    double crosshair_size = 32.0;
    std::string pointer;
    std::string menu_music;
    TouchLayout touch = default_touch_layout();
    std::string window = "windowed";  // or "fullscreen"
    DefaultFonts fonts;
    SaveSettings saves;
    std::vector<HudGroup> hud_groups = default_hud_groups();
    NewWorldOptions new_world;
    std::vector<Difficulty> difficulties;  // none: Midgard's Normal
    std::string difficulty;                // a new world's (empty: the first)
    // A level by id: that one, else the default (`difficulty`), else the first, else Normal.
    Difficulty difficulty_for(const std::string& id) const;
};

inline constexpr const char* kGameSettingsKey = "game.settings";

// From its JSON; anything it can't use is left as the default (the editor checks what's set).
GameSettings game_settings_from_json(const std::string& json);
// From a package's (or project's) database: the defaults without any.
GameSettings load_game_settings(const std::filesystem::path& database);
// The screen used as the splash screen (its role "splash"), read from a package's database
// before the game loads; none without one (or one that can't be read).
std::optional<ScreenDef> load_splash_screen(const std::filesystem::path& database);
// The package's interface design (its baked bake.json in game.pak), read before the game loads
// for the splash screen; nullptr if it has none or it can't be read.
std::shared_ptr<const Design> load_package_design(const std::filesystem::path& package_dir);
// A packaged file's bytes by content id (the manifest's content table, then game.pak), for what
// is needed before the game loads (empty if it isn't there).
std::vector<uint8_t> read_package_content(const std::filesystem::path& package_dir,
                                          const std::string& content);
// The font files packed under an Asset Library font's "ui:" folder: each one's name and bytes.
std::vector<std::pair<std::string, std::vector<uint8_t>>> read_package_fonts(
    const std::filesystem::path& package_dir, const std::string& folder);
// The same from a manifest's content and a reader (a running game's).
std::vector<std::pair<std::string, std::vector<uint8_t>>> package_fonts(
    const std::vector<ContentEntry>& content, const std::string& folder,
    const std::function<std::vector<uint8_t>(const std::string&)>& read);

}  // namespace midgard
