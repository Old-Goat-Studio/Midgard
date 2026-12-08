// SPDX-License-Identifier: Apache-2.0
// Save migrations (milestone 6.3 step 6). A game's save format is a number the designer raises
// when what is saved changes shape; for each step up (format N to N + 1) the designer lists what
// to do to the saved state, which is a set of values by name (JSON text, as world.db's `state`
// table holds them):
//
//   rename   name -> to      the value kept under a new name (a name ending in "/" renames
//                            every name that starts with it)
//   default  name = value    a value for a name that has none yet
//   drop     name            the value removed (a name ending in "/": all that start with it)
//   script                   the game's migrations.py `migrate(state, from_format)` is called,
//                            for what the other steps can't do (state: a dict, name -> value)
//
// In game_settings's "saves": {"format": 3, "oldest": 1, "migrations": [{"from": 1, "steps":
// [{"do": "rename", "name": "a", "to": "b"}, ...]}, {"from": 2, ...}]}. A save older than the
// game is brought forward step by step when it is loaded, after a copy of it is kept; a save
// newer than the game is never loaded or changed.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "midgard/character_save.h"

namespace midgard::save_migrate {

class MigrationError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct Step {
    std::string kind;   // rename, default, drop, script
    std::string name;   // rename, default and drop
    std::string to;     // rename
    std::string value;  // default (JSON text)
    bool operator==(const Step&) const = default;
};

struct Migration {
    int from = 1;  // takes a save of this format to the next
    std::vector<Step> steps;
    bool operator==(const Migration&) const = default;
};

// Calls the game's script for a "script" step: it changes `state` (name -> JSON text) in place;
// throws if the script fails. None set: a "script" step is an error.
using Script = std::function<void(std::map<std::string, std::string>& state, int from_format)>;

// The formats from `oldest` up to (not including) `format` that have no migration to the next.
std::vector<int> gaps(int oldest, int format, const std::vector<Migration>& migrations);

// Brings `state` from format `from` to `format`, a step at a time (a migration's steps in
// order). Throws MigrationError saying which format or step failed; `state` is then partly
// changed (work on a copy).
void apply(std::map<std::string, std::string>& state, int from, int format,
           const std::vector<Migration>& migrations, const Script& script);

// The same for a world.db file: its `state` rows changed in one transaction and its
// `meta.save_format` set to `format`, or nothing changed if anything fails.
void upgrade_database(const std::filesystem::path& world_db, int from, int format,
                      const std::vector<Migration>& migrations, const Script& script);

// A character made by an older game, brought forward by the same steps as a world's state. The
// state its steps see is "character/look" (the look, a JSON object) and "character/stats/<stat
// id>" (that stat's saved JSON, {"value": ..., "max": ...}); a step on any other name (the
// world's) does nothing to it, and a "script" step is given only these names. The character's
// look, stats and `format` are set from what comes out, or nothing changes if a step fails
// (MigrationError).
void upgrade_character(CharacterInfo& character, int format,
                       const std::vector<Migration>& migrations, const Script& script);

}  // namespace midgard::save_migrate
