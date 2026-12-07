// SPDX-License-Identifier: Apache-2.0
#include "midgard/world_save.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <random>
#include <sstream>

#include <sqlite3.h>
#include <nlohmann/json.hpp>

namespace midgard {
namespace {

// world.db's tables (its user_version is 1).
constexpr const char* kWorldSchema = R"(
CREATE TABLE IF NOT EXISTS clock (
    id        INTEGER PRIMARY KEY CHECK (id = 1),
    game_time INTEGER NOT NULL,   -- game seconds since year 1, month 1, day 1 (midgard/calendar.h)
    scale     REAL NOT NULL       -- game seconds per real second
);
CREATE TABLE IF NOT EXISTS place (  -- where the player was (version 2)
    id INTEGER PRIMARY KEY CHECK (id = 1),
    x REAL NOT NULL, y REAL NOT NULL, z REAL NOT NULL,  -- metres, double precision
    rx REAL NOT NULL, ry REAL NOT NULL, rz REAL NOT NULL,  -- Euler degrees
    scene TEXT  -- the scene they were in (version 3)
);
CREATE TABLE IF NOT EXISTS state (  -- the game's own state by name, as JSON (version 4)
    name  TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS meta (  -- facts about the file itself (save slots, milestone 6.3)
    name  TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
PRAGMA user_version = 4;
)";

struct Db {
    sqlite3* db = nullptr;
    explicit Db(const std::filesystem::path& file) {
        const std::u8string u8 = file.u8string();
        if (sqlite3_open(std::string(u8.begin(), u8.end()).c_str(), &db) != SQLITE_OK)
            throw WorldError("can't open " + file.string());
    }
    ~Db() { sqlite3_close(db); }
    void exec(const char* sql) const {
        char* err = nullptr;
        if (sqlite3_exec(db, sql, nullptr, nullptr, &err) != SQLITE_OK) {
            const std::string message = err ? err : "?";
            sqlite3_free(err);
            throw WorldError("world.db: " + message);
        }
    }
};

std::string new_id() {
    std::random_device rd;
    char out[33];
    std::snprintf(out, sizeof(out), "%08x%08x%08x%08x", rd(), rd(), rd(), rd());
    return out;
}

std::string now_utc() {
    const std::time_t t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char out[32];
    std::strftime(out, sizeof(out), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return out;
}

// world.json's contents (format 2 from milestone 6.2: the difficulty, when it was played, and
// the home world chosen; format 1 worlds read the same, without them).
nlohmann::json info_json(const WorldInfo& i) {
    nlohmann::json j = {{"format", 2},
                        {"id", i.id},
                        {"name", i.name},
                        {"description", i.description},
                        {"seed", std::to_string(i.seed)},  // (JSON numbers are doubles elsewhere)
                        {"game", i.game},
                        {"created", i.created}};
    if (!i.played.empty()) j["played"] = i.played;
    if (!i.difficulty.empty()) j["difficulty"] = i.difficulty;
    if (!i.character.empty()) j["character"] = i.character;
    if (i.home) {
        nlohmann::json h = {{"seed", std::to_string(i.home->seed)}};
        if (!i.home->shape.empty()) h["shape"] = i.home->shape;
        if (i.home->size) h["size"] = *i.home->size;
        j["home"] = std::move(h);
    }
    return j;
}

std::uint64_t seed_of(const nlohmann::json& j, const std::filesystem::path& file) {
    try {
        if (j.is_number_unsigned()) return j.get<std::uint64_t>();
        return std::stoull(j.is_string() ? j.get<std::string>() : std::string("0"));
    } catch (const std::exception&) {
        throw WorldError(file.string() + " is damaged (its seed)");
    }
}

WorldInfo read_info(const std::filesystem::path& file, const std::string& game) {
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    const nlohmann::json j = nlohmann::json::parse(text.str(), nullptr, false);
    if (!j.is_object() || !j.contains("id") || !j.at("id").is_string())
        throw WorldError(file.string() + " is damaged");
    WorldInfo i;
    i.id = j.at("id").get<std::string>();
    const auto text_of = [&](const char* key, const std::string& otherwise) {
        const auto it = j.find(key);
        return it != j.end() && it->is_string() ? it->get<std::string>() : otherwise;
    };
    i.name = text_of("name", i.name);
    i.description = text_of("description", "");
    i.seed = seed_of(j.value("seed", nlohmann::json("0")), file);
    i.game = text_of("game", game);
    i.created = text_of("created", "");
    i.played = text_of("played", "");
    i.difficulty = text_of("difficulty", "");
    i.character = text_of("character", "");
    if (const auto h = j.find("home"); h != j.end() && h->is_object()) {
        WorldHome home;
        home.seed = seed_of(h->value("seed", nlohmann::json(std::to_string(i.seed))), file);
        if (const auto s = h->find("shape"); s != h->end() && s->is_string())
            home.shape = s->get<std::string>();
        if (const auto s = h->find("size");
            s != h->end() && s->is_number() && s->get<double>() > 0.0)
            home.size = s->get<double>();
        i.home = home;
    }
    return i;
}

// Writes world.json whole, then puts it in place, so a crash never leaves half of one.
void write_info(const std::filesystem::path& folder, const WorldInfo& info) {
    const std::filesystem::path file = folder / "world.json";
    const std::filesystem::path part = folder / "world.json.part";
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out << info_json(info).dump(2) << '\n';
        if (!out) throw WorldError("can't write " + file.string());
    }
    std::error_code ec;
    std::filesystem::rename(part, file, ec);
    if (ec) throw WorldError("can't write " + file.string());
}

}  // namespace

WorldSave WorldSave::open(const std::filesystem::path& folder, const std::string& game,
                          int format) {
    WorldSave w;
    w.folder_ = folder;
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    const std::filesystem::path file = folder / "world.json";
    if (std::filesystem::exists(file)) {
        w.info_ = read_info(file, game);
    } else {
        std::random_device rd;
        w.info_.id = new_id();
        w.info_.seed = (std::uint64_t(rd()) << 32) ^ rd();
        w.info_.game = game;
        w.info_.created = now_utc();
        write_info(folder, w.info_);
    }
    std::error_code exists_ec;
    const bool fresh = !std::filesystem::exists(folder / "world.db", exists_ec);
    Db db(folder / "world.db");
    db.exec(kWorldSchema);
    // A world from before version 3: its place gains the scene (none: the starting one).
    bool has_scene = false;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db.db, "SELECT name FROM pragma_table_info('place')", -1, &st,
                           nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW)
            if (std::string(reinterpret_cast<const char*>(sqlite3_column_text(st, 0))) == "scene")
                has_scene = true;
        sqlite3_finalize(st);
    }
    if (!has_scene) db.exec("ALTER TABLE place ADD COLUMN scene TEXT");
    // The save format of what's in it (a world from before slots is the first format).
    // (and a world made now in the game's)
    const std::string first = "INSERT OR IGNORE INTO meta (name, value) VALUES ('save_format', '" +
                              std::to_string(fresh ? format : 1) + "')";
    db.exec(first.c_str());
    return w;
}

