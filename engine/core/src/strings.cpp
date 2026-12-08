// SPDX-License-Identifier: Apache-2.0
#include "midgard/strings.h"

#include <unordered_map>

namespace midgard::strings {

const std::vector<Entry>& engine_table() {
    static const std::vector<Entry> table = {
        // The Worlds screen.
        {"engine.worlds.choose_first", "Choose a world first.", "Worlds screen: nothing chosen"},
        {"engine.worlds.renamed", "Renamed.", "Worlds screen, after Rename"},
        {"engine.worlds.playing_now", "That's the world being played: play another first.",
         "Worlds screen: Delete pressed on the world being played"},
        {"engine.worlds.delete_again", "Press Delete again to delete '{name}' for good.",
         "Worlds screen. {name}: the world's name"},
        {"engine.worlds.deleted", "Deleted '{name}'.", "Worlds screen. {name}: the world's name"},
        {"engine.worlds.playing_suffix", "playing now",
         "Worlds and Characters lists: after the one being played"},
        {"engine.worlds.fixed_size", "Fixed",
         "New World screen: the size, when the game has one world size only"},
        // The shapes a new home world can have.
        {"engine.shape.own", "The game's own", "New World screen: the shape the game made itself"},
        {"engine.shape.bounded_area", "Bounded area", "World shape"},
        {"engine.shape.flat_cylinder", "Flat-wrap cylinder", "World shape"},
        {"engine.shape.curved_cylinder", "Inside a cylinder", "World shape"},
        {"engine.shape.sphere_outside", "Planet", "World shape"},
        {"engine.shape.sphere_inside", "Hollow world", "World shape"},
        // The Characters screen.
        {"engine.characters.playing_as", "Playing as {name}",
         "Characters screen. {name}: the character's name"},
        {"engine.characters.none", "No character chosen", "Characters screen"},
        {"engine.characters.choose_first", "Choose a character first.",
         "Characters screen: nothing chosen"},
        {"engine.characters.made", "Made {name}.", "Characters screen. {name}: the new character"},
        {"engine.characters.renamed", "Renamed.", "Characters screen, after Rename"},
        {"engine.characters.playing_now",
         "That's the character being played: choose another first.",
         "Characters screen: Delete pressed on the character being played"},
        {"engine.characters.delete_again", "Press Delete again to delete {name} for good.",
         "Characters screen. {name}: the character's name"},
        {"engine.characters.deleted", "Deleted {name}.",
         "Characters screen. {name}: the character's name"},
        // The Saves screen and the pause menu.
        {"engine.saves.saved", "Saved.", "Saves screen, after Save"},
        {"engine.saves.quicksaved", "Quicksaved.", "Pause menu, after Quicksave"},
        {"engine.saves.choose_first", "Choose a save first.", "Saves screen: nothing chosen"},
        {"engine.saves.couldnt_save", "Couldn't save: {why}",
         "Saves screen. {why}: the reason, from the messages below"},
        {"engine.saves.couldnt_load", "Couldn't load: {why}", "Saves screen. {why}: the reason"},
        {"engine.saves.couldnt_delete", "Couldn't delete: {why}",
         "Saves screen. {why}: the reason"},
        {"engine.saves.delete_again", "Press Delete again to delete '{name}' for good.",
         "Saves screen. {name}: the save's name"},
        {"engine.saves.deleted", "Deleted '{name}'.", "Saves screen. {name}: the save's name"},
        {"engine.saves.newer_game_mark", "newer game",
         "Saves list: after a save made by a newer version of the game"},
        {"engine.saves.when", "{year}-{month}-{day} {hour}:{minute}",
         "Saves screen: a save's date and time, in the player's own time zone. {year}, {month}, "
         "{day}, {hour} (24-hour) and "
         "{minute} are numbers, two digits where they are short; {hour12} is 1 to 12 and {ampm} is "
         "am or pm, for a 12-hour clock: {hour12}:{minute} {ampm, select, am {AM} pm {PM} other "
         "{}}"},
        {"engine.saves.details", "Saved {when}  \xC2\xB7  played {played}  \xC2\xB7  {place}",
         "Saves screen, the chosen save. {when}: date and time, {played}: time played (see "
         "played_hours, played_minutes), {place}: the scene's name"},
        {"engine.saves.played_hours", "{hours} h {minutes} min", "Saves screen: time played"},
        {"engine.saves.played_minutes", "{minutes} min",
         "Saves screen: time played, under an hour"},
        {"engine.saves.newer_details", "saved by a newer version of the game: it can't be loaded",
         "Saves screen: added to the details of such a save"},
        {"engine.saves.damaged_one", "{count} save is damaged and can't be shown.",
         "Saves screen: when no save is chosen"},
        {"engine.saves.damaged_many", "{count} saves are damaged and can't be shown.",
         "Saves screen: when no save is chosen"},
        // Why a save, a load or a world didn't happen (after "Couldn't save: " and the like).
        {"engine.saves.no_world_to_save", "there is no world to save", "Saving"},
        {"engine.saves.no_quicksave", "this game has no quicksave", "Saving"},
        {"engine.saves.no_quicksave_yet", "There is no quicksave yet.",
         "Pressing Quick Load before any Quick Save"},
        {"engine.saves.no_slots", "this game has no named save slots", "Saving"},
        {"engine.saves.slots_full",
         "all {count} save slots are used: write over one, or delete one",
         "Saving. {count}: the number of slots the game allows"},
        {"engine.saves.no_world_to_load", "there is no world to load into", "Loading"},
        {"engine.saves.no_such_slot", "there is no slot '{id}' (or it is damaged)",
         "Loading. {id}: the save's id"},
        {"engine.saves.newer_version", "'{name}' was saved by a newer version of the game",
         "Loading a save or a world. {name}: its name"},
        {"engine.saves.too_old",
         "'{name}' is from an older version of the game (save format {format}) that can't be "
         "brought forward",
         "Loading a save or a world. {name}: its name, {format}: its save format number"},
        {"engine.saves.no_copy", "can't keep a copy of '{name}' before changing it",
         "Loading an older world. {name}: its name"},
        // The Language screen (Settings' Language button).
        {"engine.language.changed", "Language: {name}", "Language screen, after choosing"},
        {"engine.language.choose_first", "Choose a language first.",
         "Language screen: nothing chosen"},
        {"engine.language.exported", "Wrote the strings to {path}",
         "Language screen, after Export Strings. {path}: the folder"},
        {"engine.language.export_failed", "Couldn't write the strings: {why}",
         "Language screen. {why}: the reason"},
        {"engine.language.no_profile",
         "there is nowhere to keep them (this game has no player profile)",
         "Language screen: the reason Export Strings couldn't write"},
        // The portal menu.
        {"engine.portal.renamed", "Renamed.", "Portal menu, after Rename"},
        {"engine.portal.name_empty", "A portal's name can't be empty.", "Portal menu"},
        {"engine.portal.title", "Portal", "Portal menu (Midgard's own): the heading"},
        {"engine.portal.rename", "Rename", "Portal menu (Midgard's own): the button"},
        {"engine.portal.save", "Save", "Portal menu: the Rename button while the name is edited"},
        {"engine.portal.travel", "Travel to",
         "Portal menu (Midgard's own): above the other portals"},
        {"engine.portal.close", "Close", "Portal menu (Midgard's own): the button"},
    };
    return table;
}

const char* engine_english(const std::string& key) {
    static const std::unordered_map<std::string, const char*> index = [] {
        std::unordered_map<std::string, const char*> m;
        for (const Entry& e : engine_table()) m.emplace(e.key, e.english);
        return m;
    }();
    const auto it = index.find(key);
    return it == index.end() ? nullptr : it->second;
}

std::string substitute(const std::string& message,
                       const std::map<std::string, std::string>& values) {
    std::string out;
    for (size_t i = 0; i < message.size(); ++i) {
        const size_t close = message[i] == '{' ? message.find('}', i) : std::string::npos;
        if (close != std::string::npos) {
            const auto it = values.find(message.substr(i + 1, close - i - 1));
            if (it != values.end()) {
                out += it->second;
                i = close;
                continue;
            }
        }
        out += message[i];
    }
    return out;
}

}  // namespace midgard::strings
