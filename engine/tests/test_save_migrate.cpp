// SPDX-License-Identifier: Apache-2.0
// Save migrations (milestone 6.3 step 6): the steps, the chain, a world.db changed whole or not
// at all, and a slot of an older format brought forward when it is loaded.
#include <doctest/doctest.h>

#include <filesystem>
#include <random>

#include "midgard/save_migrate.h"
#include "midgard/save_slots.h"
#include "midgard/world_save.h"

namespace fs = std::filesystem;
using namespace midgard;
using save_migrate::Migration;
using save_migrate::Step;

namespace {

std::vector<Migration> chain() {
    return {Migration{1,
                      {Step{"rename", "gold", "coins", ""}, Step{"default", "luck", "", "3"},
                       Step{"drop", "debug/", "", ""}}},
            Migration{2, {Step{"rename", "rooms/", "scenes/", ""}}}};
}

struct Folder {
    fs::path root =
        fs::temp_directory_path() / ("midgard_migrate_" + std::to_string(std::random_device{}()));
    ~Folder() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

}  // namespace

TEST_CASE("save migrations: renaming, defaults and dropping, a step at a time") {
    std::map<std::string, std::string> state = {{"gold", "12"},   {"debug/a", "1"},
                                                {"debug/b", "2"}, {"rooms/cave", "{}"},
                                                {"luck", "9"},    {"keep", "true"}};
    save_migrate::apply(state, 1, 3, chain(), {});
    CHECK(state.count("gold") == 0);
    CHECK(state.at("coins") == "12");
    CHECK(state.at("luck") == "9");  // (a default never replaces a value)
    CHECK(state.count("debug/a") == 0);
    CHECK(state.count("debug/b") == 0);
    CHECK(state.at("scenes/cave") == "{}");  // (a name ending in / moves all under it)
    CHECK(state.count("rooms/cave") == 0);
    CHECK(state.at("keep") == "true");
    // Starting at 2, only the second migration runs.
    std::map<std::string, std::string> later = {{"gold", "5"}, {"rooms/a", "1"}};
    save_migrate::apply(later, 2, 3, chain(), {});
    CHECK(later.at("gold") == "5");
    CHECK(later.at("scenes/a") == "1");
    // Already current: nothing.
    std::map<std::string, std::string> now = {{"gold", "5"}};
    save_migrate::apply(now, 3, 3, chain(), {});
    CHECK(now.at("gold") == "5");
}

TEST_CASE("save migrations: gaps in the chain, bad steps and scripts that fail say where") {
    CHECK(save_migrate::gaps(1, 3, chain()).empty());
    CHECK(save_migrate::gaps(1, 4, chain()) == std::vector<int>{3});
    CHECK(save_migrate::gaps(2, 2, {}).empty());
    CHECK(save_migrate::gaps(1, 3, {chain()[1]}) == std::vector<int>{1});
    std::map<std::string, std::string> state = {{"a", "1"}};
    CHECK_THROWS_AS(save_migrate::apply(state, 1, 4, chain(), {}), save_migrate::MigrationError);
    const std::vector<Migration> bad = {Migration{1, {Step{"default", "x", "", "{not json"}}}};
    try {
        save_migrate::apply(state, 1, 2, bad, {});
        FAIL("a default that isn't JSON should throw");
    } catch (const save_migrate::MigrationError& e) {
        CHECK(std::string(e.what()).find("format 1 to 2, step 1") != std::string::npos);
    }
    const std::vector<Migration> scripted = {
        Migration{1, {Step{"script", "", "", ""}, Step{"drop", "a", "", ""}}}};
    CHECK_THROWS_AS(save_migrate::apply(state, 1, 2, scripted, {}),  // (no script to run)
                    save_migrate::MigrationError);
    save_migrate::apply(state, 1, 2, scripted, [](std::map<std::string, std::string>& s, int from) {
        CHECK(from == 1);
        s["b"] = "2";
    });
    CHECK(state.count("a") == 0);
    CHECK(state.at("b") == "2");
    CHECK_THROWS_AS(save_migrate::apply(state, 1, 2, scripted,
                                        [](std::map<std::string, std::string>&, int) {
                                            throw std::runtime_error("boom");
                                        }),
                    save_migrate::MigrationError);
}

TEST_CASE("save migrations: a world.db is changed whole, or not at all") {
    Folder f;
    WorldSave w = WorldSave::open(f.root / "w", "Game");
    w.save_values({{"gold", "12"}, {"debug/a", "1"}, {"rooms/cave", "{}"}});
    save_migrate::upgrade_database(w.folder() / "world.db", 1, 3, chain(), {});
    CHECK(w.save_format() == 3);
    CHECK(w.value("coins") == std::optional<std::string>("12"));
    CHECK_FALSE(w.value("gold").has_value());
    CHECK_FALSE(w.value("debug/a").has_value());
    CHECK(w.value("luck") == std::optional<std::string>("3"));
    CHECK(w.value("scenes/cave").has_value());
    // A failing script leaves it as it was.
    const std::vector<Migration> failing = {
        Migration{3, {Step{"rename", "coins", "money", ""}, Step{"script", "", "", ""}}}};
    CHECK_THROWS_AS(save_migrate::upgrade_database(w.folder() / "world.db", 3, 4, failing,
                                                   [](std::map<std::string, std::string>&, int) {
                                                       throw std::runtime_error("no");
                                                   }),
                    save_migrate::MigrationError);
    CHECK(w.save_format() == 3);
    CHECK(w.value("coins").has_value());
    CHECK_FALSE(w.value("money").has_value());
}

TEST_CASE("save migrations: a world made now is in the game's format; an old one keeps its own") {
    Folder f;
    const WorldSave fresh = WorldSave::open(f.root / "new", "Game", 5);
    CHECK(fresh.save_format() == 5);
    CHECK(WorldSave::open(f.root / "new", "Game", 9).save_format() == 5);  // (not changed)
}

TEST_CASE("save migrations: loading an older slot keeps a copy, and a newer one is left alone") {
    Folder f;
    WorldSave w = WorldSave::open(f.root / "w", "Game");  // (format 1)
    w.save_values({{"gold", "12"}});
    save_slots::SlotRequest r;
    r.kind = save_slots::Kind::Manual;
    r.name = "Old";
    const save_slots::Slot old = save_slots::write(w.folder(), r);
    CHECK(old.info.format == 1);
    // The game moved on to format 3: the world is in it.
    save_migrate::upgrade_database(w.folder() / "world.db", 1, 3, chain(), {});
    w.save_values({{"coins", "99"}});
    int upgraded_from = 0;
    const auto up = [&](const fs::path& db, int from) {
        upgraded_from = from;
        save_migrate::upgrade_database(db, from, 3, chain(), {});
    };
    save_slots::restore(w.folder(), old.info.id, std::nullopt, 3, up);
    CHECK(upgraded_from == 1);
    CHECK(w.save_format() == 3);
    CHECK(w.value("coins") == std::optional<std::string>("12"));  // (the slot's, migrated)
    CHECK_FALSE(w.value("gold").has_value());
    // The slot as it was is kept in its own folder, and still reads as format 1.
    CHECK(fs::is_regular_file(old.folder / "before-1" / "world.db"));
    CHECK(fs::is_regular_file(old.folder / "before-1" / "save.json"));
    CHECK(save_slots::find(w.folder(), old.info.id)->info.format == 1);
    CHECK(fs::exists(w.folder() / "slots" / "before-load"));
    CHECK_FALSE(fs::exists(w.folder() / "world.db.upgrading"));
    // An upgrade that fails leaves the world as it was.
    w.save_values({{"coins", "5"}});
    CHECK_THROWS_AS(
        save_slots::restore(w.folder(), old.info.id, std::nullopt, 3,
                            [](const fs::path&, int) { throw save_migrate::MigrationError("no"); }),
        save_migrate::MigrationError);
    CHECK(w.value("coins") == std::optional<std::string>("5"));
    CHECK_FALSE(fs::exists(w.folder() / "world.db.upgrading"));
    // A slot from a newer game is refused, and not changed.
    save_slots::SlotRequest newer;
    newer.kind = save_slots::Kind::Manual;
    newer.name = "New";
    newer.format = 4;
    const save_slots::Slot future = save_slots::write(w.folder(), newer);
    CHECK_THROWS_AS(save_slots::restore(w.folder(), future.info.id, std::nullopt, 3, up),
                    SlotError);
    CHECK(w.value("coins") == std::optional<std::string>("5"));
    CHECK(save_slots::find(w.folder(), future.info.id)->info.format == 4);
    CHECK_FALSE(fs::exists(future.folder / "before-4"));
}