WorldSave WorldSave::create(const std::filesystem::path& worlds, const std::string& game,
                            WorldInfo wanted, int format) {
    std::random_device rd;
    wanted.id = new_id();
    wanted.game = game;
    wanted.created = now_utc();
    wanted.played.clear();
    wanted.character.clear();
    wanted.seed = wanted.home ? wanted.home->seed : (std::uint64_t(rd()) << 32) ^ rd();
    if (wanted.name.empty()) wanted.name = "World";
    const std::filesystem::path folder = worlds / wanted.id;
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) throw WorldError("can't make " + folder.string());
    write_info(folder, wanted);
    return open(folder, game, format);
}

std::vector<WorldEntry> WorldSave::list(const std::filesystem::path& worlds) {
    std::vector<WorldEntry> out;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(worlds, ec)) {
        std::error_code e2;
        if (!entry.is_directory(e2)) continue;
        const std::filesystem::path file = entry.path() / "world.json";
        if (!std::filesystem::is_regular_file(file, e2)) continue;
        try {
            out.push_back({read_info(file, ""), entry.path()});
        } catch (const WorldError&) {  // (a damaged one isn't offered)
        }
    }
    // The last played first (then the newest; ISO times sort as text), then by name.
    std::sort(out.begin(), out.end(), [](const WorldEntry& a, const WorldEntry& b) {
        const std::string& pa = a.info.played.empty() ? a.info.created : a.info.played;
        const std::string& pb = b.info.played.empty() ? b.info.created : b.info.played;
        if (pa != pb) return pa > pb;
        return a.info.name < b.info.name;
    });
    return out;
}

