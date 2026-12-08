// SPDX-License-Identifier: Apache-2.0
// The engine's own player-facing text (milestone 6.4 step 1). Every message the engine writes
// for the player itself (a Saves screen saying "Saved.", the Worlds screen asking you to press
// Delete again) is a string with a key, "engine.<area>.<what>", written in English here with a
// note for translators. A message may hold {name} placeholders, which the game fills in. A
// language pack (step 2) replaces any of them by key; the English here is the fallback.
//
// The designer's own text has keys too, made from its place in the data, and kept in the project's
// string table by the editor: screen.<screen>.<element> (an element's text), stat.<id>,
// difficulty.<id>, and the ones the project already had (game title, scene and calendar names).
#pragma once

#include <map>
#include <string>
#include <vector>

namespace midgard::strings {

struct Entry {
    const char* key;
    const char* english;
    const char* note;  // for the translator: where it appears, what the {placeholders} are
};

// Every engine string, in a fixed order.
const std::vector<Entry>& engine_table();
// The English of an engine key; nullptr if there is none.
const char* engine_english(const std::string& key);

// The message with each {name} replaced by its value (an unknown {name} is left as it is).
std::string substitute(const std::string& message,
                       const std::map<std::string, std::string>& values);

}  // namespace midgard::strings
