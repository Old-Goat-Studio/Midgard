// SPDX-License-Identifier: Apache-2.0
#include "midgard/save_slots.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>

#include <sqlite3.h>
#include <nlohmann/json.hpp>

namespace midgard::save_slots {
namespace {

namespace fs = std::filesystem;
using nlohmann::json;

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

std::string path_text(const fs::path& p) {
    const std::u8string u8 = p.u8string();
    return std::string(u8.begin(), u8.end());
}

bool plain_id(const std::string& id) {
    return !id.empty() && id.size() <= 40 && std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return std::islower(c) || std::isdigit(c) || c == '-';
    });
}

// Copies a SQLite database whole and consistently (the backup API), whoever has it open.
void copy_database(const fs::path& from, const fs::path& to) {
    sqlite3* src = nullptr;
    sqlite3* dst = nullptr;
    const auto close = [&] {
        sqlite3_close(src);
        sqlite3_close(dst);
    };
    if (sqlite3_open_v2(path_text(from).c_str(), &src, SQLITE_OPEN_READONLY, nullptr) !=
        SQLITE_OK) {
        close();
        throw SlotError("can't read " + from.string());
    }
    if (sqlite3_open(path_text(to).c_str(), &dst) != SQLITE_OK) {
        close();
        throw SlotError("can't write " + to.string());
    }
    sqlite3_backup* backup = sqlite3_backup_init(dst, "main", src, "main");
    if (!backup) {
        close();
        throw SlotError("can't copy " + from.string());
    }
    const int rc = sqlite3_backup_step(backup, -1);
    sqlite3_backup_finish(backup);
    close();
    if (rc != SQLITE_DONE) throw SlotError("can't copy " + from.string() + " to " + to.string());
}

fs::path slots_folder(const fs::path& world_folder) {
    return world_folder / "slots";
}

std::string text_of(const json& j, const char* key) {
    const auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}

json info_json(const SlotInfo& i) {
    json j = {{"format", i.format},
              {"kind", kind_name(i.kind)},
              {"seq", i.seq},
              {"name", i.name},
              {"saved", i.saved},
              {"seconds_played", i.seconds_played},
              {"scene", i.scene},
              {"game_version", i.game_version},
              {"thumbnail", i.has_thumbnail}};
    if (!i.character_id.empty())
        j["character"] = {{"id", i.character_id}, {"name", i.character_name}};
    return j;
}

std::optional<Kind> kind_from(const std::string& name) {
    for (Kind k : {Kind::Auto, Kind::Quick, Kind::Manual, Kind::BeforeLoad})
        if (name == kind_name(k)) return k;
    return std::nullopt;
}

// A slot from its folder; throws SlotError saying what is wrong with it.
Slot read_slot(const fs::path& folder) {
    const std::string id = path_text(folder.filename());
    std::ifstream in(folder / "save.json", std::ios::binary);
    if (!in) throw SlotError("slot " + id + " has no save.json");
    std::stringstream text;
    text << in.rdbuf();
    const json j = json::parse(text.str(), nullptr, false);
    if (!j.is_object()) throw SlotError("slot " + id + " is damaged (its save.json)");
    const auto kind = kind_from(text_of(j, "kind"));
    if (!kind) throw SlotError("slot " + id + " is damaged (its kind)");
    if (!fs::is_regular_file(folder / "world.db"))
        throw SlotError("slot " + id + " is damaged (no world.db)");
    Slot s;
    s.folder = folder;
    SlotInfo& i = s.info;
    i.id = id;
    i.kind = *kind;
    i.name = text_of(j, "name");
    i.saved = text_of(j, "saved");
    i.seq = j.value("seq", std::uint64_t(0));
    i.seconds_played = j.value("seconds_played", 0.0);
    i.scene = text_of(j, "scene");
    i.game_version = text_of(j, "game_version");
    i.format = j.value("format", 1);
    i.has_thumbnail = j.value("thumbnail", false) && fs::is_regular_file(folder / "thumb.png");
    if (const auto c = j.find("character"); c != j.end() && c->is_object()) {
        i.character_id = text_of(*c, "id");
        i.character_name = text_of(*c, "name");
    }
    return s;
}

