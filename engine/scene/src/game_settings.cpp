// SPDX-License-Identifier: Apache-2.0
#include "midgard/game_settings.h"

#include <algorithm>
#include <cctype>
#include <memory>

#include <sqlite3.h>
#include <nlohmann/json.hpp>

#include "midgard/manifest.h"
#include "midgard/pak.h"

namespace midgard {

GameSettings game_settings_from_json(const std::string& text) {
    GameSettings s;
    const nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object()) return s;
    const auto picture = [&](const char* key, std::string& out) {
        if (j.contains(key) && j[key].is_string() && j[key].get<std::string>().starts_with("ui:"))
            out = j[key].get<std::string>();
    };
    picture("crosshair", s.crosshair);
    picture("pointer", s.pointer);
    if (j.contains("crosshair_views") && j["crosshair_views"].is_string()) {
        const std::string v = j["crosshair_views"].get<std::string>();
        if (v == "first" || v == "all" || v == "none") s.crosshair_views = v;
    }
    if (j.contains("crosshair_size") && j["crosshair_size"].is_number())
        s.crosshair_size = std::clamp(j["crosshair_size"].get<double>(), 4.0, 256.0);
    if (j.contains("menu_music") && j["menu_music"].is_string())
        s.menu_music = j["menu_music"].get<std::string>();
    if (j.contains("saves") && j["saves"].is_object()) {
        const nlohmann::json& v = j["saves"];
        const auto flag = [&](const char* key, bool& out) {
            if (v.contains(key) && v[key].is_boolean()) out = v[key].get<bool>();
        };
        const auto count = [&](const char* key, int lo, int hi, int& out) {
            if (v.contains(key) && v[key].is_number())
                out = int(std::clamp(v[key].get<double>(), double(lo), double(hi)));
        };
        flag("autosave_room_change", s.saves.autosave_room_change);
        flag("autosave_quit", s.saves.autosave_quit);
        flag("quicksave", s.saves.quicksave);
        flag("thumbnails", s.saves.thumbnails);
        count("autosave_minutes", 0, 120, s.saves.autosave_minutes);
        count("keep_autosaves", 1, 20, s.saves.keep_autosaves);
        count("manual_slots", 0, 100, s.saves.manual_slots);
        count("format", 1, 1000, s.saves.format);
        count("oldest", 1, 1000, s.saves.oldest);
        s.saves.oldest = std::min(s.saves.oldest, s.saves.format);
        if (v.contains("migrations") && v["migrations"].is_array())
            for (const nlohmann::json& m : v["migrations"]) {
                if (!m.is_object() || !m.contains("from") || !m["from"].is_number_integer())
                    continue;
                save_migrate::Migration migration;
                migration.from = m["from"].get<int>();
                if (m.contains("steps") && m["steps"].is_array())
                    for (const nlohmann::json& st : m["steps"]) {
                        if (!st.is_object()) continue;
                        const auto text = [&](const char* key) {
                            return st.contains(key) && st[key].is_string()
                                       ? st[key].get<std::string>()
                                       : std::string();
                        };
                        save_migrate::Step step;
                        step.kind = text("do");
                        step.name = text("name");
                        step.to = text("to");
                        if (st.contains("value")) step.value = st["value"].dump();
                        migration.steps.push_back(std::move(step));
                    }
                s.saves.migrations.push_back(std::move(migration));
            }
    }
    if (j.contains("fonts") && j["fonts"].is_object()) {
        const auto font = [&](const char* key, std::string& out) {
            if (j["fonts"].contains(key) && j["fonts"][key].is_string() &&
                is_font_name(j["fonts"][key].get<std::string>()))
                out = j["fonts"][key].get<std::string>();
        };
        font("captions", s.fonts.captions);
        font("text", s.fonts.text);
        font("entries", s.fonts.entries);
        font("values", s.fonts.values);
    }
    if (j.contains("touch")) s.touch = touch_layout_from_json(j["touch"]);
    if (j.contains("window") && j["window"].is_string() &&
        (j["window"] == "windowed" || j["window"] == "fullscreen"))
        s.window = j["window"].get<std::string>();
    if (j.contains("hud_groups") && j["hud_groups"].is_array() && !j["hud_groups"].empty()) {
        std::vector<HudGroup> groups;
        for (const nlohmann::json& g : j["hud_groups"]) {
            if (!g.is_object() || !g.contains("id") || !g["id"].is_string()) continue;
            HudGroup h;
            h.id = g["id"].get<std::string>();
            h.name = g.value("name", h.id);
            const std::string anchor = g.value("anchor", std::string("top_left"));
            const auto& known = screen_anchors();
            if (anchor != "fill" && std::find(known.begin(), known.end(), anchor) != known.end())
                h.anchor = anchor;
            h.panel = g.value("panel", false);
            if (g.contains("background") && g["background"].is_array() &&
                g["background"].size() >= 3) {
                Rgba c{0.0, 0.0, 0.0, 1.0};
                for (size_t i = 0; i < std::min<size_t>(4, g["background"].size()); ++i)
                    if (g["background"][i].is_number())
                        c[i] = std::clamp(g["background"][i].get<double>(), 0.0, 1.0);
                h.background = c;
            }
            groups.push_back(std::move(h));
        }
        if (!groups.empty()) s.hud_groups = std::move(groups);
    }
    if (const auto it = j.find("new_world"); it != j.end() && it->is_object()) {
        const nlohmann::json& n = *it;
        if (n.contains("shapes") && n["shapes"].is_array())
            for (const nlohmann::json& shape : n["shapes"])
                if (shape.is_string()) s.new_world.shapes.push_back(shape.get<std::string>());
        const auto size = [&](const char* key) -> std::optional<double> {
            if (n.contains(key) && n[key].is_number() && n[key].get<double>() > 0.0)
                return n[key].get<double>();
            return std::nullopt;
        };
        s.new_world.size_min = size("size_min");
        s.new_world.size_max = size("size_max");
        if (s.new_world.size_min && s.new_world.size_max &&
            *s.new_world.size_max < *s.new_world.size_min)
            std::swap(s.new_world.size_min, s.new_world.size_max);
        if (n.contains("seed") && n["seed"].is_boolean()) s.new_world.seed = n["seed"].get<bool>();
    }
    if (const auto it = j.find("difficulties"); it != j.end() && it->is_array()) {
        for (const nlohmann::json& d : *it) {
            if (!d.is_object() || !d.contains("id") || !d["id"].is_string()) continue;
            Difficulty level;
            level.id = d["id"].get<std::string>();
            level.name = d.contains("name") && d["name"].is_string() ? d["name"].get<std::string>()
                                                                     : level.id;
            const auto scale = [&](const char* key, double& out) {
                if (d.contains(key) && d[key].is_number())
                    out = std::clamp(d[key].get<double>(), 0.0, 100.0);
            };
            scale("damage_taken", level.damage_taken);
            scale("damage_dealt", level.damage_dealt);
            scale("survival_scale", level.survival_scale);
            if (d.contains("values") && d["values"].is_object())
                for (const auto& [name, value] : d["values"].items())
                    if (value.is_number()) level.values.emplace_back(name, value.get<double>());
            s.difficulties.push_back(std::move(level));
        }
    }
    if (const auto it = j.find("difficulty"); it != j.end() && it->is_string())
        s.difficulty = it->get<std::string>();
    return s;
}