void WorldSave::remove(const std::filesystem::path& folder) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(folder / "world.json", ec))
        throw WorldError(folder.string() + " isn't a world");
    std::filesystem::remove_all(folder, ec);
    if (ec) throw WorldError("can't delete " + folder.string() + ": " + ec.message());
}

void WorldSave::rename(const std::string& name, const std::string& description) {
    WorldInfo next = info_;
    next.name = name.empty() ? info_.name : name;
    next.description = description;
    write_info(folder_, next);
    info_ = std::move(next);
}

void WorldSave::mark_played() {
    WorldInfo next = info_;
    next.played = now_utc();
    write_info(folder_, next);
    info_ = std::move(next);
}

void WorldSave::set_character(const std::string& id) {
    if (info_.character == id) return;
    WorldInfo next = info_;
    next.character = id;
    write_info(folder_, next);
    info_ = std::move(next);
}

int WorldSave::save_format() const {
    Db db(folder_ / "world.db");
    sqlite3_stmt* st = nullptr;
    int format = 1;  // (from before slots)
    if (sqlite3_prepare_v2(db.db, "SELECT value FROM meta WHERE name = 'save_format'", -1, &st,
                           nullptr) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW)
            format = std::atoi(reinterpret_cast<const char*>(sqlite3_column_text(st, 0)));
        sqlite3_finalize(st);
    }
    return format;
}

std::optional<WorldClock> WorldSave::clock() const {
    Db db(folder_ / "world.db");
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db.db, "SELECT game_time, scale FROM clock WHERE id = 1", -1, &st,
                           nullptr) != SQLITE_OK)
        throw WorldError("world.db has no clock");
    std::optional<WorldClock> out;
    if (sqlite3_step(st) == SQLITE_ROW)
        out = WorldClock{sqlite3_column_int64(st, 0), sqlite3_column_double(st, 1)};
    sqlite3_finalize(st);
    return out;
}

void WorldSave::save_clock(const WorldClock& clock) const {
    Db db(folder_ / "world.db");
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db.db,
                           "INSERT INTO clock (id, game_time, scale) VALUES (1, ?, ?) "
                           "ON CONFLICT(id) DO UPDATE SET game_time = excluded.game_time, "
                           "scale = excluded.scale",
                           -1, &st, nullptr) != SQLITE_OK)
        throw WorldError("world.db has no clock");
    sqlite3_bind_int64(st, 1, clock.game_time);
    sqlite3_bind_double(st, 2, clock.scale);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) throw WorldError("can't save the clock in world.db");
}