// Leftovers of a write that stopped: a half-made slot goes; a slot that was being replaced
// comes back if its replacement never arrived.
void tidy(const fs::path& slots) {
    std::error_code ec;
    if (!fs::is_directory(slots, ec)) return;
    std::vector<fs::path> parts, olds;
    for (const auto& entry : fs::directory_iterator(slots, ec)) {
        const std::string name = path_text(entry.path().filename());
        if (name.ends_with(".part")) parts.push_back(entry.path());
        if (name.ends_with(".old")) olds.push_back(entry.path());
    }
    for (const fs::path& p : parts) fs::remove_all(p, ec);
    for (const fs::path& old : olds) {
        fs::path home = old;
        home.replace_extension();  // "quick.old" -> "quick"
        if (fs::exists(home, ec))
            fs::remove_all(old, ec);
        else
            fs::rename(old, home, ec);
    }
}

std::string two(std::uint64_t n, int width) {
    char out[24];
    std::snprintf(out, sizeof(out), "%0*llu", width, static_cast<unsigned long long>(n));
    return out;
}

}  // namespace

const char* kind_name(Kind kind) {
    switch (kind) {
        case Kind::Auto:
            return "auto";
        case Kind::Quick:
            return "quick";
        case Kind::Manual:
            return "manual";
        case Kind::BeforeLoad:
            return "before-load";
    }
    return "manual";
}

std::vector<Slot> list(const fs::path& world_folder, std::vector<std::string>* problems) {
    std::vector<Slot> out;
    const fs::path slots = slots_folder(world_folder);
    std::error_code ec;
    if (!fs::is_directory(slots, ec)) return out;
    for (const auto& entry : fs::directory_iterator(slots, ec)) {
        if (!entry.is_directory()) continue;
        const std::string name = path_text(entry.path().filename());
        if (name.ends_with(".part") || name.ends_with(".old")) continue;
        try {
            out.push_back(read_slot(entry.path()));
        } catch (const SlotError& e) {
            if (problems) problems->push_back(e.what());
        }
    }
    std::sort(out.begin(), out.end(), [](const Slot& a, const Slot& b) {
        if (a.info.saved != b.info.saved) return a.info.saved > b.info.saved;
        return a.info.seq > b.info.seq;
    });
    return out;
}

std::optional<Slot> find(const fs::path& world_folder, const std::string& id) {
    if (!plain_id(id)) return std::nullopt;
    const fs::path folder = slots_folder(world_folder) / id;
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return std::nullopt;
    try {
        return read_slot(folder);
    } catch (const SlotError&) {
        return std::nullopt;
    }
}

Slot write(const fs::path& world_folder, const SlotRequest& request) {
    if (!fs::is_regular_file(world_folder / "world.db"))
        throw SlotError("there is no world to save in " + world_folder.string());
    const fs::path slots = slots_folder(world_folder);
    std::error_code ec;
    fs::create_directories(slots, ec);
    if (ec) throw SlotError("can't make " + slots.string());
    tidy(slots);
    const std::vector<Slot> existing = list(world_folder);
    std::uint64_t seq = 0;
    for (const Slot& s : existing) seq = std::max(seq, s.info.seq);
    ++seq;

    SlotInfo info;
    info.kind = request.kind;
    info.seq = seq;
    switch (request.kind) {
        case Kind::Auto:
            info.id = "auto-" + two(seq, 6);
            info.name = request.name.empty() ? "Autosave" : request.name;
            break;
        case Kind::Quick:
            info.id = "quick";
            info.name = request.name.empty() ? "Quicksave" : request.name;
            break;
        case Kind::BeforeLoad:
            info.id = "before-load";
            info.name = request.name.empty() ? "Before loading" : request.name;
            break;
        case Kind::Manual: {
            if (!request.replace.empty()) {
                const auto old = find(world_folder, request.replace);
                if (!old || old->info.kind != Kind::Manual)
                    throw SlotError("there is no manual slot '" + request.replace + "'");
                info.id = old->info.id;
            } else {
                info.id = "manual-" + two(seq, 6);
            }
            info.name = request.name.empty() ? "Save " + std::to_string(seq) : request.name;
            break;
        }
    }
    info.saved = now_utc();
    info.seconds_played = std::max(0.0, request.seconds_played);
    info.scene = request.scene;
    info.game_version = request.game_version;
    info.format = request.format;
    if (request.character) {
        info.character_id = request.character->id;
        info.character_name = request.character->name;
    }
    info.has_thumbnail = !request.thumbnail.empty();

    const fs::path place = slots / info.id;
    const fs::path part = slots / (info.id + ".part");
    const fs::path old = slots / (info.id + ".old");
    fs::remove_all(part, ec);
    fs::create_directories(part, ec);
    if (ec) throw SlotError("can't make " + part.string());
    try {
        copy_database(world_folder / "world.db", part / "world.db");
        if (request.character) {
            try {
                character_save::save(part / "character", *request.character);
            } catch (const CharacterError& e) {
                throw SlotError(e.what());
            }
        }
        if (info.has_thumbnail) {
            std::ofstream out(part / "thumb.png", std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(request.thumbnail.data()),
                      std::streamsize(request.thumbnail.size()));
            if (!out) throw SlotError("can't write the slot's picture");
        }
        std::ofstream out(part / "save.json", std::ios::binary | std::ios::trunc);
        out << info_json(info).dump(2) << '\n';
        out.close();
        if (!out) throw SlotError("can't write the slot's save.json");
    } catch (...) {
        fs::remove_all(part, ec);
        throw;
    }
    // Put it in place: the slot it replaces waits aside until the new one is there.
    const bool replacing = fs::exists(place, ec);
    if (replacing) {
        fs::remove_all(old, ec);
        fs::rename(place, old, ec);
        if (ec) {
            fs::remove_all(part, ec);
            throw SlotError("can't replace slot " + info.id);
        }
    }
    fs::rename(part, place, ec);
    if (ec) {
        if (replacing) fs::rename(old, place, ec);
        fs::remove_all(part, ec);
        throw SlotError("can't put slot " + info.id + " in place");
    }
    if (replacing) fs::remove_all(old, ec);

    if (request.kind == Kind::Auto) {  // the oldest beyond the number kept go
        std::vector<Slot> autos;
        for (Slot& s : list(world_folder))
            if (s.info.kind == Kind::Auto) autos.push_back(std::move(s));
        const size_t keep = size_t(std::max(1, request.keep_autosaves));
        for (size_t i = keep; i < autos.size(); ++i) fs::remove_all(autos[i].folder, ec);
    }
    return read_slot(place);
}

