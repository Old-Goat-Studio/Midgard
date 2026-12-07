// SPDX-License-Identifier: Apache-2.0
// A world's folder (roadmap §7, "Worlds"; started in milestone 5.7): one folder per world, named
// by its id, in the player's data folder (or a dedicated server's saves/).
//
//   world.json   who the world is: id, name, description, seed, the game it belongs to, its
//                difficulty, when it was last played, and (a world made by New World, milestone
//                6.2) the home world the player chose. Read by the world list without opening
//                a database.
//   world.db     its state (SQLite; its `meta` table says the save format, milestone 6.3). For now
//   the clock (game_time and the time scale, so loading
//                restores the date to the second), where the player was, and the game's own
//                state by name (milestone 5.16: the player carried between scenes, each scene
//                as the player left it, a script's weather). Discovered bodies, quests, banks
//                and the rest join it in later phases.
//
// A player has several (milestone 6.2): each in its own folder under the game's worlds/ folder
// (list_worlds), the game opening the one played last.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <glm/glm.hpp>

namespace midgard {

class WorldError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// The home world as the player chose it on New World (milestone 6.2): the game's home world (the
// World Type of the scene a new game starts in) made with this seed, and in this shape and size
// if chosen. The game's other scenes keep their own.
struct WorldHome {
    std::uint64_t seed = 0;
    std::string shape;           // midgard/body.h's shape name; empty: the scene's own
    std::optional<double> size;  // midgard/world_type.h's world_size; none: the scene's own
    bool operator==(const WorldHome&) const = default;
};

struct WorldInfo {
    std::string id;  // 32 hex digits
    std::string name = "World";
    std::string description;
    std::uint64_t seed = 0;
    std::string game;               // the game's name, from its manifest
    std::string created;            // when, UTC (ISO 8601)
    std::string played;             // when it was last played, UTC (empty: never)
    std::string difficulty;         // a difficulty's id (empty: the game's default)
    std::optional<WorldHome> home;  // none: the home world as the game made it
    std::string character;          // who played it last (midgard/character_save.h; empty: none)
};

// A world in the list: who it is, and its folder.
struct WorldEntry {
    WorldInfo info;
    std::filesystem::path folder;
};

struct WorldClock {
    std::int64_t game_time = 0;
    double scale = 1.0;
};

// Where the player was when the world was last saved.
struct WorldPlace {
    glm::dvec3 position{0.0};
    glm::vec3 rotation{0.0f};  // Euler degrees, as in the transform component
    std::string scene;         // the scene they were in (empty: saved before scenes changed)
};

class WorldSave {
public:
    // Opens the world in `folder`, making it (world.json with a new id and seed, and world.db)
    // if it isn't there yet. Throws WorldError if it can't be read or written.
    // A world made now (no world.db yet) is saved in `format` (midgard/save_migrate.h); an older
    // one keeps the format it has.
    static WorldSave open(const std::filesystem::path& folder, const std::string& game,
                          int format = 1);
    // Makes a new world in its own folder in `worlds` (named by its new id): `wanted`'s name,
    // description, difficulty and home (its id, created and played are made here; its seed is
    // the home's, else a new one). Throws WorldError.
    static WorldSave create(const std::filesystem::path& worlds, const std::string& game,
                            WorldInfo wanted, int format = 1);
    // The worlds in `worlds` (those whose world.json can be read), the last played first.
    static std::vector<WorldEntry> list(const std::filesystem::path& worlds);
    // Deletes a world's folder, and all in it. Throws WorldError.
    static void remove(const std::filesystem::path& folder);

    // A new name and description, written to world.json. Throws WorldError.
    void rename(const std::string& name, const std::string& description);
    // Notes that it is being played now (its `played`). Throws WorldError.
    void mark_played();
    // Notes who is playing it (their character's id; empty: none). Throws WorldError.
    void set_character(const std::string& id);

    const WorldInfo& info() const { return info_; }
    // The save format of the state in world.db (midgard/save_slots.h's kFormat when it was made).
    int save_format() const;
    const std::filesystem::path& folder() const { return folder_; }
    // The clock as last saved; none in a new world.
    std::optional<WorldClock> clock() const;
    // Saves the clock (in one transaction). Throws WorldError.
    void save_clock(const WorldClock& clock) const;
    // Where the player was as last saved; none in a new world (or one saved before places were).
    std::optional<WorldPlace> place() const;
    void save_place(const WorldPlace& place) const;
    // The game's state by name (JSON text): one, or every one whose name starts with `prefix`;
    // saved all at once (in one transaction; an empty value removes it). Throws WorldError.
    std::optional<std::string> value(const std::string& name) const;
    std::map<std::string, std::string> values(const std::string& prefix) const;
    void save_values(const std::map<std::string, std::string>& values) const;

private:
    std::filesystem::path folder_;
    WorldInfo info_;
};

}  // namespace midgard
