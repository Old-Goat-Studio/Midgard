// SPDX-License-Identifier: Apache-2.0
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>
#include <thread>

#include <nlohmann/json.hpp>

#include "midgard/character_save.h"
#include "midgard/save_slots.h"
#include "midgard/world_save.h"

namespace fs = std::filesystem;
using namespace midgard;

namespace {

// A world in a fresh folder, with something in it to tell one save from another.
struct SlotWorld {
    fs::path root;
    WorldSave world;
    SlotWorld()
        : root(fs::temp_directory_path() /
               ("midgard_slots_" + std::to_string(std::random_device{}()))),
          world(WorldSave::open(root / "w", "Game")) {}
    ~SlotWorld() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    void set_time(std::int64_t t) { world.save_clock({t, 2.0}); }
    std::int64_t time() const { return world.clock()->game_time; }
};

void pause_a_second() {  // (times are to the second: the order of saves doesn't depend on it)
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
}

}  // namespace

TEST_CASE("save slots: a slot holds the world as it was, whatever came after") {
    SlotWorld w;
    CHECK(w.world.save_format() == save_slots::kFormat);  // (stamped when the world is made)
    w.set_time(1000);
    w.world.save_place({{1.0, 2.0, 3.0}, {0.0f, 90.0f, 0.0f}, "cave"});
    w.world.save_values({{"quest.crow", "{\"step\": 2}"}});
    save_slots::SlotRequest r;
    r.kind = save_slots::Kind::Manual;
    r.name = "Before the cave";
    r.seconds_played = 125.5;
    r.scene = "cave";
    r.game_version = "0.3.0";
    const std::vector<std::uint8_t> picture = {0x89, 'P', 'N', 'G', 1, 2, 3};
    r.thumbnail = picture;
    CharacterInfo who;
    who.id = "0123456789abcdef0123456789abcdef";
    who.name = "Astrid";
    who.look = R"({"character":{"model":"asset:hero.glb"}})";
    who.stats = R"({"health":77})";
    r.character = who;
    const save_slots::Slot slot = save_slots::write(w.world.folder(), r);
    CHECK(slot.info.id == "manual-000001");
    CHECK(slot.info.name == "Before the cave");
    CHECK(slot.info.kind == save_slots::Kind::Manual);
    CHECK(slot.info.scene == "cave");
    CHECK(slot.info.seconds_played == doctest::Approx(125.5));
    CHECK(slot.info.game_version == "0.3.0");
    CHECK(slot.info.character_name == "Astrid");
    CHECK(slot.info.format == save_slots::kFormat);
    CHECK_FALSE(slot.info.saved.empty());
    REQUIRE(slot.info.has_thumbnail);
    std::ifstream pic(save_slots::thumbnail(slot), std::ios::binary);
    const std::vector<char> back((std::istreambuf_iterator<char>(pic)), {});
    CHECK(back.size() == picture.size());
    const auto kept = save_slots::character(slot);
    REQUIRE(kept.has_value());
    CHECK(kept->name == "Astrid");
    CHECK(kept->stats == who.stats);
    CHECK(kept->look == who.look);

    // The world moves on; loading the slot puts it back, and the world as it had become is kept.
    w.set_time(5000);
    w.world.save_place({{9.0, 9.0, 9.0}, {0.0f, 0.0f, 0.0f}, "meadow"});
    w.world.save_values({{"quest.crow", "{\"step\": 5}"}});
    save_slots::SlotRequest now;
    now.scene = "meadow";
    const save_slots::Slot loaded = save_slots::restore(w.world.folder(), slot.info.id, now);
    CHECK(loaded.info.id == slot.info.id);
    CHECK(w.time() == 1000);
    CHECK(w.world.place()->scene == "cave");
    CHECK(w.world.place()->position.x == doctest::Approx(1.0));
    CHECK(w.world.value("quest.crow").value() == "{\"step\": 2}");
    const auto before = save_slots::find(w.world.folder(), "before-load");
    REQUIRE(before.has_value());
    CHECK(before->info.kind == save_slots::Kind::BeforeLoad);
    CHECK(before->info.scene == "meadow");
    // ...and loading that one undoes the load (and keeps the first before-load as it was).
    save_slots::restore(w.world.folder(), "before-load");
    CHECK(w.time() == 5000);
    CHECK(w.world.value("quest.crow").value() == "{\"step\": 5}");
    CHECK(save_slots::find(w.world.folder(), "before-load")->info.scene == "meadow");
}

TEST_CASE("save slots: autosaves keep the newest few, quicksave replaces itself") {
    SlotWorld w;
    for (int i = 1; i <= 5; ++i) {
        w.set_time(i * 100);
        save_slots::SlotRequest r;
        r.kind = save_slots::Kind::Auto;
        r.keep_autosaves = 3;
        save_slots::write(w.world.folder(), r);
    }
    auto all = save_slots::list(w.world.folder());
    REQUIRE(all.size() == 3);
    CHECK(all[0].info.id == "auto-000005");  // newest first (the same second: by order made)
    CHECK(all[2].info.id == "auto-000003");
    CHECK(all[0].info.name == "Autosave");
    // The newest holds the newest state.
    w.set_time(0);
    save_slots::restore(w.world.folder(), "auto-000005");
    CHECK(w.time() == 500);
    save_slots::restore(w.world.folder(), "auto-000003");
    CHECK(w.time() == 300);
    // One quicksave, written over.
    w.set_time(11);
    save_slots::SlotRequest q;
    q.kind = save_slots::Kind::Quick;
    save_slots::write(w.world.folder(), q);
    w.set_time(22);
    q.thumbnail = {1, 2, 3};
    save_slots::write(w.world.folder(), q);
    int quick = 0;
    for (const auto& s : save_slots::list(w.world.folder()))
        if (s.info.kind == save_slots::Kind::Quick) ++quick;
    CHECK(quick == 1);
    CHECK(save_slots::find(w.world.folder(), "quick")->info.has_thumbnail);
    save_slots::restore(w.world.folder(), "quick");
    CHECK(w.time() == 22);
}

