// SPDX-License-Identifier: Apache-2.0
#include "midgard/save_migrate.h"

#include <sqlite3.h>

#include <algorithm>

#include <nlohmann/json.hpp>

namespace midgard::save_migrate {

namespace {

bool is_prefix(const std::string& name) {
    return !name.empty() && name.back() == '/';
}

bool matches(const std::string& wanted, const std::string& name) {
    return is_prefix(wanted) ? name.starts_with(wanted) : name == wanted;
}

void run_step(std::map<std::string, std::string>& state, const Step& step, int from,
              const Script& script) {
    if (step.kind == "rename") {
        if (step.name.empty() || step.to.empty() || is_prefix(step.name) != is_prefix(step.to))
            throw MigrationError(
                "a rename needs a name and a new name (both ending in / or "
                "neither)");
        std::vector<std::pair<std::string, std::string>> moved;
        for (const auto& [name, value] : state)
            if (matches(step.name, name))
                moved.emplace_back(
                    is_prefix(step.name) ? step.to + name.substr(step.name.size()) : step.to,
                    value);
        for (auto it = state.begin(); it != state.end();)
            it = matches(step.name, it->first) ? state.erase(it) : std::next(it);
        for (auto& [name, value] : moved) state[name] = std::move(value);
    } else if (step.kind == "default") {
        if (step.name.empty() || is_prefix(step.name))
            throw MigrationError("a default needs the name of one value");
        if (nlohmann::json::parse(step.value, nullptr, false).is_discarded())
            throw MigrationError("the default for '" + step.name + "' isn't JSON");
        state.emplace(step.name, step.value);  // (kept if there is one)
    } else if (step.kind == "drop") {
        if (step.name.empty()) throw MigrationError("a drop needs a name");
        for (auto it = state.begin(); it != state.end();)
            it = matches(step.name, it->first) ? state.erase(it) : std::next(it);
    } else if (step.kind == "script") {
        if (!script) throw MigrationError("the game has no scripts/migrations.py to run");
        script(state, from);
    } else {
        throw MigrationError("no migration step '" + step.kind + "'");
    }
}

}  // namespace

std::vector<int> gaps(int oldest, int format, const std::vector<Migration>& migrations) {
    std::vector<int> out;
    for (int f = std::max(1, oldest); f < format; ++f)
        if (std::none_of(migrations.begin(), migrations.end(),
                         [&](const Migration& m) { return m.from == f; }))
            out.push_back(f);
    return out;
}

void apply(std::map<std::string, std::string>& state, int from, int format,
           const std::vector<Migration>& migrations, const Script& script) {
    for (int f = from; f < format; ++f) {
        const auto it = std::find_if(migrations.begin(), migrations.end(),
                                     [&](const Migration& m) { return m.from == f; });
        if (it == migrations.end())
            throw MigrationError("there is no way to bring a save of format " + std::to_string(f) +
                                 " up to " + std::to_string(f + 1));
        for (size_t i = 0; i < it->steps.size(); ++i) {
            try {
                run_step(state, it->steps[i], f, script);
            } catch (const MigrationError& e) {
                throw MigrationError("format " + std::to_string(f) + " to " +
                                     std::to_string(f + 1) + ", step " + std::to_string(i + 1) +
                                     ": " + e.what());
            } catch (const std::exception& e) {  // (the script)
                throw MigrationError("format " + std::to_string(f) + " to " +
                                     std::to_string(f + 1) + ", step " + std::to_string(i + 1) +
                                     ": " + e.what());
            }
        }
    }
}

void upgrade_database(const std::filesystem::path& world_db, int from, int format,
                      const std::vector<Migration>& migrations, const Script& script) {
    sqlite3* db = nullptr;
    const std::u8string u8 = world_db.u8string();
    if (sqlite3_open(std::string(u8.begin(), u8.end()).c_str(), &db) != SQLITE_OK) {
        sqlite3_close(db);
        throw MigrationError("can't open " + world_db.string());
    }
    const auto fail = [&](const std::string& why) {
        sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
        sqlite3_close(db);
        throw MigrationError(why);
    };
    const auto exec = [&](const char* sql) {
        if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) != SQLITE_OK)
            fail(std::string("world.db: ") + sqlite3_errmsg(db));
    };
    exec("CREATE TABLE IF NOT EXISTS state (name TEXT PRIMARY KEY, value TEXT NOT NULL)");
    exec("CREATE TABLE IF NOT EXISTS meta (name TEXT PRIMARY KEY, value TEXT NOT NULL)");
    std::map<std::string, std::string> before;
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT name, value FROM state", -1, &st, nullptr) != SQLITE_OK)
        fail("world.db has no state");
    while (sqlite3_step(st) == SQLITE_ROW) {
        const auto* n = sqlite3_column_text(st, 0);
        const auto* v = sqlite3_column_text(st, 1);
        if (n && v) before[reinterpret_cast<const char*>(n)] = reinterpret_cast<const char*>(v);
    }
    sqlite3_finalize(st);
    std::map<std::string, std::string> state = before;
    try {
        apply(state, from, format, migrations, script);
    } catch (const MigrationError& e) {
        fail(e.what());
    }
    for (auto it = state.begin(); it != state.end();)  // (a script's empty value: removed)
        it = it->second.empty() ? state.erase(it) : std::next(it);
    exec("BEGIN");
    for (const auto& [name, value] : before)
        if (!state.contains(name)) {
            sqlite3_stmt* del = nullptr;
            sqlite3_prepare_v2(db, "DELETE FROM state WHERE name = ?", -1, &del, nullptr);
            sqlite3_bind_text(del, 1, name.c_str(), -1, SQLITE_TRANSIENT);
            const int rc = sqlite3_step(del);
            sqlite3_finalize(del);
            if (rc != SQLITE_DONE) fail("can't change world.db");
        }
    for (const auto& [name, value] : state) {
        const auto old = before.find(name);
        if (old != before.end() && old->second == value) continue;
        sqlite3_stmt* put = nullptr;
        sqlite3_prepare_v2(db,
                           "INSERT INTO state (name, value) VALUES (?, ?) "
                           "ON CONFLICT(name) DO UPDATE SET value = excluded.value",
                           -1, &put, nullptr);
        sqlite3_bind_text(put, 1, name.c_str(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(put, 2, value.c_str(), -1, SQLITE_TRANSIENT);
        const int rc = sqlite3_step(put);
        sqlite3_finalize(put);
        if (rc != SQLITE_DONE) fail("can't change world.db");
    }
    const std::string set = "INSERT INTO meta (name, value) VALUES ('save_format', '" +
                            std::to_string(format) +
                            "') ON CONFLICT(name) DO UPDATE SET value = excluded.value";
    exec(set.c_str());
    exec("COMMIT");
    sqlite3_close(db);
}

void upgrade_character(CharacterInfo& character, int format,
                       const std::vector<Migration>& migrations, const Script& script) {
    const std::string stats_at = "character/stats/";
    std::map<std::string, std::string> state;
    state["character/look"] = character.look.empty() ? "{}" : character.look;
    const nlohmann::json stats = nlohmann::json::parse(character.stats, nullptr, false);
    if (stats.is_object())
        for (const auto& [id, value] : stats.items()) state[stats_at + id] = value.dump();
    apply(state, character.format, format, migrations, script);
    nlohmann::json look = nlohmann::json::parse(state["character/look"], nullptr, false);
    nlohmann::json out = nlohmann::json::object();
    for (const auto& [name, value] : state) {
        if (!name.starts_with(stats_at) || value.empty()) continue;
        nlohmann::json v = nlohmann::json::parse(value, nullptr, false);
        if (!v.is_discarded()) out[name.substr(stats_at.size())] = std::move(v);
    }
    character.look = look.is_object() ? look.dump() : "{}";
    if (!out.empty() || !character.stats.empty()) character.stats = out.dump();
    character.format = format;
}

}  // namespace midgard::save_migrate
