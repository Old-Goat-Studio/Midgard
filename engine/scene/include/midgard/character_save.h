// SPDX-License-Identifier: Apache-2.0
// The player's characters (milestone 6.2): who they play as, carried from world to world. Each
// is a small file in the player's profile folder, characters/<id>.json:
//
//   {"format": 1, "id": "…32 hex digits…", "name": "Astrid",
//    "look": {"character": {"model": "asset:characters/hero.glb"}},
//    "stats": {…as midgard/stats.h's save…},
//    "created": "2026-11-16T10:00:00Z", "played": "2026-11-16T11:30:00Z"}
//
// "look" is laid over the player's components as the game designed them (a JSON merge patch:
// another model, another material; "transform" and "player" are the game's and are left
// alone). "stats" are the character's stats as last saved from a world: the world played with
// them starts from these. Items join them in milestone 6.5.
#pragma once

#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

namespace midgard {

class CharacterError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct CharacterInfo {
    std::string id;  // 32 hex digits
    std::string name = "Character";
    std::string look = "{}";  // JSON object: a merge patch over the player's components
    std::string stats;        // JSON (midgard/stats.h's save); empty: as the world has them
    std::string created;      // when, UTC (ISO 8601)
    std::string played;       // when it was last played, UTC (empty: never)
    int format = 1;           // the game's save format when it was last written (6.3's migrations)
};

namespace character_save {

// Makes a new character in `folder` (made if it isn't there): its name and look (anything but a
// JSON object: none); returns it. Throws CharacterError.
CharacterInfo create(const std::filesystem::path& folder, const std::string& name,
                     const std::string& look, int format = 1);
// The characters in `folder` (those whose file can be read), the last played first.
std::vector<CharacterInfo> list(const std::filesystem::path& folder);
// One of them; throws CharacterError if it isn't there or is damaged.
CharacterInfo load(const std::filesystem::path& folder, const std::string& id);
// Writes it whole, then puts it in place, so a crash never leaves half of one. Throws
// CharacterError.
void save(const std::filesystem::path& folder, const CharacterInfo& character);
// Notes that it is being played now (its `played`), and saves it. Throws CharacterError.
void mark_played(const std::filesystem::path& folder, CharacterInfo& character);
// Deletes its file. Throws CharacterError.
void remove(const std::filesystem::path& folder, const std::string& id);

// The player's components (JSON object text) with a look laid over them (a JSON merge patch;
// "transform" and "player" kept as they were). Text that isn't a JSON object stays as it is.
std::string dress(const std::string& components, const std::string& look);

}  // namespace character_save
}  // namespace midgard
