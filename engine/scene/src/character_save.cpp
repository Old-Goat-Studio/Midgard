// SPDX-License-Identifier: Apache-2.0
#include "midgard/character_save.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <random>
#include <sstream>

#include <nlohmann/json.hpp>

namespace midgard::character_save {
namespace {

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

// An id is a file name: only hex digits (nothing that could reach outside the folder).
bool good_id(const std::string& id) {
    return !id.empty() && id.size() <= 64 && std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

std::filesystem::path file_of(const std::filesystem::path& folder, const std::string& id) {
    if (!good_id(id)) throw CharacterError("there's no character '" + id + "'");
    return folder / (id + ".json");
}

nlohmann::json object_or_empty(const std::string& text) {
    nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    return j.is_object() ? j : nlohmann::json::object();
}

CharacterInfo read(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw CharacterError("can't read " + file.string());
    std::stringstream text;
    text << in.rdbuf();
    const nlohmann::json j = nlohmann::json::parse(text.str(), nullptr, false);
    if (!j.is_object() || !j.contains("id") || !j.at("id").is_string())
        throw CharacterError(file.string() + " is damaged");
    const auto text_of = [&](const char* key, const std::string& otherwise) {
        const auto it = j.find(key);
        return it != j.end() && it->is_string() ? it->get<std::string>() : otherwise;
    };
    CharacterInfo c;
    c.id = j.at("id").get<std::string>();
    c.name = text_of("name", c.name);
    if (const auto it = j.find("look"); it != j.end() && it->is_object()) c.look = it->dump();
    if (const auto it = j.find("stats"); it != j.end() && !it->is_null()) c.stats = it->dump();
    c.created = text_of("created", "");
    c.played = text_of("played", "");
    if (const auto it = j.find("format"); it != j.end() && it->is_number_integer())
        c.format = std::max(1, it->get<int>());
    return c;
}

}  // namespace

CharacterInfo create(const std::filesystem::path& folder, const std::string& name,
                     const std::string& look, int format) {
    CharacterInfo c;
    c.format = format;
    c.id = new_id();
    if (!name.empty()) c.name = name;
    c.look = object_or_empty(look).dump();
    c.created = now_utc();
    save(folder, c);
    return c;
}

std::vector<CharacterInfo> list(const std::filesystem::path& folder) {
    std::vector<CharacterInfo> out;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        std::error_code e2;
        if (!entry.is_regular_file(e2) || entry.path().extension() != ".json") continue;
        try {
            CharacterInfo c = read(entry.path());
            if (c.id == entry.path().stem().string()) out.push_back(std::move(c));
        } catch (const CharacterError&) {  // (a damaged one isn't offered)
        }
    }
    // The last played first (then the newest; ISO times sort as text), then by name.
    std::sort(out.begin(), out.end(), [](const CharacterInfo& a, const CharacterInfo& b) {
        const std::string& pa = a.played.empty() ? a.created : a.played;
        const std::string& pb = b.played.empty() ? b.created : b.played;
        if (pa != pb) return pa > pb;
        return a.name < b.name;
    });
    return out;
}

CharacterInfo load(const std::filesystem::path& folder, const std::string& id) {
    const std::filesystem::path file = file_of(folder, id);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec))
        throw CharacterError("there's no character '" + id + "'");
    return read(file);
}

void save(const std::filesystem::path& folder, const CharacterInfo& c) {
    const std::filesystem::path file = file_of(folder, c.id);
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    nlohmann::json j = {{"format", c.format},
                        {"id", c.id},
                        {"name", c.name},
                        {"look", object_or_empty(c.look)},
                        {"created", c.created}};
    if (!c.stats.empty()) {
        nlohmann::json s = nlohmann::json::parse(c.stats, nullptr, false);
        if (!s.is_discarded()) j["stats"] = std::move(s);
    }
    if (!c.played.empty()) j["played"] = c.played;
    const std::filesystem::path part = folder / (c.id + ".json.part");
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out << j.dump(2) << '\n';
        if (!out) throw CharacterError("can't write " + file.string());
    }
    std::filesystem::rename(part, file, ec);
    if (ec) throw CharacterError("can't write " + file.string());
}

void mark_played(const std::filesystem::path& folder, CharacterInfo& c) {
    c.played = now_utc();
    save(folder, c);
}

void remove(const std::filesystem::path& folder, const std::string& id) {
    const std::filesystem::path file = file_of(folder, id);
    std::error_code ec;
    if (!std::filesystem::remove(file, ec) || ec)
        throw CharacterError("can't delete character '" + id + "'");
}

std::string dress(const std::string& components, const std::string& look) {
    nlohmann::json c = nlohmann::json::parse(components, nullptr, false);
    if (!c.is_object()) return components;
    nlohmann::json patch = object_or_empty(look);
    patch.erase("transform");  // (where the player stands, and that it is the player, are
    patch.erase("player");     // the game's)
    if (patch.empty()) return components;
    c.merge_patch(patch);
    return c.dump();
}

}  // namespace midgard::character_save