void remove(const fs::path& world_folder, const std::string& id) {
    const auto slot =
        plain_id(id) ? std::optional<fs::path>(slots_folder(world_folder) / id) : std::nullopt;
    std::error_code ec;
    if (!slot || !fs::is_directory(*slot, ec)) throw SlotError("there is no slot '" + id + "'");
    fs::remove_all(*slot, ec);
    if (ec) throw SlotError("can't delete slot " + id);
}

Slot restore(const fs::path& world_folder, const std::string& id,
             const std::optional<SlotRequest>& current, int game_format,
             const std::function<void(const fs::path&, int)>& upgrade) {
    const auto slot = find(world_folder, id);
    if (!slot) throw SlotError("slot '" + id + "' is missing or damaged");
    if (slot->info.format > game_format)
        throw SlotError("slot '" + slot->info.name +
                        "' was saved by a newer version of the game, and can't be loaded");
    if (slot->info.kind != Kind::BeforeLoad) {
        SlotRequest before = current.value_or(SlotRequest{});
        before.kind = Kind::BeforeLoad;
        before.replace.clear();
        write(world_folder, before);
    }
    if (upgrade && slot->info.format < game_format) {
        // A copy of the slot as it was, kept once; then the state is brought forward on a copy
        // of its own, and only a whole one goes into the world.
        std::error_code ec;
        const fs::path keep = slot->folder / ("before-" + std::to_string(slot->info.format));
        if (!fs::exists(keep, ec)) {
            const fs::path part = slot->folder / (keep.filename().string() + ".part");
            fs::remove_all(part, ec);
            fs::create_directories(part, ec);
            copy_database(slot->folder / "world.db", part / "world.db");
            fs::copy_file(slot->folder / "save.json", part / "save.json", ec);
            fs::rename(part, keep, ec);
            if (ec) throw SlotError("can't keep a copy of slot " + id + " before changing it");
        }
        const fs::path upgrading = world_folder / "world.db.upgrading";
        copy_database(slot->folder / "world.db", upgrading);
        try {
            upgrade(upgrading, slot->info.format);
            copy_database(upgrading, world_folder / "world.db");
        } catch (...) {
            fs::remove(upgrading, ec);
            throw;
        }
        fs::remove(upgrading, ec);
        return *slot;
    }
    copy_database(slot->folder / "world.db", world_folder / "world.db");
    return *slot;
}

std::optional<CharacterInfo> character(const Slot& slot) {
    if (slot.info.character_id.empty()) return std::nullopt;
    try {
        return character_save::load(slot.folder / "character", slot.info.character_id);
    } catch (const CharacterError&) {
        return std::nullopt;
    }
}

fs::path thumbnail(const Slot& slot) {
    return slot.info.has_thumbnail ? slot.folder / "thumb.png" : fs::path();
}

}  // namespace midgard::save_slots