Difficulty GameSettings::difficulty_for(const std::string& id) const {
    for (const std::string& wanted : {id, difficulty})
        for (const Difficulty& d : difficulties)
            if (!wanted.empty() && d.id == wanted) return d;
    return difficulties.empty() ? Difficulty{} : difficulties.front();
}

const std::vector<HudGroup>& default_hud_groups() {
    static const std::vector<HudGroup> groups = {
        {"bars", "Bars", "top_left", false, std::nullopt},
        {"numbers", "Numbers", "top_right", false, std::nullopt}};
    return groups;
}

const HudGroup* hud_group_for(const std::vector<HudGroup>& groups, const std::string& group,
                              bool bar) {
    if (groups.empty()) return nullptr;
    for (const std::string& id : {group, std::string(bar ? "bars" : "numbers")})
        for (const HudGroup& g : groups)
            if (!id.empty() && g.id == id) return &g;
    return bar ? &groups.front() : &groups.back();
}

GameSettings load_game_settings(const std::filesystem::path& database) {
    sqlite3* raw = nullptr;
    const std::u8string u8 = database.u8string();
    if (sqlite3_open_v2(std::string(u8.begin(), u8.end()).c_str(), &raw, SQLITE_OPEN_READONLY,
                        nullptr) != SQLITE_OK) {
        sqlite3_close(raw);
        return {};
    }
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db.get(), "SELECT value FROM meta WHERE key = ?", -1, &stmt, nullptr) !=
        SQLITE_OK)
        return {};
    sqlite3_bind_text(stmt, 1, kGameSettingsKey, -1, SQLITE_STATIC);
    GameSettings s;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const auto* t = sqlite3_column_text(stmt, 0);
        if (t) s = game_settings_from_json(reinterpret_cast<const char*>(t));
    }
    sqlite3_finalize(stmt);
    return s;
}