TEST_CASE("save slots: manual slots are named, written over by id, listed newest first, deleted") {
    SlotWorld w;
    save_slots::SlotRequest a;
    a.name = "First";
    const auto one = save_slots::write(w.world.folder(), a);
    pause_a_second();
    save_slots::SlotRequest b;  // (no name: "Save <n>")
    w.set_time(7);
    const auto two = save_slots::write(w.world.folder(), b);
    CHECK(two.info.name == "Save 2");
    auto all = save_slots::list(w.world.folder());
    REQUIRE(all.size() == 2);
    CHECK(all[0].info.id == two.info.id);  // the newer first
    // Written over by id: the same slot, a new state and name.
    w.set_time(8);
    save_slots::SlotRequest over;
    over.replace = one.info.id;
    over.name = "First, again";
    const auto again = save_slots::write(w.world.folder(), over);
    CHECK(again.info.id == one.info.id);
    CHECK(save_slots::list(w.world.folder()).size() == 2);
    CHECK(save_slots::find(w.world.folder(), one.info.id)->info.name == "First, again");
    // Only a manual slot that is there can be written over.
    over.replace = "quick";
    CHECK_THROWS_AS(save_slots::write(w.world.folder(), over), SlotError);
    over.replace = "../x";
    CHECK_THROWS_AS(save_slots::write(w.world.folder(), over), SlotError);
    // Deleted.
    save_slots::remove(w.world.folder(), two.info.id);
    CHECK_FALSE(save_slots::find(w.world.folder(), two.info.id).has_value());
    CHECK(save_slots::list(w.world.folder()).size() == 1);
    CHECK_THROWS_AS(save_slots::remove(w.world.folder(), two.info.id), SlotError);
    CHECK_THROWS_AS(save_slots::remove(w.world.folder(), "../w"), SlotError);
    // Slots go with the world.
    WorldSave::remove(w.world.folder());
    CHECK_FALSE(fs::exists(w.world.folder()));
}

TEST_CASE("save slots: a damaged slot is left out and said; a half-made one is cleaned up") {
    SlotWorld w;
    const auto good = save_slots::write(w.world.folder(), {});
    const auto bad = save_slots::write(w.world.folder(), {});
    const fs::path slots = w.world.folder() / "slots";
    std::ofstream(slots / bad.info.id / "save.json") << "{not json";
    fs::create_directories(slots / "manual-000009");  // (no save.json at all)
    fs::create_directories(slots / "manual-000010");
    std::ofstream(slots / "manual-000010" / "save.json")
        << R"({"kind": "manual"})";  // (no world.db)
    std::vector<std::string> problems;
    const auto all = save_slots::list(w.world.folder(), &problems);
    REQUIRE(all.size() == 1);
    CHECK(all[0].info.id == good.info.id);
    CHECK(problems.size() == 3);
    CHECK_FALSE(save_slots::find(w.world.folder(), bad.info.id).has_value());
    CHECK_THROWS_AS(save_slots::restore(w.world.folder(), bad.info.id), SlotError);
    // A crash left a half-made slot, and a slot moved aside whose replacement never came.
    fs::create_directories(slots / "manual-000020.part");
    std::ofstream(slots / "manual-000020.part" / "world.db") << "half";
    fs::rename(slots / good.info.id, slots / (good.info.id + ".old"));
    save_slots::SlotRequest r;
    r.kind = save_slots::Kind::Quick;
    save_slots::write(w.world.folder(), r);  // (tidies first)
    CHECK_FALSE(fs::exists(slots / "manual-000020.part"));
    CHECK_FALSE(fs::exists(slots / (good.info.id + ".old")));
    CHECK(save_slots::find(w.world.folder(), good.info.id).has_value());  // (it came back)
    // A write with nothing to copy says so, and leaves nothing behind.
    CHECK_THROWS_AS(save_slots::write(w.root / "nowhere", {}), SlotError);
}

TEST_CASE("save slots: a slot from a newer game is refused and the world is left as it is") {
    SlotWorld w;
    w.set_time(40);
    const auto slot = save_slots::write(w.world.folder(), {});
    const fs::path file = w.world.folder() / "slots" / slot.info.id / "save.json";
    nlohmann::json j;
    {
        std::ifstream in(file);
        in >> j;
    }
    j["format"] = save_slots::kFormat + 1;
    std::ofstream(file) << j.dump();
    w.set_time(99);
    CHECK_THROWS_AS(save_slots::restore(w.world.folder(), slot.info.id), SlotError);
    CHECK(w.time() == 99);
    CHECK_FALSE(save_slots::find(w.world.folder(), "before-load").has_value());  // (nothing made)
}