std::optional<WorldPlace> WorldSave::place() const {
    Db db(folder_ / "world.db");
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db.db, "SELECT x, y, z, rx, ry, rz, scene FROM place WHERE id = 1", -1,
                           &st, nullptr) != SQLITE_OK)
        throw WorldError("world.db has no place");
    std::optional<WorldPlace> out;
    if (sqlite3_step(st) == SQLITE_ROW) {
        out = WorldPlace{};
        for (int i = 0; i < 3; ++i) {
            out->position[i] = sqlite3_column_double(st, i);
            out->rotation[i] = float(sqlite3_column_double(st, 3 + i));
        }
        if (const auto* scene = sqlite3_column_text(st, 6))
            out->scene = reinterpret_cast<const char*>(scene);
    }
    sqlite3_finalize(st);
    return out;
}

std::optional<std::string> WorldSave::value(const std::string& name) const {
    const auto all = values(name);
    const auto it = all.find(name);
    return it == all.end() ? std::nullopt : std::optional<std::string>(it->second);
}

std::map<std::string, std::string> WorldSave::values(const std::string& prefix) const {
    Db db(folder_ / "world.db");
    db.exec(kWorldSchema);  // (a world from before version 4)
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db.db, "SELECT name, value FROM state WHERE substr(name, 1, ?) = ?", -1,
                           &st, nullptr) != SQLITE_OK)
        throw WorldError("world.db has no state");
    sqlite3_bind_int(st, 1, int(prefix.size()));
    sqlite3_bind_text(st, 2, prefix.c_str(), -1, SQLITE_TRANSIENT);
    std::map<std::string, std::string> out;
    while (sqlite3_step(st) == SQLITE_ROW) {
        const auto* n = sqlite3_column_text(st, 0);
        const auto* v = sqlite3_column_text(st, 1);
        if (n && v) out[reinterpret_cast<const char*>(n)] = reinterpret_cast<const char*>(v);
    }
    sqlite3_finalize(st);
    return out;
}

void WorldSave::save_values(const std::map<std::string, std::string>& values) const {
    Db db(folder_ / "world.db");
    db.exec(kWorldSchema);
    db.exec("BEGIN");
    for (const auto& [name, value] : values) {
        sqlite3_stmt* st = nullptr;
        const char* sql = value.empty() ? "DELETE FROM state WHERE name = ?"
                                        : "INSERT INTO state (name, value) VALUES (?, ?) "
                                          "ON CONFLICT(name) DO UPDATE SET value = excluded.value";
        if (sqlite3_prepare_v2(db.db, sql, -1, &st, nullptr) != SQLITE_OK) {
            db.exec("ROLLBACK");
            throw WorldError("world.db has no state");
        }
        sqlite3_bind_text(st, 1, name.c_str(), -1, SQLITE_TRANSIENT);
        if (!value.empty()) sqlite3_bind_text(st, 2, value.c_str(), -1, SQLITE_TRANSIENT);
        const int rc = sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc != SQLITE_DONE) {
            db.exec("ROLLBACK");
            throw WorldError("can't save the game's state in world.db");
        }
    }
    db.exec("COMMIT");
}

void WorldSave::save_place(const WorldPlace& place) const {
    Db db(folder_ / "world.db");
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(
            db.db,
            "INSERT INTO place (id, x, y, z, rx, ry, rz, scene) VALUES (1, ?, ?, ?, ?, ?, ?, ?) "
            "ON CONFLICT(id) DO UPDATE SET x = excluded.x, y = excluded.y, z = excluded.z, "
            "rx = excluded.rx, ry = excluded.ry, rz = excluded.rz, scene = excluded.scene",
            -1, &st, nullptr) != SQLITE_OK)
        throw WorldError("world.db has no place");
    for (int i = 0; i < 3; ++i) {
        sqlite3_bind_double(st, 1 + i, place.position[i]);
        sqlite3_bind_double(st, 4 + i, double(place.rotation[i]));
    }
    if (place.scene.empty())
        sqlite3_bind_null(st, 7);
    else
        sqlite3_bind_text(st, 7, place.scene.c_str(), -1, SQLITE_TRANSIENT);
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) throw WorldError("can't save the player's place in world.db");
}

}  // namespace midgard