std::vector<std::pair<std::string, std::vector<uint8_t>>> package_fonts(
    const std::vector<ContentEntry>& content, const std::string& folder,
    const std::function<std::vector<uint8_t>(const std::string&)>& read) {
    std::vector<std::pair<std::string, std::vector<uint8_t>>> out;
    for (const ContentEntry& c : content) {
        if (!c.id.starts_with(folder + "/")) continue;
        std::string lower = c.id;
        for (char& ch : lower) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        if (!lower.ends_with(".ttf") && !lower.ends_with(".otf")) continue;
        try {
            out.emplace_back(c.id.substr(c.id.rfind('/') + 1), read(c.id));
        } catch (const std::exception&) {
        }
    }
    return out;
}

std::vector<std::pair<std::string, std::vector<uint8_t>>> read_package_fonts(
    const std::filesystem::path& package_dir, const std::string& folder) {
    try {
        const Manifest m = load_manifest(package_dir / "manifest.json");
        const Pak pak(package_dir / "game.pak");
        return package_fonts(m.content, folder, [&](const std::string& id) {
            for (const ContentEntry& c : m.content)
                if (c.id == id) return pak.read(c.path);
            return std::vector<uint8_t>{};
        });
    } catch (const std::exception&) {
        return {};
    }
}

std::optional<ScreenDef> load_splash_screen(const std::filesystem::path& database) {
    sqlite3* raw = nullptr;
    const std::u8string u8 = database.u8string();
    if (sqlite3_open_v2(std::string(u8.begin(), u8.end()).c_str(), &raw, SQLITE_OPEN_READONLY,
                        nullptr) != SQLITE_OK) {
        sqlite3_close(raw);
        return std::nullopt;
    }
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db(raw, sqlite3_close);
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db.get(), "SELECT id, name, screen FROM screen ORDER BY position, name",
                           -1, &stmt, nullptr) != SQLITE_OK)
        return std::nullopt;  // (a package from before screens)
    std::optional<ScreenDef> found;
    while (!found && sqlite3_step(stmt) == SQLITE_ROW) {
        const auto text = [&](int col) {
            const auto* t = sqlite3_column_text(stmt, col);
            return std::string(t ? reinterpret_cast<const char*>(t) : "");
        };
        try {
            ScreenDef s = screen_from_json(text(0), text(1), text(2));
            if (s.role == "splash") found = std::move(s);
        } catch (const ScreenError&) {  // (the cook refused it: not here)
        }
    }
    sqlite3_finalize(stmt);
    return found;
}

std::shared_ptr<const Design> load_package_design(const std::filesystem::path& package_dir) {
    try {
        const Manifest m = load_manifest(package_dir / "manifest.json");
        for (const ContentEntry& c : m.content) {
            if (!c.id.starts_with("design:") || !c.id.ends_with("/bake.json")) continue;
            const std::vector<uint8_t> bytes = Pak(package_dir / "game.pak").read(c.path);
            return std::make_shared<const Design>(
                design_from_json(std::string(bytes.begin(), bytes.end())));
        }
    } catch (const std::exception&) {  // (a damaged one: the splash keeps its own look)
    }
    return nullptr;
}

std::vector<uint8_t> read_package_content(const std::filesystem::path& package_dir,
                                          const std::string& content) {
    if (content.empty()) return {};
    try {
        const Manifest m = load_manifest(package_dir / "manifest.json");
        for (const ContentEntry& c : m.content)
            if (c.id == content) return Pak(package_dir / "game.pak").read(c.path);
    } catch (const std::exception&) {
    }
    return {};
}

}  // namespace midgard
