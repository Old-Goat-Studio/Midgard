// SPDX-License-Identifier: Apache-2.0
// Save slots (milestone 6.3): snapshots of one world, kept in that world's own folder, so
// deleting a world deletes its saves.
//
//   worlds/<id>/slots/<slot>/   save.json        what the slot is (see Slot below)
//                               world.db         a copy of the world's state at that moment
//                               character/<id>.json  the character as they were (if any)
//                               thumb.png        a small picture of the view (if any)
//
// Kinds: autosaves (the newest few kept, the oldest replaced), one quicksave, manual slots the
// player names, and "before-load": the world as it was just before a slot was loaded over it,
// so a load can be undone once. A slot's id is its folder's name; scripts and screens pass it
// back. Every slot is written whole beside its place and then put there, so a crash never
// leaves half of one (a leftover is cleaned up at the next write).
//
// The save format (kFormat) says how the state inside is laid out. A slot saved by a newer game
// is refused; migrations for older ones come with milestone 6.3's step 6.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "midgard/character_save.h"

namespace midgard {

class SlotError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

namespace save_slots {

constexpr int kFormat = 1;  // the save format this game writes (world.db's `meta`: save_format)

enum class Kind { Auto, Quick, Manual, BeforeLoad };
const char* kind_name(Kind kind);  // "auto", "quick", "manual" or "before-load"

struct SlotInfo {
    std::string id;  // its folder's name: auto-000007, quick, manual-000003 or before-load
    Kind kind = Kind::Manual;
    std::string name;
    std::string saved;      // when, UTC (ISO 8601)
    std::uint64_t seq = 0;  // counts up across all of a world's slots: orders slots saved together
    double seconds_played = 0.0;
    std::string scene;         // the scene the player was in
    std::string character_id;  // empty: none
    std::string character_name;
    std::string game_version;
    int format = kFormat;
    bool has_thumbnail = false;
};

struct Slot {
    SlotInfo info;
    std::filesystem::path folder;
};

// What to write. The world's files on disk are what is copied: the game saves the world first.
struct SlotRequest {
    Kind kind = Kind::Manual;
    std::string name;     // empty: "Save <n>" for a manual slot, "Autosave" and "Quicksave"
    std::string replace;  // a manual slot's id to write over (empty: a new slot)
    double seconds_played = 0.0;
    std::string scene, game_version;
    std::optional<CharacterInfo> character;  // as they are now
    std::vector<std::uint8_t> thumbnail;     // PNG bytes; empty: none
    int keep_autosaves = 3;                  // how many autosaves stay (at least 1)
};

// Writes a slot for the world in `world_folder` and returns it. A Quick slot replaces the old
// one; an Auto slot is new, and the oldest beyond `keep_autosaves` go. Throws SlotError.
Slot write(const std::filesystem::path& world_folder, const SlotRequest& request);

// A world's slots, the newest first. A slot that can't be read (no save.json, damaged, no
// world.db) is left out, and said in `problems` when given.
std::vector<Slot> list(const std::filesystem::path& world_folder,
                       std::vector<std::string>* problems = nullptr);
std::optional<Slot> find(const std::filesystem::path& world_folder, const std::string& id);

// Deletes a slot. Throws SlotError if there isn't one.
void remove(const std::filesystem::path& world_folder, const std::string& id);

// Puts a slot's state in place of the world's (world.db). First the world as it is now is kept
// as "before-load" (described by `current`, whose kind is ignored), unless the slot is
// "before-load" itself. Throws SlotError if the slot is missing, damaged or saved by a newer
// game; the world is then as it was. Returns the slot.
Slot restore(const std::filesystem::path& world_folder, const std::string& id,
             const std::optional<SlotRequest>& current = std::nullopt);

// The character a slot holds; none if it holds none (or can't be read).
std::optional<CharacterInfo> character(const Slot& slot);
// The slot's picture, or an empty path.
std::filesystem::path thumbnail(const Slot& slot);

}  // namespace save_slots
}  // namespace midgard
