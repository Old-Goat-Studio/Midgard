// SPDX-License-Identifier: Apache-2.0
#include "midgard/game.h"

#include "midgard/font_glyphs.h"
#include "midgard/language_pack.h"
#include "midgard/messages.h"
#include "midgard/scene_nav.h"
#include "midgard/strings.h"
#include "midgard/world_home.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <ctime>
#include <fstream>
#include <iterator>
#include <random>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>

#include <sqlite3.h>

#include "midgard/collider_outlines.h"
#include "midgard/det.h"
#include "midgard/footsteps.h"
#include "midgard/gltf.h"
#include "midgard/model.h"
#include "midgard/survival.h"
#include "midgard/terrain_collision.h"
#include "midgard/ui_design.h"
#include "midgard/world_home.h"
#include "midgard/world_map.h"
#include "midgard/world_surface.h"

namespace midgard {
namespace {
std::string designed_components(const std::filesystem::path& database, const std::string& id);
}  // namespace

Game::Game(const std::filesystem::path& package_dir)
    : package_(open_package(package_dir)),
      scene_(Scene::load(package_dir / package_.manifest.database, package_.manifest.entry_scene)) {
    const auto pak_file = package_dir / "game.pak";
    if (std::filesystem::is_regular_file(pak_file)) pak_ = std::make_unique<Pak>(pak_file);
    // The package's interface design, if it has one (its baked sidecar; the cook checked it).
    if (pak_)
        for (const ContentEntry& c : package_.manifest.content) {
            if (!c.id.starts_with("design:") || !c.id.ends_with("/bake.json")) continue;
            try {
                const std::vector<uint8_t> bytes = pak_->read(c.path);
                design_ = std::make_shared<const Design>(
                    design_from_json(std::string(bytes.begin(), bytes.end())));
            } catch (const std::exception&) {  // (a damaged one: the game keeps its own look)
            }
            break;
        }
    attach_design();
    layers_ = PhysicsLayers::load(package_dir / package_.manifest.database);
    if (scene_.settings.world) home_type_ = scene_.settings.world->world_type;
    note_loaded();
    rebuild_physics();
    rebuild_terrain();
    camera_ = std::make_unique<CameraRig>(scene_);
    camera_->follow(scene_, 0.0f, camera_sweep());
    note_exits_inside();
    package_dir_ = package_dir;
    settings_ = load_game_settings(package_dir / package_.manifest.database);
    attach_design();  // (and the default fonts)
    use_difficulty();
    // The title screen, as the game starts.
    if (const ScreenDef* title = screen_for("title")) hud_.show_screen(title->id);
    // Characters' feet stand on what physics has (the ground, and anything solid).
    characters_.set_ground([this](entt::entity self, const glm::dvec3& from,
                                  const glm::vec3& direction,
                                  double distance) -> std::optional<Characters::GroundHit> {
        if (!physics_) return std::nullopt;
        const auto hit = physics_->world().raycast(from, direction, distance,
                                                   physics::Touching::Solid, physics_->body(self));
        if (!hit) return std::nullopt;
        return Characters::GroundHit{hit->point, hit->normal};
    });

    // The clock, on the standard calendar (validation refused unusable calendars at the cook).
    const std::filesystem::path database = package_dir / package_.manifest.database;
    std::vector<Calendar> calendars;
    try {
        calendars = load_calendars(database);
    } catch (const CalendarError&) {
    }
    const auto standard = std::find_if(calendars.begin(), calendars.end(),
                                       [](const Calendar& c) { return c.standard; });
    if (standard != calendars.end() && standard->problems().empty()) {
        time_.follow(*standard);
    } else {  // a package from before calendars: plain days and months, no seasons
        Calendar plain;
        plain.id = "builtin";
        plain.months.assign(12, {"", 30});
        plain.weekdays.assign(7, "");
        time_.follow(plain);
    }
    time_.set_time(standard_calendar().start_time());
    time_.set_scale(standard_calendar().time_scale());
    update_sun();
    stats_.define(scene_.stats);
    rebuild_weather();  // (on the clock's calendar)
    update_weather();
    weather_pending_.clear();         // (the weather the game starts with isn't a change)
    look_ = look_of(weather_type());  // (as it is, from the start)

    sqlite3* db = nullptr;
    const std::u8string u8 = database.u8string();
    if (sqlite3_open_v2(std::string(u8.begin(), u8.end()).c_str(), &db, SQLITE_OPEN_READONLY,
                        nullptr) == SQLITE_OK) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT key, english, context FROM string", -1, &st, nullptr) ==
            SQLITE_OK) {
            while (sqlite3_step(st) == SQLITE_ROW) {
                const auto* k = sqlite3_column_text(st, 0);
                const auto* e = sqlite3_column_text(st, 1);
                const auto* n = sqlite3_column_text(st, 2);
                if (k && e) {
                    strings_[reinterpret_cast<const char*>(k)] = reinterpret_cast<const char*>(e);
                    if (n && *n)
                        string_notes_[reinterpret_cast<const char*>(k)] =
                            reinterpret_cast<const char*>(n);
                }
            }
        }
        sqlite3_finalize(st);
    }
    sqlite3_close(db);
}

std::string Game::text(const std::string& key) const {
    if (const auto it = language_.find(key); it != language_.end()) return it->second;
    const auto it = strings_.find(key);
    return it != strings_.end() ? it->second : key;
}

bool Game::knows_text(const std::string& key) const {
    return language_.contains(key) || strings_.contains(key) || strings::engine_english(key);
}

std::string Game::tr(const std::string& key,
                     const std::map<std::string, std::string>& values) const {
    std::string message;
    if (const auto it = language_.find(key); it != language_.end() && !it->second.empty())
        message = it->second;
    else if (const char* english = strings::engine_english(key))
        message = english;
    else if (const auto s = strings_.find(key); s != strings_.end())
        message = s->second;
    else
        message = key;
    return messages::format(message, language_code_.empty() ? "en" : language_code_, values);
}

std::string Game::format_message(const std::string& message,
                                 const std::map<std::string, std::string>& values) const {
    // (A message written in place has no key to translate by: pseudo shows it as it would be.)
    return messages::format(language_code_ == "pseudo" ? messages::pseudo(message) : message,
                            language_code_.empty() ? "en" : language_code_, values);
}

std::filesystem::path Game::export_strings() const {
    if (profile_file_.empty()) throw std::runtime_error(tr("engine.language.no_profile"));
    std::vector<language_pack::Row> rows;
    for (const strings::Entry& e : strings::engine_table())
        rows.push_back({e.key, e.english, e.note});
    for (const auto& [key, english] :
         std::map<std::string, std::string>(strings_.begin(), strings_.end())) {
        const auto note = string_notes_.find(key);
        rows.push_back({key, english, note == string_notes_.end() ? std::string() : note->second});
    }
    const std::map<std::string, std::string> translations(language_.begin(), language_.end());
    const std::filesystem::path folder = profile_file_.parent_path() / "export";
    std::filesystem::create_directories(folder);
    const std::string code = language_code_.empty() ? "en" : language_code_;
    std::ofstream(folder / "strings.po", std::ios::binary)
        << language_pack::po_text(code, rows, translations);
    std::ofstream(folder / "strings.csv", std::ios::binary)
        << language_pack::csv_text(rows, translations);
    return folder;
}

DefaultFonts Game::default_fonts() const {
    DefaultFonts fonts = settings_.fonts;
    if (!language_font_.empty()) {  // (the language's own font in place of the game's defaults)
        const std::string id = "lang:" + language_code_;
        fonts.captions = fonts.text = fonts.entries = fonts.values = id;
    }
    return fonts;
}

std::string Game::glyph_problem(const std::string& code) const {
    std::vector<std::uint8_t> bytes;
    if (!language_font_.empty()) {
        std::ifstream in(language_font_, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        if (bytes.empty())
            return code + ": the pack's font '" + language_font_.filename().string() +
                   "' can't be read";
    } else if (!builtin_font_.empty()) {
        bytes = builtin_font_;
    } else {
        return {};
    }
    std::string text;
    for (const auto& [key, message] : language_) text += message + "\n";
    const std::string missing = font_glyphs::missing(bytes, text);
    if (missing.empty()) return {};
    const std::u32string chars = font_glyphs::decode(missing);
    std::string shown;
    for (size_t i = 0; i < chars.size() && i < 12; ++i) shown += font_glyphs::encode(chars[i]);
    return code + ": " + (language_font_.empty() ? "the game's font" : "the pack's font") +
           " can't draw " + std::to_string(chars.size()) + " of its characters (" + shown +
           (chars.size() > 12 ? "...)" : ")") +
           (language_font_.empty() ? "; the pack can bring its own font (pack.json \"font\")" : "");
}

std::vector<language_pack::Info> Game::languages() const {
    std::vector<std::filesystem::path> folders = {package_dir_ / "languages"};
    if (!profile_file_.empty()) folders.push_back(profile_file_.parent_path() / "languages");
    return language_pack::find(folders);
}

bool Game::set_language(const std::string& code, bool keep) {
    language_problems_.clear();
    if (code.empty() || code == "en") {
        language_code_.clear();
        language_font_.clear();
        set_language_strings({});
        if (keep) remember_language("");
        return true;
    }
    if (code == "pseudo") {  // (built in: every string, as the pseudo-language)
        std::map<std::string, std::string> all(strings_.begin(), strings_.end());
        for (const strings::Entry& e : strings::engine_table()) all[e.key] = e.english;
        for (auto& [key, message] : all) message = messages::pseudo(message);
        language_code_ = "pseudo";
        language_font_.clear();
        language_missing_.clear();
        language_unused_.clear();
        set_language_strings(std::move(all));
        if (keep) remember_language(code);
        return true;
    }
    std::optional<language_pack::Pack> pack;
    try {
        for (const language_pack::Info& i : languages())
            if (i.code == code) pack = language_pack::load(i.folder);
    } catch (const std::exception& e) {
        language_problems_.push_back(e.what());
        return false;
    }
    if (!pack) {
        language_problems_.push_back("there is no language '" + code + "'");
        return false;
    }
    if (language_pack::is_rtl(pack->info)) {  // (not supported: the game stays as it was)
        language_problems_.push_back(
            code + ": right-to-left languages aren't supported yet, so the pack wasn't used");
        return false;
    }
    std::map<std::string, std::string> english(strings_.begin(), strings_.end());
    for (const strings::Entry& e : strings::engine_table()) english[e.key] = e.english;
    const language_pack::Report report = language_pack::check(*pack, english);
    for (const std::string& why : report.broken) language_problems_.push_back(code + ": " + why);
    if (!report.missing.empty())
        language_problems_.push_back(code + ": " + std::to_string(report.missing.size()) +
                                     " strings have no translation (the English shows)");
    if (!report.unused.empty())
        language_problems_.push_back(code + ": " + std::to_string(report.unused.size()) +
                                     " strings in the pack are not in the game");
    language_code_ = pack->info.code;
    language_font_ =
        pack->info.font.empty() ? std::filesystem::path() : pack->info.folder / pack->info.font;
    language_missing_ = report.missing;
    language_unused_ = report.unused;
    set_language_strings(std::move(pack->strings));
    if (const std::string why = glyph_problem(code); !why.empty())
        language_problems_.push_back(why);
    if (keep) remember_language(code);
    return true;
}

void Game::remember_language(const std::string& code) {
    if (code.empty())
        profile_.other.erase("language");
    else
        profile_.other["language"] = code;
    profile_.other["language_chosen"] = true;  // (even English: the OS's isn't asked again)
    if (profile_file_.empty()) return;
    try {
        profile_.save(profile_file_);
    } catch (const ProfileError& e) {
        language_problems_.push_back(e.what());
    }
}

void Game::apply_profile_language(const std::string& os_language) {
    std::string want;
    if (const auto it = profile_.other.find("language");
        it != profile_.other.end() && it->is_string())
        want = it->get<std::string>();
    else if (!profile_.other.contains("language_chosen"))
        want = os_language;
    if (want.empty()) return;
    for (const language_pack::Info& i : languages()) {
        std::string base = want.substr(0, want.find_first_of("-_"));
        if (i.code == want || i.code == base) {
            set_language(i.code, false);
            return;
        }
    }
}

std::string Game::translated(const std::string& key, const std::string& english) const {
    const auto it = language_.find(key);
    return it != language_.end() && !it->second.empty() ? it->second : english;
}

std::string Game::stat_name(const stats::StatDef& stat) const {
    return translated("stat." + stat.id, stat.name);
}

std::string Game::difficulty_name(const Difficulty& level) const {
    return translated("difficulty." + level.id, level.name);
}

void Game::set_language_strings(std::map<std::string, std::string> strings) {
    language_ = std::move(strings);
    attach_design();  // (the screens' text again)
}

void Game::advance_time(std::int64_t game_seconds, SkipPolicy policy) {
    const std::vector<TimeEvent>& passed = time_.advance(game_seconds, policy);
    skipped_.insert(skipped_.end(), passed.begin(), passed.end());
    update_sun();
}

void Game::set_time(std::int64_t time) {
    time_.set_time(time);
    update_sun();
}

void Game::update_sun() {
    const Calendar& c = local_calendar();
    const Date d = date_at(c, time_.now());
    // With the part of a second not yet on the clock, so the sun moves smoothly.
    const double seconds = double(d.seconds_into_day) + (time_.precise() - double(time_.now()));
    const double daylight = daylight_on(c, d.year, d.day_of_year);
    scene_.solar_phase = solar_phase(seconds, double(c.seconds_per_day()), daylight, c.solar_noon);
    scene_.sky_days = time_.precise() / double(std::max<std::int64_t>(c.seconds_per_day(), 1));
    // The rest of the clock for the world's light model (midgard/sunlight.h): the year starts at
    // the spring equinox; the tilt is the body's (or the middle of the calendar's range).
    scene_.sun_clock.daylight = daylight;
    scene_.sun_clock.noon = c.solar_noon;
    scene_.sun_clock.tilt = c.tilt != 0.0 ? c.tilt : 0.5 * (c.tilt_min + c.tilt_max);
    scene_.sun_clock.year = double(d.day_of_year) / double(std::max(c.year_days(d.year), 1));
    scene_.sun_clock.season = summer_on(c, d.year, d.day_of_year);  // for the season tints
    scene_.sun_clock.autumn = autumn_on(c, d.year, d.day_of_year);  // and the terrain's
}

bool Game::prepare_world(const std::filesystem::path& folder) {
    save_error_.clear();
    const int format = settings_.saves.format;
    try {
        const WorldSave w = WorldSave::open(folder, package_.manifest.game_name, format);
        const int have = w.save_format();
        if (have > format) {
            save_error_ = tr("engine.saves.newer_version", {{"name", w.info().name}});
            return false;
        }
        if (have == format) return true;
        if (!save_migrate::gaps(have, format, settings_.saves.migrations).empty()) {
            save_error_ = tr("engine.saves.too_old",
                             {{"name", w.info().name}, {"format", std::to_string(have)}});
            return false;
        }
        // (a copy of the world as it was, kept once)
        std::error_code ec;
        std::filesystem::copy_file(folder / "world.db",
                                   folder / ("world-before-" + std::to_string(have) + ".db"),
                                   std::filesystem::copy_options::skip_existing, ec);
        if (ec) {
            save_error_ = tr("engine.saves.no_copy", {{"name", w.info().name}});
            return false;
        }
        save_migrate::upgrade_database(folder / "world.db", have, format,
                                       settings_.saves.migrations, migrate_script_);
    } catch (const std::exception& e) {  // (WorldError, MigrationError)
        save_error_ = e.what();
        return false;
    }
    return true;
}

void Game::use_world(const std::filesystem::path& folder) {
    if (!prepare_world(folder)) throw WorldError(save_error_);
    world_ = WorldSave::open(folder, package_.manifest.game_name, settings_.saves.format);
    world_->mark_played();
    use_difficulty();
    pick_character();  // (who plays it)
    // The home world as its player chose it (milestone 6.2): the scene made again, if it's it.
    home_ = world_->info().home;
    if (home_ && !home_type_.empty() && scene_.settings.world &&
        scene_.settings.world->world_type == home_type_) {
        remember_left_ = false;
        try {
            load_scene(scene_.id, "");
        } catch (...) {
            remember_left_ = true;
            throw;
        }
        remember_left_ = true;
        carried_player_.clear();  // (the one load_scene took to carry: the world's comes next)
        carried_id_.clear();
        carried_name_.clear();
    }
    if (const auto saved = world_->clock()) {
        time_.set_time(saved->game_time);
        time_.set_scale(saved->scale);
        update_sun();
    }
    // The game's own state (milestone 5.16): the scenes as the player left them, the player
    // carried between them, a script's weather and how wet the player is.
    for (const auto& [name, value] : world_->values("rooms/")) rooms_[name.substr(6)] = value;
    if (const auto player = world_->value("player")) {
        const nlohmann::json p = nlohmann::json::parse(*player, nullptr, false);
        if (p.is_object()) {
            carried_id_ = p.value("id", "");
            carried_name_ = p.value("name", "");
            carried_player_ = p.value("components", "");
            carried_look_ = p.value("look", "");
        }
    }
    if (const auto w = world_->value("weather")) {
        const nlohmann::json j = nlohmann::json::parse(*w, nullptr, false);
        if (j.is_object() && j.contains("forced")) {
            Forced f{j.value("forced", ""), std::nullopt};
            if (j.contains("until") && j.at("until").is_number_integer())
                f.until = j.at("until").get<std::int64_t>();
            if (scene_.weather_types.contains(f.weather)) forced_ = std::move(f);
        }
        if (j.is_object()) exposure_.wetness = j.value("player_wetness", 0.0f);
    }
    if (const auto s = world_->value("stats"))  // (the player's stats as they left them)
        stats_.restore(nlohmann::json::parse(*s, nullptr, false));
    play_seconds_ = 0.0;
    autosave_clock_ = 0.0;
    arrival_save_wait_ = -1.0;
    if (const auto p = world_->value("play_seconds")) {
        try {
            play_seconds_ = std::max(0.0, std::stod(*p));
        } catch (const std::exception&) {
        }
    }
    // The character playing it: their stats, as they were in the world they last played, and
    // their look.
    if (character_ && !character_->stats.empty())
        stats_.restore(nlohmann::json::parse(character_->stats, nullptr, false));
    dress_player();
    if (const auto p = world_->value("portals")) {  // (the names the player gave portals)
        const nlohmann::json j = nlohmann::json::parse(*p, nullptr, false);
        if (j.is_object())
            for (const auto& [id, name] : j.items())
                if (name.is_string()) portal_names_[id] = name.get<std::string>();
    }
    // The scene it starts in, as the player left it (before it is left for theirs, below:
    // what it remembers is then this), with their player.
    if (const auto room = rooms_.find(scene_.id);
        room != rooms_.end() || !carried_player_.empty()) {
        if (room != rooms_.end()) apply_room(room->second);
        carry_player();
        rebuild_physics();
        rebuild_terrain();
        camera_ = std::make_unique<CameraRig>(scene_);
        camera_->follow(scene_, 0.0f, camera_sweep());
    }
    update_weather();
    weather_pending_.clear();
    // The player is put back where they were (the character follows on the next step); the
    // camera keeps its view, now round the player's new place.
    const auto place = world_->place();
    if (place && !place->scene.empty() && place->scene != scene_.id) {
        try {  // the scene they were in (where the scene puts them; their place follows)
            load_scene(place->scene, "");
        } catch (const std::exception&) {  // (a scene since deleted: the starting one)
        }
    }
    const entt::entity player = camera_->player();
    if (place && (place->scene.empty() || place->scene == scene_.id) && player != entt::null) {
        Transform& t = scene_.registry.get<Transform>(player);
        t.position = place->position;
        t.rotation = place->rotation;
        const CameraRig::State view = camera_->state();
        camera_ = std::make_unique<CameraRig>(scene_);
        camera_->restore(scene_, view);
        camera_->follow(scene_, 0.0f, camera_sweep());
        note_exits_inside();
    }
}

void Game::make_home_of(Scene& scene) const {
    if (home_ && !home_type_.empty() && scene.settings.world &&
        scene.settings.world->world_type == home_type_)
        make_home(scene, *home_);
}

void Game::bring_character_forward(CharacterInfo& c, const std::filesystem::path& folder) {
    const int format = settings_.saves.format;
    if (c.format > format)
        throw CharacterError(tr("engine.saves.newer_version", {{"name", c.name}}));
    if (c.format == format) return;
    if (!save_migrate::gaps(c.format, format, settings_.saves.migrations).empty())
        throw CharacterError(
            tr("engine.saves.too_old", {{"name", c.name}, {"format", std::to_string(c.format)}}));
    if (!folder.empty()) {  // (a copy of them as they were, kept once)
        std::error_code ec;
        std::filesystem::copy_file(
            folder / (c.id + ".json"),
            folder / (c.id + ".before-" + std::to_string(c.format) + ".json"),
            std::filesystem::copy_options::skip_existing, ec);
        if (ec) throw CharacterError(tr("engine.saves.no_copy", {{"name", c.name}}));
    }
    try {
        save_migrate::upgrade_character(c, format, settings_.saves.migrations, migrate_script_);
    } catch (const save_migrate::MigrationError& e) {
        throw CharacterError(c.name + ": " + e.what());
    }
    if (!folder.empty()) character_save::save(folder, c);
}

CharacterInfo Game::load_character(const std::string& id) {
    CharacterInfo c = character_save::load(characters_folder_, id);
    try {
        bring_character_forward(c, characters_folder_);
    } catch (const CharacterError& e) {
        tell(tr("engine.saves.couldnt_load", {{"why", e.what()}}), 8.0);
        throw;
    }
    return c;
}

void Game::pick_character() {
    if (characters_folder_.empty()) {
        character_.reset();
        return;
    }
    std::optional<CharacterInfo> who;
    try {  // the one chosen (the same from world to world), else who played this world last
        if (character_chosen_ && character_)
            who = load_character(character_->id);
        else if (!character_chosen_ && !world_->info().character.empty())
            who = load_character(world_->info().character);
    } catch (const CharacterError&) {  // (deleted since)
    }
    if (!who && !character_chosen_) {  // else the one played last
        for (const CharacterInfo& listed : character_save::list(characters_folder_)) {
            try {
                who = load_character(listed.id);
                break;
            } catch (const CharacterError&) {  // (said; the next one is tried)
            }
        }
    }
    character_ = std::move(who);
    character_chosen_ = true;
    if (character_) {
        try {
            character_save::mark_played(characters_folder_, *character_);
        } catch (const CharacterError& e) {
            throw WorldError(e.what());
        }
    }
    world_->set_character(character_ ? character_->id : "");
}

void Game::dress_player() {
    const std::string look = character_ ? character_->look : "{}";
    const nlohmann::json worn = nlohmann::json::parse(carried_look_, nullptr, false);
    const bool wears = worn.is_object() && !worn.empty();
    const nlohmann::json wanted = nlohmann::json::parse(look, nullptr, false);
    if (!wears && (!wanted.is_object() || wanted.empty())) return;  // (as the game made them)
    std::string id = carried_id_;
    std::string name = carried_name_;
    if (id.empty())
        for (const entt::entity e : scene_.registry.view<const Player>()) {
            const EntityInfo& info = scene_.registry.get<EntityInfo>(e);
            id = info.id;
            name = info.name;
        }
    if (id.empty()) return;  // (no player to dress)
    const nlohmann::json game = nlohmann::json::parse(
        designed_components(package_.root / package_.manifest.database, id), nullptr, false);
    nlohmann::json c = nlohmann::json::parse(carried_player_, nullptr, false);
    if (!c.is_object()) c = game;
    if (!c.is_object()) return;
    if (wears)  // (the look worn before, taken off: those components as the game made them)
        for (const auto& [key, value] : worn.items()) {
            if (key == "transform" || key == "player") continue;
            if (game.is_object() && game.contains(key))
                c[key] = game.at(key);
            else
                c.erase(key);
        }
    carried_id_ = id;
    carried_name_ = name;
    carried_player_ = character_save::dress(c.dump(), look);
    carried_look_ = look;
}

std::vector<CharacterInfo> Game::player_characters() const {
    if (characters_folder_.empty()) return {};
    return character_save::list(characters_folder_);
}

std::string Game::create_character(const std::string& name, const std::string& look) {
    if (characters_folder_.empty()) throw CharacterError("this game keeps no characters");
    return character_save::create(characters_folder_, name, look, settings_.saves.format).id;
}

bool Game::choose_character(const std::string& id) {
    if (!id.empty()) {
        try {
            character_save::load(characters_folder_, id);
        } catch (const CharacterError&) {
            return false;
        }
    }
    character_wanted_ = id;
    return true;
}

void Game::rename_character(const std::string& id, const std::string& name) {
    if (characters_folder_.empty()) throw CharacterError("this game keeps no characters");
    CharacterInfo c = character_save::load(characters_folder_, id);
    if (!name.empty()) c.name = name;
    character_save::save(characters_folder_, c);
    if (character_ && character_->id == id) character_->name = c.name;
}

void Game::set_character_look(const std::string& id, const std::string& look) {
    if (characters_folder_.empty()) throw CharacterError("this game keeps no characters");
    CharacterInfo c = character_save::load(characters_folder_, id);
    const nlohmann::json j = nlohmann::json::parse(look, nullptr, false);
    c.look = j.is_object() ? j.dump() : "{}";
    character_save::save(characters_folder_, c);
    if (character_ && character_->id == id) {
        character_->look = c.look;
        character_wanted_ = id;  // (worn from the next update)
    }
}

bool Game::delete_character(const std::string& id) {
    if (characters_folder_.empty()) return false;
    if (character_ && character_->id == id) return false;
    character_save::remove(characters_folder_, id);
    return true;
}

std::vector<WorldEntry> Game::worlds() const {
    if (worlds_folder_.empty()) return {};
    return WorldSave::list(worlds_folder_);
}

std::string Game::create_world(WorldInfo wanted) {
    if (worlds_folder_.empty()) throw WorldError("this game keeps no worlds");
    // As the game's New World options allow.
    const NewWorldOptions& allowed = settings_.new_world;
    if (wanted.home && home_type_.empty()) {  // (no home world: its seed only)
        wanted.home->shape.clear();
        wanted.home->size.reset();
    }
    if (wanted.home) {
        WorldHome& h = *wanted.home;
        if (!h.shape.empty() && !allowed.shapes.empty() &&
            std::find(allowed.shapes.begin(), allowed.shapes.end(), h.shape) ==
                allowed.shapes.end())
            h.shape = allowed.shapes.size() == 1 ? allowed.shapes.front() : std::string();
        if (h.size) {
            if (allowed.size_min) h.size = std::max(*h.size, *allowed.size_min);
            if (allowed.size_max) h.size = std::min(*h.size, *allowed.size_max);
        }
    }
    if (wanted.difficulty.empty() ||
        std::none_of(settings_.difficulties.begin(), settings_.difficulties.end(),
                     [&](const Difficulty& d) { return d.id == wanted.difficulty; }))
        wanted.difficulty = settings_.difficulties.empty()
                                ? std::string()
                                : settings_.difficulty_for(wanted.difficulty).id;
    return WorldSave::create(worlds_folder_, package_.manifest.game_name, std::move(wanted),
                             settings_.saves.format)
        .info()
        .id;
}

bool Game::play_world(const std::string& id) {
    for (const WorldEntry& w : worlds())
        if (w.info.id == id) {
            world_wanted_ = w.folder;
            return true;
        }
    return false;
}

void Game::rename_world(const std::string& id, const std::string& name,
                        const std::string& description) {
    if (world_ && world_->info().id == id) {
        world_->rename(name, description);
        return;
    }
    for (const WorldEntry& w : worlds())
        if (w.info.id == id) {
            WorldSave::open(w.folder, package_.manifest.game_name).rename(name, description);
            return;
        }
    throw WorldError("there's no world " + id);
}

bool Game::delete_world(const std::string& id) {
    if (world_ && world_->info().id == id) return false;
    for (const WorldEntry& w : worlds())
        if (w.info.id == id) {
            WorldSave::remove(w.folder);
            return true;
        }
    return false;
}

void Game::switch_world(const std::filesystem::path& folder, bool save) {
    if (world_ && save) save_world();
    if (leaving_) leaving_(package_.manifest.entry_scene);  // (the scripts stop, to start again)
    // The game as it starts: no scene remembered, nobody carried, the clock at its start, the
    // player's stats as the game has them; then the world as it was left.
    world_.reset();
    home_.reset();
    rooms_.clear();
    carried_player_.clear();
    carried_id_.clear();
    carried_name_.clear();
    carried_look_.clear();
    portal_names_.clear();
    forced_.reset();
    exposure_ = Exposure{};
    dead_ = false;
    previous_scene_.clear();
    time_.set_time(standard_calendar().start_time());
    time_.set_scale(standard_calendar().time_scale());
    remember_left_ = false;
    try {
        load_scene(package_.manifest.entry_scene, "");
    } catch (...) {
        remember_left_ = true;
        throw;
    }
    remember_left_ = true;
    carried_player_.clear();
    carried_id_.clear();
    carried_name_.clear();
    stats_ = stats::Stats{};
    stats_.define(scene_.stats);
    use_difficulty();
    use_world(folder);
}

void Game::save_world() {
    if (!world_) return;
    world_->save_clock({time_.now(), time_.scale()});
    std::map<std::string, std::string> state;
    rooms_[scene_.id] = capture_room();
    for (const auto& [scene, room] : rooms_) state["rooms/" + scene] = room;
    if (!carried_player_.empty())
        state["player"] = nlohmann::json{
            {"id", carried_id_},
            {"name", carried_name_},
            {"components", carried_player_},
            {"look",
             carried_look_}}.dump();
    nlohmann::json weather = {{"player_wetness", exposure_.wetness}};
    if (forced_) {
        weather["forced"] = forced_->weather;
        if (forced_->until) weather["until"] = *forced_->until;
    }
    state["weather"] = weather.dump();
    state["stats"] = stats_.save().dump();
    state["play_seconds"] = std::to_string(play_seconds_);
    state["portals"] = nlohmann::json(portal_names_).dump();
    world_->save_values(state);
    const entt::entity player = camera_->player();
    if (player != entt::null && scene_.registry.valid(player)) {
        const Transform& t = scene_.registry.get<Transform>(player);
        world_->save_place({t.position, t.rotation, scene_.id});
    }
    if (character_ && !characters_folder_.empty()) {  // (their stats, to take to other worlds)
        character_->stats = stats_.save().dump();
        try {
            character_save::save(characters_folder_, *character_);
        } catch (const CharacterError& e) {
            throw WorldError(e.what());
        }
    }
}

// ---- saving (milestone 6.3) ----------------------------------------------------------------
std::vector<save_slots::Slot> Game::slots() const {
    return world_ ? save_slots::list(world_->folder()) : std::vector<save_slots::Slot>{};
}

save_slots::SlotRequest Game::slot_request(save_slots::Kind kind) const {
    save_slots::SlotRequest r;
    r.kind = kind;
    r.seconds_played = play_seconds_;
    r.scene = scene_.id;
    r.game_version = package_.manifest.game_version;
    r.character = character_;
    r.keep_autosaves = settings_.saves.keep_autosaves;
    r.format = settings_.saves.format;
    return r;
}

std::string Game::write_slot(save_slots::Kind kind, const std::string& name,
                             const std::string& replace) {
    save_error_.clear();
    if (!world_) {
        save_error_ = tr("engine.saves.no_world_to_save");
        return {};
    }
    const SaveSettings& rules = settings_.saves;
    try {
        if (kind == save_slots::Kind::Quick && !rules.quicksave) {
            save_error_ = tr("engine.saves.no_quicksave");
            return {};
        }
        if (kind == save_slots::Kind::Manual) {
            if (rules.manual_slots <= 0) {
                save_error_ = tr("engine.saves.no_slots");
                return {};
            }
            if (replace.empty()) {
                int used = 0;
                for (const save_slots::Slot& s : save_slots::list(world_->folder()))
                    if (s.info.kind == save_slots::Kind::Manual) ++used;
                if (used >= rules.manual_slots) {
                    save_error_ = tr("engine.saves.slots_full",
                                     {{"count", std::to_string(rules.manual_slots)}});
                    return {};
                }
            }
        }
        save_world();
        save_slots::SlotRequest request = slot_request(kind);
        request.name = name;
        request.replace = replace;
        if (rules.thumbnails && thumbnail_source_) request.thumbnail = thumbnail_source_();
        const save_slots::Slot slot = save_slots::write(world_->folder(), request);
        autosave_clock_ = 0.0;
        save_events_.push_back({false, slot.info.id});
        return slot.info.id;
    } catch (const std::exception& e) {  // (WorldError, SlotError)
        save_error_ = e.what();
        return {};
    }
}

bool Game::world_in_view() const {
    if (!world_ || change_ || !portal_open_.empty()) return false;
    for (const std::string& id : hud_.screens())
        if (const ScreenDef* s = screen(id); s && s->modal) return false;
    return true;
}

std::string Game::save_game(const std::string& name, const std::string& replace) {
    return write_slot(save_slots::Kind::Manual, name, replace);
}

std::string Game::quicksave() {
    return write_slot(save_slots::Kind::Quick, "", "");
}

std::string Game::autosave() {
    return write_slot(save_slots::Kind::Auto, "", "");
}

void Game::autosave_on_quit() {
    if (world_ && settings_.saves.autosave_quit) autosave();
}

bool Game::load_slot(const std::string& id) {
    save_error_.clear();
    if (!world_) {
        save_error_ = tr("engine.saves.no_world_to_load");
        return false;
    }
    const auto slot = save_slots::find(world_->folder(), id);
    if (!slot) {
        save_error_ = tr("engine.saves.no_such_slot", {{"id", id}});
        return false;
    }
    if (slot->info.format > settings_.saves.format) {
        save_error_ = tr("engine.saves.newer_version", {{"name", slot->info.name}});
        return false;
    }
    if (!save_migrate::gaps(slot->info.format, settings_.saves.format, settings_.saves.migrations)
             .empty()) {
        save_error_ = tr("engine.saves.too_old", {{"name", slot->info.name},
                                                  {"format", std::to_string(slot->info.format)}});
        return false;
    }
    slot_wanted_ = id;
    return true;
}

bool Game::delete_slot(const std::string& id) {
    save_error_.clear();
    if (!world_) return false;
    try {
        save_slots::remove(world_->folder(), id);
        return true;
    } catch (const SlotError& e) {
        save_error_ = e.what();
        return false;
    }
}

void Game::tell(const std::string& words, double seconds) {
    hud_.notify(words, seconds);
    for (const std::string& id : hud_.screens())
        if (const ScreenDef* s = screen(id))
            for (const ScreenElement& e : s->elements)
                if (e.kind == "text" && e.binds.ends_with(":said"))
                    hud_.texts[s->id + "/" + e.id] = words;
}

void Game::do_load_slot(const std::string& id) {
    try {
        const std::filesystem::path folder = world_->folder();
        // The character in the slot, brought forward first: if they can't be, nothing is changed.
        std::optional<CharacterInfo> who;
        if (const auto found = save_slots::find(folder, id)) {
            who = save_slots::character(*found);
            if (who) bring_character_forward(*who, {});
        }
        save_world();  // (so what is kept as "before-load" is the world as it is now)
        save_slots::restore(
            folder, id, slot_request(save_slots::Kind::BeforeLoad), settings_.saves.format,
            [this](const std::filesystem::path& db, int from) {
                save_migrate::upgrade_database(db, from, settings_.saves.format,
                                               settings_.saves.migrations, migrate_script_);
            });
        // The character is as they were in the slot: their file written back, and they play on.
        if (!characters_folder_.empty()) {
            try {
                if (who) character_save::save(characters_folder_, *who);
            } catch (const CharacterError& e) {
                save_error_ = e.what();  // (the world is loaded all the same)
            }
        }
        character_ = who;
        character_chosen_ = true;
        switch_world(folder, false);
        save_events_.push_back({true, id});
    } catch (const std::exception& e) {
        save_error_ = e.what();  // (a migration that failed, a slot that can't be read)
        tell(tr("engine.saves.couldnt_load", {{"why", save_error_}}), 8.0);
    }
}

void Game::rebuild_physics() {
    nav_stale_ = true;  // (the scenery may have changed too)
    ground_.reset();    // its bodies were in the old world
    physics_ = std::make_unique<ScenePhysics>(
        scene_, layers_, [this](const std::string& asset) { return load_mesh(asset); });
}

InputMap Game::input_map() const {
    return InputMap::load(package_.root / package_.manifest.database);
}

CameraSweep Game::camera_sweep() const {
    // (Not stopped by the player's own capsule.)
    const physics::BodyId player = camera_ ? physics_->body(camera_->player()) : physics::kNoBody;
    return [this, player](const glm::dvec3& from, const glm::vec3& direction, double distance,
                          float radius) {
        return physics_->world().sweep_sphere(from, direction, distance, radius,
                                              physics::Touching::Solid, player);
    };
}

std::string Game::input_context() const {
    if (!script_context_.empty()) return script_context_;
    for (const std::string& id : hud_.screens())
        if (const ScreenDef* s = screen(id); s && s->modal) return "menu";
    const entt::entity p = camera_ ? camera_->player() : entt::entity(entt::null);
    if (p != entt::null && scene_.registry.valid(p))
        if (const Player* player = scene_.registry.try_get<Player>(p); player && player->fly)
            return "flying";
    return "on_foot";
}

bool Game::frozen() const {
    if (frozen_ || !portal_open_.empty()) return true;
    for (const std::string& id : hud_.screens())
        if (const ScreenDef* s = screen(id); s && s->pauses) return true;
    return false;
}

void Game::update(const Actions& actions, float dt) {
    fill_menus();        // (screens just shown: the worlds' and characters' filled)
    if (slot_wanted_) {  // (load_slot's: between frames, never inside a script)
        const std::string id = *slot_wanted_;
        slot_wanted_.reset();
        if (world_) do_load_slot(id);
    }
    if (character_wanted_) {  // (choose_character's: likewise)
        const std::string id = *character_wanted_;
        character_wanted_.reset();
        std::optional<CharacterInfo> who;
        try {
            if (!id.empty()) who = load_character(id);
        } catch (const CharacterError&) {  // (deleted, or can't be brought forward: said)
        }
        if (id.empty() || who) {
            if (world_) save_world();  // (the one before keeps what they had)
            character_ = std::move(who);
            character_chosen_ = true;
            if (world_) {  // (the world played again, with them)
                const std::filesystem::path folder = world_wanted_.value_or(world_->folder());
                world_wanted_.reset();
                switch_world(folder, false);
            } else if (character_ && !character_->stats.empty()) {
                stats_.restore(nlohmann::json::parse(character_->stats, nullptr, false));
            }
        }
    }
    if (world_wanted_) {  // (play_world's: between frames, never inside a script)
        const std::filesystem::path folder = *world_wanted_;
        world_wanted_.reset();
        if (prepare_world(folder))  // (one that can't be played is left, and said)
            switch_world(folder);
    }
    const float real_dt = dt;
    if (frozen()) dt = 0.0f;                // (a pausing screen: the world stands still)
    if (world_ && !frozen() && !change_) {  // play time, and the autosave timer
        play_seconds_ += real_dt;
        autosave_clock_ += real_dt;
        const int minutes = settings_.saves.autosave_minutes;
        if (minutes > 0 && autosave_clock_ >= minutes * 60.0) autosave();
        if (arrival_save_wait_ >= 0.0 && (arrival_save_wait_ -= real_dt) < 0.0) autosave();
    }
    update_scene_change(dt);
    time_events_ = std::move(skipped_);
    skipped_.clear();
    const std::vector<TimeEvent>& passed = time_.update(dt);
    time_events_.insert(time_events_.end(), passed.begin(), passed.end());
    update_sun();
    scene_.water_time += dt;
    scene_.light_time += dt;
    const PlayerIntent intent = camera_->steer(scene_, actions, dt);
    if (!change_) fly(actions, dt);  // (a flying player: the ship in space, a jetpack)
    if (change_)                     // (on the way to another scene: the player stands still)
        physics_->set_player_intent(glm::vec3(0.0f), false);
    else if (!route_.empty())  // following a path
        physics_->set_player_intent(route_walk(camera_->player()), false);
    else
        physics_->set_player_intent(intent.walk, intent.jump);
    update_ground();               // solid ground under the player before it moves
    physics_->update(scene_, dt);  // the player walks
    camera_->follow(scene_, dt, camera_sweep());
    update_triggers();
    update_exits(actions);
    if (actions.pressed("map") && !frozen() && !change_) set_world_map_open(!world_map_open_);
    if (world_ && !frozen() && !change_) {  // (the quick keys: F5 and F9, or the player's own)
        if (actions.pressed("quick_save") && settings_.saves.quicksave)
            tell(quicksave().empty() ? tr("engine.saves.couldnt_save", {{"why", save_error_}})
                                     : tr("engine.saves.quicksaved"),
                 3.0);
        if (actions.pressed("quick_load")) {
            if (!save_slots::find(world_->folder(), "quick"))
                tell(tr("engine.saves.no_quicksave_yet"), 3.0);
            else if (!load_slot("quick"))
                tell(tr("engine.saves.couldnt_load", {{"why", save_error_}}), 5.0);
        }
    }
    if (actions.pressed("use") && !frozen() && !change_)
        if (const std::string here = portal_here(); !here.empty()) open_portal(here);
    load_characters();  // (new ones from live edits; read once each)
    characters_.set_player(physics_->player());
    if (const physics::Character* c = physics_->character())  // (flying: no body, as grounded)
        characters_.set_player_footing(c->on_ground() || c->swimming(), c->swimming());
    else
        characters_.set_player_footing(true, false);
    characters_.update(scene_, dt);
    lift_swimmer();
    apply_root_motion();
    stream_navigation();
    cross_atmosphere();
    update_weather();
    weather_changes_ = std::exchange(weather_pending_, {});  // (scripts' since the last, too)
    stats_.update(dt);
    stat_changes_ = stats_.take_changes();  // (scripts' since the last update, too)
    hud_.update(dt);
    finished_timers_ = hud_.take_finished();
    ui_events_ = hud_.take_events();
    update_screens();
    update_minimap();
    update_world_map();
    update_weather_look(dt);
    update_falling(dt);
    update_ground_cover(dt);
    update_exposure(dt);
    update_sounds(real_dt);  // (sounds and music keep time when frozen)
    if (!profile_file_.empty() && camera_->active() && camera_->view() != saved_view_) {
        try {
            save_profile();
        } catch (const ProfileError&) {
            saved_view_ = camera_->view();  // not retried every frame; the save at the end tries
        }
    }
}

void Game::use_profile(const std::filesystem::path& file) {
    profile_file_ = file;
    if (characters_folder_.empty()) characters_folder_ = file.parent_path() / "characters";
    saved_view_ = camera_->view();
    profile_ = PlayerProfile::load(file);  // (if damaged, the profile stays empty)
    if (!camera_->active()) return;
    CameraRig::State state = camera_->state();
    if (profile_.third_distance) state.third_distance = *profile_.third_distance;
    if (profile_.top_distance) state.top_distance = *profile_.top_distance;
    camera_->restore(scene_, state);  // (the distances clamped to the camera's zoom range)
    if (profile_.view) camera_->set_view(scene_, *profile_.view, false);
    camera_->follow(scene_, 0.0f, camera_sweep());
    saved_view_ = camera_->view();
}

void Game::save_profile() {
    if (profile_file_.empty() || !camera_->active()) return;
    const CameraRig::State state = camera_->state();
    profile_.view = state.view;
    profile_.third_distance = state.third_distance;
    profile_.top_distance = state.top_distance;
    saved_view_ = state.view;
    profile_.save(profile_file_);
}

void Game::update_triggers() {
    trigger_events_.clear();
    entt::entity player = entt::null;
    for (entt::entity e : scene_.registry.view<const Player>()) {
        player = e;
        break;
    }
    // The player's capsule against every trigger's sensor in the physics world.
    std::unordered_set<entt::entity> inside;
    for (entt::entity e : physics_->triggers_touching(scene_, player)) inside.insert(e);
    for (entt::entity e : inside)
        if (!inside_.contains(e)) trigger_events_.push_back({e, player, true});
    for (entt::entity e : inside_)
        if (!inside.contains(e) && scene_.registry.valid(e))
            trigger_events_.push_back({e, player, false});
    inside_ = std::move(inside);
}

render::MeshData Game::load_mesh(const std::string& asset) const {
    if (asset == kBuiltinCube) return render::make_cube();
    if (asset == kBuiltinSphere) return render::make_sphere();
    if (asset == kBuiltinCylinder) return render::make_cylinder();
    if (asset == kBuiltinSurface) return surface_mesh(scene_.settings.body);
    for (const ContentEntry& c : package_.manifest.content) {
        if (c.id != asset) continue;
        if (!pak_) throw AssetError("mesh '" + asset + "' needs game.pak, which is missing");
        const std::vector<uint8_t> bytes = pak_->read(c.path);
        try {
            return load_glb(bytes);
        } catch (const AssetError& e) {
            throw AssetError("mesh '" + asset + "' (" + c.path + "): " + e.what());
        }
    }
    throw AssetError("mesh '" + asset + "' is not in the package's content list");
}

// ---- sound (milestone 5.14) --------------------------------------------------------------------

void Game::set_audio(audio::Mixer* mixer) {
    stop_sources();
    weather_voices_.clear();
    weather_sounding_.clear();  // (the new player plays them)
    ambience_.reset();
    music_.reset();
    sounds_.reset();
    mixer_ = nullptr;
    if (!mixer) return;
    sounds_ = std::make_unique<audio::SoundPlayer>(
        *mixer, [this](const std::string& id) { return read_texture(id); });
    for (const auto& [id, e] : scene_.sound_events) sounds_->add(e);
    music_ = std::make_unique<audio::MusicDirector>(*sounds_);
    for (const auto& [id, p] : scene_.playlists) music_->add(p);
    ambience_ = std::make_unique<audio::AmbienceDirector>(*sounds_);
    for (const auto& [id, a] : scene_.ambience) ambience_->add(a);
    mixer_ = mixer;
    music_->reserve(settings_.menu_music);  // (the menu music: only for menus)
    apply_volumes();                        // (the designer's mix, times the player's settings)
    sounds_->set_blocked([this](audio::VoiceId voice, const glm::dvec3& from,
                                const glm::dvec3& to) { return sound_blocked(voice, from, to); });
    listen();
}

// The listener is the camera: where it is, which way it faces.
void Game::listen() {
    if (!sounds_) return;
    const render::Camera cam = camera(1.0f);
    const glm::mat3 turn = glm::inverse(glm::mat3(cam.view));
    audio::SoundPlayer::Listener listener;
    listener.position = cam.origin;
    listener.forward = glm::normalize(turn * glm::vec3(0, 0, -1));
    listener.up = glm::normalize(turn * glm::vec3(0, 1, 0));
    sounds_->set_listener(listener);
}

// Something solid between the listener and a placed sound (not the thing making it, nor its
// parts): a ray through the physics world.
bool Game::sound_blocked(audio::VoiceId voice, const glm::dvec3& from, const glm::dvec3& to) const {
    const glm::dvec3 d = to - from;
    const double distance = glm::length(d);
    if (distance < 0.5 || !physics_) return false;
    const auto hit = physics_->world().raycast(from, glm::vec3(d / distance), distance - 0.25);
    if (!hit) return false;
    const auto owner = attached_.find(voice);
    if (owner == attached_.end()) return true;
    // The source's own body, or one of its parts' or parents': not a wall.
    const auto hit_entity = static_cast<entt::entity>(hit->user);
    for (entt::entity e = hit_entity; e != entt::null && scene_.registry.valid(e);) {
        if (e == owner->second) return false;
        const EntityInfo* info = scene_.registry.try_get<EntityInfo>(e);
        e = info ? info->parent : entt::null;
    }
    for (entt::entity e = owner->second; e != entt::null && scene_.registry.valid(e);) {
        if (e == hit_entity) return false;
        const EntityInfo* info = scene_.registry.try_get<EntityInfo>(e);
        e = info ? info->parent : entt::null;
    }
    return true;
}

// The echo the listener hears: the reverb zone they're most inside (fading in over its edge).
void Game::update_reverb() {
    const glm::dvec3 at = camera(1.0f).origin;
    float best = 0.0f;
    audio::ReverbSettings chosen;
    chosen.wet = 0.0f;
    for (const entt::entity e : scene_.registry.view<const ReverbZone>()) {
        const ReverbZone& z = scene_.registry.get<ReverbZone>(e);
        const glm::dmat4 world = scene_.world_matrix(e);
        const glm::dvec3 local = glm::dvec3(glm::inverse(world) * glm::dvec4(at, 1.0));
        glm::dvec3 outside(0.0);
        for (int i = 0; i < 3; ++i)
            outside[i] = std::max(0.0, std::abs(local[i]) - double(z.size[i]) / 2.0) *
                         glm::length(glm::dvec3(world[i]));
        const double away = glm::length(outside);
        const float weight = away <= 0.0      ? 1.0f
                             : z.edge <= 0.0f ? 0.0f
                                              : float(std::max(0.0, 1.0 - away / z.edge));
        if (weight > best) {
            best = weight;
            chosen = audio::reverb_preset(z.preset).value_or(audio::ReverbSettings{});
            if (z.wet) chosen.wet = *z.wet;
            chosen.wet *= weight;
        }
    }
    reverb_ = chosen;
    if (sounds_) sounds_->mixer().set_reverb(chosen);
}

void Game::set_audio_data(const nlohmann::json& a) {
    // Everything read first: a mistake changes nothing.
    std::map<std::string, audio::SoundEvent> events;
    std::vector<audio::Playlist> playlists;
    std::vector<audio::AmbienceSet> sets;
    std::map<std::string, float> buses;
    try {
        for (const nlohmann::json& e : a.value("events", nlohmann::json::array())) {
            audio::SoundEvent ev = audio::sound_event_from_json(
                e.at("id"), e.value("name", ""), e.value("event", nlohmann::json::object()).dump());
            events[ev.id] = std::move(ev);
        }
        for (const nlohmann::json& p : a.value("playlists", nlohmann::json::array()))
            playlists.push_back(
                audio::playlist_from_json(p.at("id"), p.value("name", ""),
                                          p.value("playlist", nlohmann::json::object()).dump()));
        for (const nlohmann::json& s : a.value("ambience", nlohmann::json::array()))
            sets.push_back(
                audio::ambience_from_json(s.at("id"), s.value("name", ""),
                                          s.value("ambience", nlohmann::json::object()).dump()));
        const nlohmann::json volumes = a.value("buses", nlohmann::json::object());
        for (const auto& [bus, volume] : volumes.items())  // (a named value: items() refers to it)
            if (audio::bus_from_name(bus)) buses[bus] = volume.get<float>();
    } catch (const std::exception& ex) {
        throw SceneError(std::string("audio: ") + ex.what());
    }
    scene_.sound_events = events;
    scene_.playlists.clear();
    for (const auto& p : playlists) scene_.playlists[p.id] = p;
    scene_.ambience.clear();
    for (const auto& s : sets) scene_.ambience[s.id] = s;
    scene_.bus_volumes = buses;
    if (!sounds_) return;
    // Events: changed ones replaced (their sounds read again: new ones may be in the package
    // now), removed ones stopped.
    std::vector<std::string> gone;
    for (const auto& [id, e] : sounds_->events())
        if (!events.contains(id)) gone.push_back(id);
    for (const std::string& id : gone) sounds_->remove(id);
    for (const auto& [id, e] : events) {
        const audio::SoundEvent* had = sounds_->find(id);
        if (had && *had == e) continue;
        for (const auto& v : e.sounds) sounds_->forget(v.sound);
        sounds_->add(e);
    }
    if (music_) music_->replace(std::move(playlists));
    if (ambience_) ambience_->replace(std::move(sets));
    for (const char* bus : {"master", "music", "effects", "voice", "ambience", "interface"}) {
        const auto it = buses.find(bus);
        sounds_->mixer().set_volume(*audio::bus_from_name(bus),
                                    it == buses.end() ? 1.0f : it->second);
    }
}

audio::MusicContext Game::music_context() const {
    audio::MusicContext c;
    c.scene = scene_.id;
    if (scene_.settings.world) c.world_type = scene_.settings.world->world_type;
    c.time = audio::time_of_day(scene_.solar_phase.value_or(0.25));  // (no clock: day)
    if (terrain_ && scene_.settings.body && scene_.settings.terrain) {
        const glm::dvec3 at = camera(1.0f).origin;
        const SurfacePoint p = scene_.settings.body->surface(at);
        const Terrain& t = terrain_->terrain();
        const int biome = t.biome_index(p.face, p.u, p.v, t.height(p.face, p.u, p.v));
        if (biome >= 0 && size_t(biome) < scene_.settings.terrain->biomes.size())
            c.biome = scene_.settings.terrain->biomes[size_t(biome)].name;
    }
    return c;
}

// ---- weather (milestone 5.15) ------------------------------------------------------------------

void Game::rebuild_weather() {
    weather_ = scene_weather(
        scene_.settings, scene_.weather_types, local_calendar(),
        [this]() -> const Terrain* { return terrain_ ? &terrain_->terrain() : nullptr; });
}

double Game::heading() const {
    const render::Camera cam = camera(1.0f);
    const glm::mat4& v = cam.view;  // (world to camera: its rotation's rows are the camera's axes)
    const glm::dvec3 forward(-v[0][2], -v[1][2], -v[2][2]);
    return heading_of(bearing_at(scene_.settings.body, cam.origin), forward);
}

void Game::update_minimap(bool now) {
    if (!minimap_wanted_ || !terrain_) return;
    // One made in the background, ready: shown (if it is of this scene).
    if (minimap_job_ &&
        minimap_job_->pixels.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        std::vector<std::uint8_t> pixels = minimap_job_->pixels.get();
        if (minimap_job_->scene == scene_.id) {
            minimap_.centre = minimap_job_->centre;
            minimap_.radius = kMinimapGroundRadius;
            minimap_.size = kMinimapSize;
            minimap_.pixels = std::move(pixels);
            ++minimap_.version;
            minimap_scene_ = scene_.id;
        }
        minimap_job_.reset();
    }
    const glm::dvec3 here = player_position();
    const Bearing b = bearing_at(scene_.settings.body, minimap_.centre);
    const glm::dvec2 moved = east_north(b, minimap_.centre, here);
    const bool stale = minimap_.pixels.empty() || minimap_scene_ != scene_.id ||
                       glm::length(moved) > kMinimapGroundRadius / 4.0;
    if (!stale || (minimap_job_ && !now)) return;
    if (now) {  // (the first: a screenshot, or the HUD's first frame)
        minimap_job_.reset();
        minimap_.centre = here;
        minimap_.radius = kMinimapGroundRadius;
        minimap_.size = kMinimapSize;
        minimap_.pixels = local_map(terrain_->terrain(), here, kMinimapGroundRadius, kMinimapSize);
        ++minimap_.version;
        minimap_scene_ = scene_.id;
        return;
    }
    // (the terrain is read from background jobs already: its heights and colours are const)
    const Terrain* terrain = &terrain_->terrain();
    minimap_job_ =
        MinimapJob{here, scene_.id, std::async(std::launch::async, [terrain, here] {
                       return local_map(*terrain, here, kMinimapGroundRadius, kMinimapSize);
                   })};
}

std::string Game::stat_text(const stats::StatDef& stat) const {
    if (stat.kind == stats::Kind::position)
        return place_text(scene_.settings.body, player_position());
    if (stat.kind == stats::Kind::clock)
        return date_text(local_calendar(), time_.now(), stat.show,
                         [this](const std::string& key) { return text(key); });
    return {};
}

void Game::set_world_map_open(bool open) {
    world_map_open_ = open;
    update_world_map();  // (its picture starts now)
}

void Game::wait_for_world_map() {
    if (world_map_job_) world_map_job_->pixels.wait();
    update_world_map();
}

void Game::update_world_map() {
    // One made in the background, ready: kept (if it is of this scene).
    if (world_map_job_ &&
        world_map_job_->pixels.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        std::vector<std::uint8_t> pixels = world_map_job_->pixels.get();
        if (world_map_job_->scene == scene_.id) {
            world_map_pixels_ = std::move(pixels);
            world_map_width_ = world_map_job_->width;
            world_map_height_ = world_map_job_->height;
            world_map_scene_ = scene_.id;
            ++world_map_version_;
        }
        world_map_job_.reset();
    }
    if (!world_map_open_ || !terrain_ || world_map_job_) return;
    if (world_map_scene_ == scene_.id && !world_map_pixels_.empty()) return;
    // Made once a scene, the first time the map opens (it takes a moment: in the background).
    const Terrain* terrain = &terrain_->terrain();
    const MapProjection projection = map_projections(terrain->body().shape.kind()).front();
    const double aspect = map_aspect(*terrain, projection);
    int width = kWorldMapSize, height = kWorldMapSize;
    if (aspect >= 1.0)
        height = std::max(1, int(std::lround(kWorldMapSize / aspect)));
    else
        width = std::max(1, int(std::lround(kWorldMapSize * aspect)));
    world_map_pixels_.clear();
    world_map_job_ =
        WorldMapJob{scene_.id, width, height,
                    std::async(std::launch::async, [terrain, width, height, projection] {
                        return world_map(*terrain, width, height, projection);
                    })};
}

Game::WorldMapView Game::world_map_view() const {
    WorldMapView m;
    m.open = world_map_open_;
    m.heading = heading();
    const glm::dvec3 here = player_position();
    // Everything it marks: the scene's exits and what scripts marked.
    struct Place {
        std::string kind, label;
        glm::dvec3 at;
    };
    std::vector<Place> places;
    for (const entt::entity e : scene_.registry.view<const SceneExit>()) {
        const EntityInfo* info = scene_.registry.try_get<EntityInfo>(e);
        places.push_back(
            {"exit", info ? info->name : std::string(), glm::dvec3(scene_.world_matrix(e)[3])});
    }
    if (!scene_.registry.view<const Portal>().empty()) {  // (by the names the player gave)
        std::map<std::string, std::string> names;
        for (const PortalPlace& p : portals()) names[p.id] = p.name;
        for (const entt::entity e : scene_.registry.view<const Portal, const EntityInfo>()) {
            const std::string& id = scene_.registry.get<EntityInfo>(e).id;
            places.push_back({"portal", names.contains(id) ? names[id] : id,
                              glm::dvec3(scene_.world_matrix(e)[3])});
        }
    }
    if (!hud_.marks.empty()) {
        for (const entt::entity e : scene_.registry.view<const EntityInfo>()) {
            const auto it = hud_.marks.find(scene_.registry.get<EntityInfo>(e).id);
            if (it != hud_.marks.end())
                places.push_back({"mark", it->second, glm::dvec3(scene_.world_matrix(e)[3])});
        }
    }
    if (terrain_) {
        const Terrain& t = terrain_->terrain();
        const MapProjection projection = map_projections(t.body().shape.kind()).front();
        m.aspect = map_aspect(t, projection);
        const bool made = world_map_scene_ == scene_.id && !world_map_pixels_.empty();
        m.ready = made;
        if (made) {
            m.pixels = &world_map_pixels_;
            m.width = world_map_width_;
            m.height = world_map_height_;
            m.version = world_map_version_;
        }
        m.player = world_map_point(t.body().surface(here), projection);
        for (const Place& p : places)
            m.marks.push_back(
                {p.kind, p.label, world_map_point(t.body().surface(p.at), projection)});
        return m;
    }
    // No terrain: a square of flat ground round the player and every mark (x east, -z north),
    // at least 100 m across.
    m.ready = true;
    glm::dvec2 lo(here.x, here.z), hi = lo;
    for (const Place& p : places) {
        lo = glm::min(lo, glm::dvec2(p.at.x, p.at.z));
        hi = glm::max(hi, glm::dvec2(p.at.x, p.at.z));
    }
    const double side = std::max(100.0, std::max(hi.x - lo.x, hi.y - lo.y) * 1.25);
    const glm::dvec2 corner = (lo + hi) * 0.5 - glm::dvec2(side * 0.5);
    const auto share = [&](const glm::dvec3& p) {
        return glm::dvec2((p.x - corner.x) / side, (p.z - corner.y) / side);
    };
    m.player = share(here);
    for (const Place& p : places) m.marks.push_back({p.kind, p.label, share(p.at)});
    return m;
}

glm::dvec2 Game::minimap_offset() const {
    return east_north(bearing_at(scene_.settings.body, minimap_.centre), minimap_.centre,
                      player_position());
}

std::vector<Game::MapMark> Game::map_marks(double radius) const {
    std::vector<MapMark> out;
    const glm::dvec3 here = player_position();
    const Bearing b = bearing_at(scene_.settings.body, here);
    const auto place = [&](entt::entity e, std::string kind, std::string label) {
        const glm::dvec3 at(scene_.world_matrix(e)[3]);
        const glm::dvec2 en = east_north(b, here, at);
        if (glm::length(en) > radius) return;
        out.push_back({std::move(kind), std::move(label), en.x, en.y});
    };
    for (const entt::entity e : scene_.registry.view<const SceneExit>()) place(e, "exit", "");
    for (const entt::entity e : scene_.registry.view<const Portal>()) place(e, "portal", "");
    if (!hud_.marks.empty()) {
        for (const entt::entity e : scene_.registry.view<const EntityInfo>()) {
            const auto it = hud_.marks.find(scene_.registry.get<EntityInfo>(e).id);
            if (it != hud_.marks.end()) place(e, "mark", it->second);
        }
    }
    return out;
}

void Game::set_game_settings(const nlohmann::json& settings) {
    const bool was = menu_music_on_;
    if (was && music_) music_->release();  // (whatever plays next is chosen again)
    menu_music_on_ = false;
    settings_ = game_settings_from_json(settings.dump());
    attach_design();  // (the default fonts)
    if (music_) music_->reserve(settings_.menu_music);
    use_difficulty();
}

void Game::use_difficulty() {
    difficulty_ = settings_.difficulty_for(world_ ? world_->info().difficulty : std::string());
    stats_.set_drain_scale(difficulty_.survival_scale);
}

std::optional<double> Game::damage(const std::string& stat, double amount) {
    return stats_.add(stat, -amount * difficulty_.damage_taken);
}

const ScreenDef* Game::screen_for(const std::string& role) const {
    for (const ScreenDef& s : scene_.screens)
        if (s.role == role) return &s;
    return nullptr;
}

ScreenDef Game::portal_screen() const {
    const ScreenDef* own = screen_for("portal");
    ScreenDef screen = own ? *own : default_portal_screen();
    screen.design = design_;  // (Midgard's own isn't one of the scene's screens: no design yet)
    screen.fonts = default_fonts();
    if (own) {
        localise(screen, own->id);
    } else {  // (Midgard's own: its words are the engine's)
        for (ScreenElement& e : screen.elements) {
            if (e.english.empty()) e.english = e.text;
            if (e.id == "title" || e.id == "rename" || e.id == "travel" || e.id == "close")
                e.text = tr("engine.portal." + e.id);
        }
    }
    return screen;
}

bool Game::menu() {
    // Back from the menu on top (not the title, nor game over: they lead on by their buttons).
    for (auto it = hud_.screens().rbegin(); it != hud_.screens().rend(); ++it) {
        const ScreenDef* s = screen(*it);
        if (!s || !s->modal) continue;
        if (s->role == "title" || s->role == "game_over") return true;  // (nothing: theirs)
        rebinding_.clear();
        hud_.hide_screen(*it);
        return true;
    }
    if (const ScreenDef* pause = screen_for("pause")) {
        hud_.show_screen(pause->id);
        return true;
    }
    return false;
}

void Game::respawn() {
    dead_ = false;
    if (const ScreenDef* over = screen_for("game_over")) hud_.hide_screen(over->id);
    stats_.reset_all();
    const entt::entity player = camera_ ? camera_->player() : entt::null;
    if (player == entt::null || !scene_.registry.valid(player) || !respawn_at_) return;
    Transform& t = scene_.registry.get<Transform>(player);
    t.position = respawn_at_->position;
    t.rotation = respawn_at_->rotation;
    if (physics::Character* c = physics_->character()) c->set_position(respawn_at_->position);
}

std::string Game::key_chosen(const std::string& key) {
    const auto slot = control_slot(rebinding_);
    return slot && control_chosen(key) ? slot->action : std::string();
}

namespace {
// The profile's object for a device's controls: "keys" (the keyboard's), "pads" (gamepads').
const char* profile_group(const std::string& device) {
    return device == "gamepad" ? "pads" : "keys";
}
}  // namespace

std::string Game::rebinding_device() const {
    const auto slot = control_slot(rebinding_);
    return slot ? slot->device : std::string();
}

std::string Game::control_of(const ControlSlot& slot) const {
    const auto group = profile_.other.find(profile_group(slot.device));
    if (group != profile_.other.end() && group->is_object()) {
        const auto it = group->find(slot_key(slot));
        if (it != group->end() && it->is_string()) return it->get<std::string>();
    }
    if (!input_cache_) input_cache_ = input_map();  // (read once)
    return input_cache_->control(slot.action, slot.device, slot.sign);
}

bool Game::control_chosen(const std::string& control) {
    const auto slot = control_slot(std::exchange(rebinding_, {}));
    if (!slot || control.empty()) return false;
    if (!input_cache_) input_cache_ = input_map();
    const std::string before = control_of(*slot);
    if (before == control) return false;
    // Another slot with it, counting at the same time: it takes this one's old control.
    const std::string& mine = input_cache_->context(slot->action);
    for (const ControlSlot& other : input_cache_->rebindable_slots()) {
        if (other.device != slot->device ||
            (other.action == slot->action && other.sign == slot->sign))
            continue;
        const std::string& theirs = input_cache_->context(other.action);
        const bool overlap = mine == theirs || mine == kAlwaysContext || theirs == kAlwaysContext;
        if (overlap && control_of(other) == control)
            profile_.other[profile_group(other.device)][slot_key(other)] = before;
    }
    profile_.other[profile_group(slot->device)][slot_key(*slot)] = control;
    controls_changed_ = true;
    save_settings();
    return true;
}

std::vector<Game::PlayerControl> Game::player_controls() const {
    std::vector<PlayerControl> out;
    for (const char* device : {"keyboard", "gamepad"}) {
        const auto group = profile_.other.find(profile_group(device));
        if (group == profile_.other.end() || !group->is_object()) continue;
        for (const auto& [key, control] : group->items()) {
            const auto slot =
                control_slot(std::string(device == std::string("gamepad") ? "pad:" : "key:") + key);
            if (slot && control.is_string() && !control.get<std::string>().empty())
                out.push_back({*slot, control.get<std::string>()});
        }
    }
    return out;
}

std::map<std::string, std::string> Game::player_keys() const {
    std::map<std::string, std::string> out;
    for (const PlayerControl& c : player_controls())
        if (c.slot.device == "keyboard" && c.slot.sign == 0) out[c.slot.action] = c.control;
    return out;
}

std::string Game::action_name(const std::string& action) const {
    if (!input_cache_) input_cache_ = input_map();
    const std::string& english = input_cache_->info(action).name;
    return translated("action." + action, english.empty() ? action : english);
}

TouchLayout Game::touch_layout() const {
    TouchLayout layout = settings_.touch;
    for (TouchButton& b : layout.buttons) b.label = translated("touch." + b.id, b.label);
    return layout;
}

std::string Game::prompt(const std::string& action) const {
    if (!input_cache_) input_cache_ = input_map();
    const InputMap& m = *input_cache_;
    const std::string name = action_name(action);
    std::string control;
    if (input_device_ == "gamepad") {
        control = control_of({"gamepad", action, 0});
        return control.empty() ? name : control_label("gamepad", control);
    }
    if (input_device_ == "touch") {
        control = m.control(action, "touch");
        for (const TouchButton& b : touch_layout().buttons)
            if (b.id == control) return b.label;
        return name;
    }
    control = control_of({"keyboard", action, 0});
    if (!control.empty()) return control_label("keyboard", control);
    control = m.control(action, "mouse");
    return control.empty() ? name : control_label("mouse", control);
}

std::string Game::expand_prompts(const std::string& text) const {
    if (text.find('{') == std::string::npos) return text;
    if (!input_cache_) input_cache_ = input_map();
    std::string out;
    size_t at = 0;
    while (at < text.size()) {
        const size_t open = text.find('{', at);
        if (open == std::string::npos) break;
        const size_t close = text.find('}', open + 1);
        if (close == std::string::npos) break;
        const std::string action = text.substr(open + 1, close - open - 1);
        out += text.substr(at, open - at);
        out += input_cache_->knows(action) ? prompt(action) : text.substr(open, close - open + 1);
        at = close + 1;
    }
    return out + text.substr(at);
}

void Game::set_screen_text(const std::string& screen, const std::string& element,
                           const std::string& text) {
    written_texts_[screen + "/" + element] = text;
    hud_.texts[screen + "/" + element] = expand_prompts(text);
}

void Game::set_window_mode(const std::string& mode) {
    if (mode != "fullscreen" && mode != "windowed") return;
    const auto it = profile_.other.find("window");
    if (it != profile_.other.end() && *it == mode) return;
    profile_.other["window"] = mode;
    save_settings();
}

void Game::reset_controls() {
    profile_.other.erase("keys");
    profile_.other.erase("pads");
    rebinding_.clear();
    controls_changed_ = true;
    save_settings();
}

bool Game::vsync() const {
    const auto it = profile_.other.find("vsync");
    return it == profile_.other.end() || !it->is_boolean() || it->get<bool>();
}

void Game::set_vsync(bool on) {
    if (vsync() == on) return;
    profile_.other["vsync"] = on;
    save_settings();
}

double Game::player_volume(const std::string& bus) const {
    const auto volumes = profile_.other.find("volumes");
    if (volumes == profile_.other.end() || !volumes->is_object()) return 1.0;
    const auto v = volumes->find(bus);
    return v != volumes->end() && v->is_number() ? std::clamp(v->get<double>(), 0.0, 1.0) : 1.0;
}

void Game::set_player_volume(const std::string& bus, double volume) {
    profile_.other["volumes"][bus] = std::clamp(volume, 0.0, 1.0);
    apply_volumes();
    save_settings();
}

// The mixer's volumes: the designer's mix (the Audio panel's) times the player's settings.
void Game::apply_volumes() {
    if (!mixer_) return;
    for (const std::string& name : screen_buses()) {
        const auto bus = audio::bus_from_name(name);
        if (!bus) continue;
        double designed = 1.0;
        if (const auto it = scene_.bus_volumes.find(name); it != scene_.bus_volumes.end())
            designed = it->second;
        mixer_->set_volume(*bus, float(designed * player_volume(name)));
    }
}

void Game::save_settings() {
    if (profile_file_.empty()) return;
    try {
        profile_.save(profile_file_);
    } catch (const std::exception&) {  // (a setting that can't be kept still holds now)
    }
}

// Each update: the player dying (its game over screen's stat run out), where it arrived, and
// the settings the shown screens' sliders and key buttons show.
void Game::update_screens() {
    const entt::entity player = camera_ ? camera_->player() : entt::null;
    if (!respawn_at_ && player != entt::null && scene_.registry.valid(player) && !arriving()) {
        const Transform& t = scene_.registry.get<Transform>(player);
        respawn_at_ = Place{t.position, t.rotation};
    }
    if (const ScreenDef* over = screen_for("game_over"); over && !dead_) {
        const stats::StatDef* d = stats_.find(over->stat);
        const auto v = d ? stats_.get(d->id) : std::nullopt;
        if (v && *v <= d->min) {
            dead_ = true;
            hud_.show_screen(over->id);
        }
    }
    // The menu music: while a menu shows (one that doesn't keep it off), over the scene's.
    bool menu = false;
    for (const std::string& id : hud_.screens())
        if (const ScreenDef* s = screen(id); s && s->modal && s->music) menu = true;
    if (music_ && !settings_.menu_music.empty()) {
        if (menu && !menu_music_on_) menu_music_on_ = music_->force(settings_.menu_music);
        if (!menu && menu_music_on_) {
            music_->release();
            menu_music_on_ = false;
        }
    }
    for (const std::string& id : hud_.screens()) {
        const ScreenDef* s = screen(id);
        if (!s) continue;
        for (const ScreenElement& e : s->elements) {
            if (e.binds.starts_with("volume:")) {
                hud_.values[id + "/" + e.id] = player_volume(e.binds.substr(7));
            } else if (e.binds == "video:vsync") {
                hud_.values[id + "/" + e.id] = vsync() ? 1.0 : 0.0;
            } else if (const std::string k = id + "/" + e.id;
                       e.binds.empty() &&
                       (written_texts_.contains(k) || e.text.find('{') != std::string::npos)) {
                // Prompts in its text: the controls for the device in use, as it changes.
                const auto w = written_texts_.find(k);
                hud_.texts[k] = expand_prompts(w != written_texts_.end() ? w->second : e.text);
            } else if (const auto slot = control_slot(e.binds)) {
                if (rebinding_ == e.binds) {  // (just that: it fits a narrow button)
                    hud_.texts[id + "/" + e.id] =
                        slot->device == "gamepad" ? "Press a button" : "Press a key";
                    continue;
                }
                const std::string control = control_of(*slot);
                hud_.texts[id + "/" + e.id] =
                    e.text + ": " +
                    (control.empty() ? "(none)" : control_label(slot->device, control));
            }
        }
    }
}

void Game::set_design_data(const std::string& json) {
    if (design_ && json == design_json_) return;  // (the editor sends it with every change)
    design_.reset();
    design_json_.clear();
    if (!json.empty()) {
        try {
            design_ = std::make_shared<const Design>(design_from_json(json));
        } catch (const std::exception& e) {
            throw SceneError(std::string("interface design: ") + e.what());
        }
        design_json_ = json;
    }
    attach_design();
}

void Game::attach_design() {
    for (ScreenDef& s : scene_.screens) {
        s.design = design_;
        s.fonts = default_fonts();
        localise(s, s.id);
    }
}

void Game::localise(ScreenDef& s, const std::string& key_of) const {
    // The text as the designer wrote it stays in `english`; a language's replaces it by key.
    for (ScreenElement& e : s.elements) {
        if (e.english.empty()) e.english = e.text;
        if (!e.english.empty()) e.text = translated("screen." + key_of + "." + e.id, e.english);
    }
}

const ScreenDef* Game::screen(const std::string& id) const {
    for (const ScreenDef& s : scene_.screens)
        if (s.id == id) return &s;
    return nullptr;
}

void Game::set_screen_data(const nlohmann::json& rows) {
    std::vector<ScreenDef> screens;
    try {
        for (const nlohmann::json& r : rows)
            screens.push_back(screen_from_json(r.at("id"), r.value("name", ""),
                                               r.value("screen", nlohmann::json::object()).dump()));
    } catch (const std::exception& e) {
        throw SceneError(std::string("screens: ") + e.what());
    }
    scene_.screens = std::move(screens);
    attach_design();
    for (const std::string& id : std::vector(hud_.screens()))
        if (!screen(id)) hud_.hide_screen(id);
}

bool Game::ui_click(const std::string& screen_id, const std::string& element) {
    const ScreenDef* s = screen(screen_id);
    const ScreenElement* e = s ? s->find(element) : nullptr;
    hud_.post({screen_id, element, "click", 0.0});
    if (!e) return false;
    if (control_slot(e->binds)) rebinding_ = e->binds;  // (the next key or button)
    if (e->action == "reset_controls") reset_controls();
    if (e->action == "respawn") respawn();
    if (e->action == "close") hud_.hide_screen(screen_id);
    // (Opening another puts it on top: closing that one comes back to this, as Settings goes
    // back to the pause menu.)
    if (e->action == "open" && screen(e->target)) hud_.show_screen(e->target);
    if (menu_action(*s, *e) || e->action != "none") fill_menus();
    return e->action == "quit";
}

void Game::ui_change(const std::string& screen_id, const std::string& element, double value) {
    hud_.post({screen_id, element, "change", value});
    if (const ScreenDef* bound = screen(screen_id))
        if (const ScreenElement* b = bound->find(element); b && b->binds.starts_with("volume:"))
            set_player_volume(b->binds.substr(7), value);
        else if (b && b->binds == "video:vsync")
            set_vsync(value != 0.0);
    // An option chosen: the others in its group aren't.
    const ScreenDef* s = screen(screen_id);
    const ScreenElement* e = s ? s->find(element) : nullptr;
    if (e && e->kind == "option" && value != 0.0)
        for (const ScreenElement& other : s->elements)
            if (other.kind == "option" && other.group == e->group && other.id != e->id)
                hud_.values[screen_id + "/" + other.id] = 0.0;
    if (e && e->binds == "world:size") fill_menu(*s, false);  // (the size it says)
}

void Game::ui_text(const std::string& screen_id, const std::string& element,
                   const std::string& text) {
    hud_.post({screen_id, element, "text", 0.0, text});
}

void Game::ui_select(const std::string& screen_id, const std::string& element,
                     const std::string& row) {
    hud_.post({screen_id, element, "select", 0.0, row});
    armed_.clear();
    const ScreenDef* s = screen(screen_id);
    const ScreenElement* e = s ? s->find(element) : nullptr;
    if (e) show_chosen(*s, *e, row);
}

void Game::show_chosen(const ScreenDef& screen_def, const ScreenElement& list,
                       const std::string& row) {
    const ScreenDef* s = &screen_def;
    const ScreenElement* e = &list;
    // A world or a character chosen: its name (and description) in the fields, to rename.
    const auto put = [&](const std::string& binds, const std::string& text) {
        for (const ScreenElement& f : s->elements)
            if (f.binds == binds) hud_.texts[s->id + "/" + f.id] = text;
    };
    if (e->binds == "worlds:list")
        for (const WorldEntry& w : worlds())
            if (w.info.id == row) {
                put("world:name", w.info.name);
                put("world:description", w.info.description);
            }
    if (e->binds == "characters:list")
        for (const CharacterInfo& c : player_characters())
            if (c.id == row) put("character:name", c.name);
    if (e->binds == "saves:list") show_slot(*s, row, true);
}

std::vector<std::uint8_t> Game::slot_thumbnail(const std::string& id) const {
    if (!world_) return {};
    const auto slot = save_slots::find(world_->folder(), id);
    if (!slot || !slot->info.has_thumbnail) return {};
    std::ifstream in(save_slots::thumbnail(*slot), std::ios::binary);
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)),
                                     std::istreambuf_iterator<char>());
}

std::string Game::scene_title(const std::string& scene) const {
    std::string title;
    sqlite3* db = nullptr;
    const std::u8string u8 = (package_.root / package_.manifest.database).u8string();
    if (sqlite3_open_v2(std::string(u8.begin(), u8.end()).c_str(), &db, SQLITE_OPEN_READONLY,
                        nullptr) == SQLITE_OK) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT name_key FROM scene WHERE id = ?", -1, &st, nullptr) ==
            SQLITE_OK) {
            sqlite3_bind_text(st, 1, scene.c_str(), -1, SQLITE_TRANSIENT);
            if (sqlite3_step(st) == SQLITE_ROW)
                if (const auto* t = sqlite3_column_text(st, 0))
                    title = text(reinterpret_cast<const char*>(t));
            sqlite3_finalize(st);
        }
    }
    sqlite3_close(db);
    return title.empty() ? scene : title;
}

namespace {

// UTC fields as a time_t (the calendar maths of timegm, which Windows spells _mkgmtime).
std::time_t utc_to_time(std::tm tm) {
#ifdef _WIN32
    return _mkgmtime(&tm);
#else
    return timegm(&tm);
#endif
}

// A time as the computer's time zone has it (daylight saving included), or at a fixed offset.
std::tm local_fields(std::time_t t, std::optional<int> utc_offset_minutes) {
    std::tm out{};
    if (utc_offset_minutes) t += std::time_t(*utc_offset_minutes) * 60;
#ifdef _WIN32
    if (utc_offset_minutes)
        gmtime_s(&out, &t);
    else
        localtime_s(&out, &t);
#else
    if (utc_offset_minutes)
        gmtime_r(&t, &out);
    else
        localtime_r(&t, &out);
#endif
    return out;
}

}  // namespace

std::string Game::when_text(const std::string& iso) const {
    const auto digits = [&](size_t at, size_t n) {
        int v = 0;
        for (size_t i = at; i < at + n; ++i) {
            if (i >= iso.size() || iso[i] < '0' || iso[i] > '9') return -1;
            v = v * 10 + (iso[i] - '0');
        }
        return v;
    };
    int year = digits(0, 4), month = digits(5, 2), day = digits(8, 2), hour = digits(11, 2),
        minute = digits(14, 2);
    if (std::min({year, month, day, hour, minute}) < 0) {  // (not a time we know: as it is)
        std::string raw = iso.substr(0, 16);
        if (raw.size() > 10 && raw[10] == 'T') raw[10] = ' ';
        return raw;
    }
    {  // (the save's time is UTC: the player reads it in their own)
        std::tm tm{};
        tm.tm_year = year - 1900;
        tm.tm_mon = month - 1;
        tm.tm_mday = day;
        tm.tm_hour = hour;
        tm.tm_min = minute;
        const std::time_t t = utc_to_time(tm);
        if (t != std::time_t(-1)) {
            const std::tm local = local_fields(t, utc_offset_);
            year = local.tm_year + 1900;
            month = local.tm_mon + 1;
            day = local.tm_mday;
            hour = local.tm_hour;
            minute = local.tm_min;
        }
    }
    const auto two = [](int v) { return std::string(v < 10 ? "0" : "") + std::to_string(v); };
    return tr("engine.saves.when", {{"year", std::to_string(year)},
                                    {"month", two(month)},
                                    {"day", two(day)},
                                    {"hour", two(hour)},
                                    {"minute", two(minute)},
                                    {"hour12", std::to_string(hour % 12 == 0 ? 12 : hour % 12)},
                                    {"ampm", hour < 12 ? "am" : "pm"}});
}

void Game::show_slot(const ScreenDef& s, const std::string& row, bool with_name) {
    std::string details, picture;
    std::string name;
    bool found = false;
    if (world_ && !row.empty())
        if (const auto slot = save_slots::find(world_->folder(), row)) {
            found = true;
            const save_slots::SlotInfo& i = slot->info;
            name = i.name;
            const long minutes = long(i.seconds_played / 60.0);
            const std::string played =
                minutes >= 60
                    ? tr("engine.saves.played_hours", {{"hours", std::to_string(minutes / 60)},
                                                       {"minutes", std::to_string(minutes % 60)}})
                    : tr("engine.saves.played_minutes", {{"minutes", std::to_string(minutes)}});
            details = tr("engine.saves.details", {{"when", when_text(i.saved)},
                                                  {"played", played},
                                                  {"place", scene_title(i.scene)}});
            if (!i.character_name.empty()) details += "  ·  " + i.character_name;
            if (i.format > settings_.saves.format)
                details += "  ·  " + tr("engine.saves.newer_details");
            if (i.has_thumbnail) picture = i.id + "@" + std::to_string(i.seq);
        }
    if (!found && damaged_slots_ > 0)
        details = tr(damaged_slots_ == 1 ? "engine.saves.damaged_one" : "engine.saves.damaged_many",
                     {{"count", std::to_string(damaged_slots_)}});
    for (const ScreenElement& f : s.elements) {
        if (f.binds == "save:details") hud_.texts[s.id + "/" + f.id] = details;
        if (f.binds == "save:thumbnail") hud_.texts[s.id + "/" + f.id] = picture;
        if (with_name && f.binds == "save:name") hud_.texts[s.id + "/" + f.id] = name;
    }
}

namespace {

std::string size_text(double metres) {
    char out[32];
    if (metres >= 10000.0)
        std::snprintf(out, sizeof(out), "%.0f km", metres / 1000.0);
    else if (metres >= 1000.0)
        std::snprintf(out, sizeof(out), "%.1f km", metres / 1000.0);
    else
        std::snprintf(out, sizeof(out), "%.0f m", metres);
    return out;
}

// A seed from what the player typed: a number as it is, else the words made into one.
std::uint64_t seed_of_text(const std::string& text) {
    std::string t;
    for (const char c : text)
        if (!std::isspace(static_cast<unsigned char>(c))) t += c;
    if (!t.empty() && std::all_of(t.begin(), t.end(), [](char c) { return c >= '0' && c <= '9'; }))
        try {
            return std::stoull(t);
        } catch (const std::exception&) {
        }
    std::uint64_t h = 1469598103934665603ull;  // (FNV-1a)
    for (const char c : text) h = (h ^ static_cast<unsigned char>(c)) * 1099511628211ull;
    return h;
}

std::uint64_t random_seed() {
    std::random_device rd;
    return ((std::uint64_t(rd()) << 32) ^ rd()) % 1000000000ull;  // (short enough to share)
}

}  // namespace

std::string Game::shape_label(const std::string& shape) const {
    return tr(shape.empty() ? "engine.shape.own" : "engine.shape." + shape);
}

void Game::fill_menus() {
    const std::vector<std::string>& shown = hud_.screens();
    for (const std::string& id : shown)
        if (const ScreenDef* s = screen(id))
            fill_menu(*s,
                      std::find(menus_seen_.begin(), menus_seen_.end(), id) == menus_seen_.end());
    menus_seen_ = shown;
}

void Game::fill_menu(const ScreenDef& s, bool fresh) {
    const auto at = [&](const ScreenElement& e) { return s.id + "/" + e.id; };
    const NewWorldOptions& allowed = settings_.new_world;
    const double least = allowed.size_min.value_or(1000.0);
    const double most = std::max(least, allowed.size_max.value_or(20000.0));
    for (const ScreenElement& e : s.elements) {
        // (the buttons that save: greyed where the game doesn't let the player)
        if (e.action == "quicksave")
            hud_.enabled[at(e)] = e.enabled && world_ && settings_.saves.quicksave;
        if (e.action == "save_slot")
            hud_.enabled[at(e)] = e.enabled && world_ && settings_.saves.manual_slots > 0;
        if (e.binds.empty() || e.binds.starts_with("portal:")) continue;
        const std::string k = at(e);
        // (a list keeps its chosen row while it's still there; else the first, or the one
        // being played)
        const auto choose = [&](std::vector<hud::ListRow> rows, const std::string& otherwise) {
            std::string& chosen = hud_.selected[k];
            const auto has = [&](const std::string& id) {
                return std::any_of(rows.begin(), rows.end(),
                                   [&](const hud::ListRow& r) { return r.id == id; });
            };
            if (fresh || !has(chosen)) chosen = has(otherwise) ? otherwise : std::string();
            if (chosen.empty() && !rows.empty()) chosen = rows.front().id;
            hud_.lists[k] = std::move(rows);
            return chosen;
        };
        if (e.binds == "worlds:list") {
            std::vector<hud::ListRow> rows;
            for (const WorldEntry& w : worlds()) {
                std::string text = w.info.name;
                if (!settings_.difficulties.empty())
                    text += "  ·  " + difficulty_name(settings_.difficulty_for(w.info.difficulty));
                if (world_ && world_->info().id == w.info.id)
                    text += "  ·  " + tr("engine.worlds.playing_suffix");
                rows.push_back({w.info.id, text});
            }
            const std::string chosen = choose(std::move(rows), world_ ? world_->info().id : "");
            if (fresh) show_chosen(s, e, chosen);  // (its name in the fields)
        } else if (e.binds == "languages:list") {
            std::vector<hud::ListRow> rows = {{"en", "English"}};
            for (const language_pack::Info& i : languages()) rows.push_back({i.code, i.name});
            choose(std::move(rows), language_code_.empty() ? "en" : language_code_);
        } else if (e.binds == "saves:list") {
            std::vector<hud::ListRow> rows;
            std::vector<std::string> problems;
            if (world_)
                for (const save_slots::Slot& slot : save_slots::list(world_->folder(), &problems)) {
                    const save_slots::SlotInfo& i = slot.info;
                    rows.push_back({i.id, i.name + "  ·  " + when_text(i.saved) +
                                              (i.format > settings_.saves.format
                                                   ? "  ·  " + tr("engine.saves.newer_game_mark")
                                                   : std::string())});
                }
            damaged_slots_ = int(problems.size());
            const std::string chosen = choose(std::move(rows), "");
            show_slot(s, chosen, fresh);
        } else if (e.binds == "characters:list") {
            std::vector<hud::ListRow> rows;
            for (const CharacterInfo& c : player_characters())
                rows.push_back({c.id, character_ && character_->id == c.id
                                          ? c.name + "  ·  " + tr("engine.worlds.playing_suffix")
                                          : c.name});
            const std::string chosen = choose(std::move(rows), character_ ? character_->id : "");
            if (fresh) show_chosen(s, e, chosen);
        } else if (e.binds == "world:shapes") {
            // (no home world, a scene a new game starts in without a World Type: nothing to
            // choose, the game's own)
            std::vector<hud::ListRow> rows;
            if (allowed.shapes.empty() || home_type_.empty())
                rows.push_back({"", tr("engine.shape.own")});
            if (!home_type_.empty())
                for (const std::string& shape : allowed.shapes)
                    rows.push_back({shape, shape_label(shape)});
            choose(std::move(rows), "");
        } else if (e.binds == "world:difficulties") {
            std::vector<hud::ListRow> rows;
            for (const Difficulty& d : settings_.difficulties)
                rows.push_back({d.id, difficulty_name(d)});
            if (rows.empty()) rows.push_back({"", "Normal"});
            choose(std::move(rows),
                   settings_.difficulties.empty() ? "" : settings_.difficulty_for("").id);
        } else if (fresh && e.binds == "world:seed") {
            hud_.texts[k] = allowed.seed ? std::to_string(random_seed()) : std::string();
            hud_.enabled[k] = allowed.seed;
        } else if (fresh && e.binds == "world:name" && s.role == "new_world") {
            hud_.texts[k] = "New World";
        } else if (fresh && e.binds == "world:description" && s.role == "new_world") {
            hud_.texts[k] = "";
        } else if (e.binds == "world:size" && e.kind == "slider") {
            if (fresh) hud_.values[k] = (e.min + e.max) * 0.5;
            hud_.enabled[k] = !home_type_.empty();  // (greyed: no home world to size)
        } else if (e.binds == "world:size" && e.kind == "text" && home_type_.empty()) {
            hud_.texts[k] = tr("engine.worlds.fixed_size");
        } else if (e.binds == "world:size" && e.kind == "text") {
            double share = 0.5;
            for (const ScreenElement& slider : s.elements)
                if (slider.kind == "slider" && slider.binds == "world:size") {
                    const auto v = hud_.values.find(at(slider));
                    const double value = v == hud_.values.end() ? slider.value : v->second;
                    share = (value - slider.min) / (slider.max - slider.min);
                }
            hud_.texts[k] = size_text(std::round((least + share * (most - least)) / 100.0) * 100.0);
        } else if (e.binds == "characters:current") {
            hud_.texts[k] = character_
                                ? tr("engine.characters.playing_as", {{"name", character_->name}})
                                : tr("engine.characters.none");
        } else if (fresh && e.binds.ends_with(":said")) {
            hud_.texts[k] = "";
        }
    }
}

void Game::close_menus() {
    const std::vector<std::string> shown = hud_.screens();
    for (const std::string& id : shown)
        if (const ScreenDef* s = screen(id))
            if (s->role == "title" || s->role == "worlds" || s->role == "new_world" ||
                s->role == "characters")
                hud_.hide_screen(id);
}

bool Game::menu_action(const ScreenDef& s, const ScreenElement& button) {
    const std::string& action = button.action;
    const auto bound = [&](const std::string& binds) -> const ScreenElement* {
        for (const ScreenElement& e : s.elements)
            if (e.binds == binds) return &e;
        return nullptr;
    };
    const auto text = [&](const std::string& binds) {
        const ScreenElement* e = bound(binds);
        if (!e) return std::string();
        const auto t = hud_.texts.find(s.id + "/" + e->id);
        return t == hud_.texts.end() ? e->text : t->second;
    };
    const auto chosen = [&](const std::string& binds) {
        const ScreenElement* e = bound(binds);
        if (!e) return std::string();
        const auto c = hud_.selected.find(s.id + "/" + e->id);
        return c == hud_.selected.end() ? std::string() : c->second;
    };
    const auto say = [&](const std::string& words) {
        for (const ScreenElement& e : s.elements)
            if (e.kind == "text" && e.binds.ends_with(":said"))
                hud_.texts[s.id + "/" + e.id] = words;
    };
    const std::string asked = std::exchange(armed_, std::string());
    try {
        if (action == "play_world" || action == "rename_world" || action == "delete_world") {
            const std::string id = chosen("worlds:list");
            std::string name;
            for (const WorldEntry& w : worlds())
                if (w.info.id == id) name = w.info.name;
            if (name.empty() && action == "play_world" && worlds().empty()) {
                close_menus();  // (no worlds kept, as in tests: the game as it is)
                return true;
            }
            if (name.empty()) {
                say(tr("engine.worlds.choose_first"));
                return true;
            }
            const bool playing = world_ && world_->info().id == id;
            if (action == "play_world") {
                if (!playing) play_world(id);
                close_menus();
            } else if (action == "rename_world") {
                std::string about;  // (kept, without a description field on the screen)
                for (const WorldEntry& w : worlds())
                    if (w.info.id == id) about = w.info.description;
                rename_world(id, text("world:name"),
                             bound("world:description") ? text("world:description") : about);
                say(tr("engine.worlds.renamed"));
            } else if (playing) {
                say(tr("engine.worlds.playing_now"));
            } else if (asked != "world:" + id) {
                armed_ = "world:" + id;
                say(tr("engine.worlds.delete_again", {{"name", name}}));
            } else {
                delete_world(id);
                say(tr("engine.worlds.deleted", {{"name", name}}));
            }
            return true;
        }
        if (action == "create_world") {
            WorldInfo wanted;
            wanted.name = text("world:name");
            wanted.description = text("world:description");
            wanted.difficulty = chosen("world:difficulties");
            WorldHome home;
            const std::string seed = text("world:seed");
            home.seed =
                settings_.new_world.seed && !seed.empty() ? seed_of_text(seed) : random_seed();
            home.shape = chosen("world:shapes");
            if (const ScreenElement* slider = bound("world:size");
                slider && slider->kind == "slider" && !home_type_.empty()) {
                const auto v = hud_.values.find(s.id + "/" + slider->id);
                const double value = v == hud_.values.end() ? slider->value : v->second;
                const double share = (value - slider->min) / (slider->max - slider->min);
                const double least = settings_.new_world.size_min.value_or(1000.0);
                const double most = std::max(least, settings_.new_world.size_max.value_or(20000.0));
                home.size = std::round((least + share * (most - least)) / 100.0) * 100.0;
            }
            wanted.home = home;
            if (wanted.name.empty()) wanted.name = "World";
            play_world(create_world(std::move(wanted)));
            close_menus();
            return true;
        }
        if (action == "set_language") {
            const std::string code = chosen("languages:list");
            if (code.empty()) {
                say(tr("engine.language.choose_first"));
            } else if (set_language(code == "en" ? std::string() : code)) {
                std::string name = "English";
                for (const language_pack::Info& i : languages())
                    if (i.code == code) name = i.name;
                say(tr("engine.language.changed", {{"name", name}}));
            } else {
                say(language_problems_.empty() ? std::string() : language_problems_.front());
            }
            return true;
        }
        if (action == "export_strings") {
            try {
                say(tr("engine.language.exported", {{"path", export_strings().string()}}));
            } catch (const std::exception& ex) {
                say(tr("engine.language.export_failed", {{"why", ex.what()}}));
            }
            return true;
        }
        if (action == "quicksave") {
            const std::string id = quicksave();
            say(id.empty() ? tr("engine.saves.couldnt_save", {{"why", save_error_}})
                           : tr("engine.saves.quicksaved"));
            return true;
        }
        if (action == "save_slot" || action == "load_slot" || action == "delete_slot") {
            const std::string id = chosen("saves:list");
            std::optional<save_slots::Slot> slot;
            if (world_ && !id.empty()) slot = save_slots::find(world_->folder(), id);
            if (action == "save_slot") {
                // (over the chosen manual slot when the name is empty or its own; else a new one)
                const std::string name = text("save:name");
                const bool over = slot && slot->info.kind == save_slots::Kind::Manual &&
                                  (name.empty() || name == slot->info.name);
                const std::string made = save_game(name, over ? id : std::string());
                if (made.empty()) {
                    say(tr("engine.saves.couldnt_save", {{"why", save_error_}}));
                } else {
                    if (const ScreenElement* list = bound("saves:list"))
                        hud_.selected[s.id + "/" + list->id] = made;
                    say(tr("engine.saves.saved"));
                    show_slot(s, made, true);
                }
                return true;
            }
            if (!slot) {
                say(tr("engine.saves.choose_first"));
                return true;
            }
            if (action == "load_slot") {
                if (!load_slot(id)) {
                    say(tr("engine.saves.couldnt_load", {{"why", save_error_}}));
                    return true;
                }
                for (const std::string& shown : std::vector(hud_.screens()))
                    if (const ScreenDef* d = screen(shown))
                        if (d->role == "pause" || d->role == "saves" || d->role == "settings")
                            hud_.hide_screen(shown);
                return true;
            }
            if (asked != "slot:" + id) {
                armed_ = "slot:" + id;
                say(tr("engine.saves.delete_again", {{"name", slot->info.name}}));
            } else if (delete_slot(id)) {
                say(tr("engine.saves.deleted", {{"name", slot->info.name}}));
            } else {
                say(tr("engine.saves.couldnt_delete", {{"why", save_error_}}));
            }
            return true;
        }
        if (action == "create_character") {
            std::string name = text("character:name");
            if (name.empty()) name = "Character";
            const std::string id = create_character(name, "{}");
            if (const ScreenElement* list = bound("characters:list"))
                hud_.selected[s.id + "/" + list->id] = id;
            say(tr("engine.characters.made", {{"name", name}}));
            return true;
        }
        if (action == "choose_character" || action == "rename_character" ||
            action == "delete_character") {
            const std::string id = chosen("characters:list");
            std::string name;
            for (const CharacterInfo& c : player_characters())
                if (c.id == id) name = c.name;
            if (name.empty()) {
                say(tr("engine.characters.choose_first"));
                return true;
            }
            const bool playing = character_ && character_->id == id;
            if (action == "choose_character") {
                if (!playing) choose_character(id);
                hud_.hide_screen(s.id);
            } else if (action == "rename_character") {
                rename_character(id, text("character:name"));
                say(tr("engine.characters.renamed"));
            } else if (playing) {
                say(tr("engine.characters.playing_now"));
            } else if (asked != "character:" + id) {
                armed_ = "character:" + id;
                say(tr("engine.characters.delete_again", {{"name", name}}));
            } else {
                delete_character(id);
                say(tr("engine.characters.deleted", {{"name", name}}));
            }
            return true;
        }
    } catch (const std::exception& e) {  // (a world or character that can't be written)
        say(e.what());
        return true;
    }
    return false;
}

void Game::set_stat_data(const nlohmann::json& rows) {
    std::vector<stats::StatDef> defs;
    try {
        for (const nlohmann::json& r : rows)
            defs.push_back(stats::stat_from_json(r.at("id"), r.value("name", ""),
                                                 r.value("stat", nlohmann::json::object()).dump()));
    } catch (const std::exception& e) {
        throw SceneError(std::string("stats: ") + e.what());
    }
    scene_.stats = defs;
    stats_.define(std::move(defs));
}

void Game::set_weather_data(const nlohmann::json& data) {
    weather::WeatherTypes types;
    std::string settings = scene_.settings.weather;
    try {
        for (const nlohmann::json& t : data.value("types", nlohmann::json::array())) {
            weather::WeatherType w = weather::weather_type_from_json(
                t.at("id"), t.value("name", ""),
                t.value("weather", nlohmann::json::object()).dump());
            types.emplace(w.id, std::move(w));
        }
        if (data.contains("settings")) {
            settings = data.at("settings").is_null() ? std::string() : data.at("settings").dump();
            if (!settings.empty()) weather::weather_settings_from_json(settings);
        }
    } catch (const std::exception& e) {
        throw SceneError(std::string("weather: ") + e.what());
    }
    if (data.contains("types")) scene_.weather_types = std::move(types);
    scene_.settings.weather = std::move(settings);
    rebuild_weather();
    update_weather();
    weather_sounding_ = "\x01";  // (its sounds start again: they may have changed)
}

glm::dvec3 Game::player_position() const {
    for (const entt::entity e : scene_.registry.view<const Player>())
        return scene_.world_position(e);
    return camera(1.0f).origin;
}

std::optional<weather::Cell> Game::weather_cell() const {
    if (!weather_) return std::nullopt;
    const glm::dvec3 at = player_position();
    return weather_->cell_at(weather_point(scene_.settings, at));
}

const weather::WeatherType* Game::weather_type() const {
    const auto it = scene_.weather_types.find(weather_now_.weather);
    return it == scene_.weather_types.end() ? nullptr : &it->second;
}

void Game::update_weather() {
    const std::int64_t now = time_.now();
    if (forced_ && forced_->until && now >= *forced_->until) forced_.reset();
    weather::Now next;
    if (in_space()) {
        // (Space has no weather; a script's comes back on landing.)
    } else if (forced_) {
        next = {forced_->weather, -1, true};
    } else if (const auto cell = weather_cell()) {
        next = weather_->at(*cell, now);
    }
    if (next != weather_now_) {
        weather_pending_.push_back({weather_now_, next});
        weather_now_ = std::move(next);
    }
}

std::vector<weather::Spell> Game::weather_forecast(double hours) {
    const std::int64_t from = time_.now();
    const std::int64_t until =
        from + std::max<std::int64_t>(
                   std::llround(hours * double(local_calendar().seconds_per_hour())), 1);
    std::vector<weather::Spell> natural;
    if (const auto cell = weather_cell())
        natural = weather_->forecast(*cell, from, until);
    else
        natural = {{"", from, until, -1, false}};
    if (!forced_) return natural;
    // The forced weather until it ends, then what there would have been.
    const std::int64_t end = std::min(until, forced_->until.value_or(until));
    std::vector<weather::Spell> out{{forced_->weather, from, end, -1, true}};
    for (weather::Spell s : natural) {
        if (s.end <= end) continue;
        s.start = std::max(s.start, end);
        out.push_back(std::move(s));
    }
    return out;
}

bool Game::force_weather(const std::string& weather, double hours) {
    if (!scene_.weather_types.contains(weather)) return false;
    Forced f{weather, std::nullopt};
    if (hours > 0.0)
        f.until =
            time_.now() + std::max<std::int64_t>(
                              std::llround(hours * double(local_calendar().seconds_per_hour())), 1);
    forced_ = std::move(f);
    update_weather();  // (now: scripts and the sky see it this frame)
    return true;
}

void Game::release_weather() {
    forced_.reset();
    update_weather();
}

// The weather's look eases towards the weather's own (most of the way in about eight seconds),
// its clouds drift with the wind (as the clock runs), and lightning flashes now and then at its
// rate a minute: a strike or two, the thunder a few seconds after.
void Game::update_weather_look(float dt) {
    const weather::WeatherType* type = weather_type();
    const WeatherLook target = look_of(type);
    look_ = blend(look_, target, 1.0f - std::exp(-std::max(dt, 0.0f) / 4.0f));
    const float wind = type ? type->wind : 0.0f;
    look_.drift.x += wind * dt * float(std::max(time_.scale(), 1.0));
    look_.drift.y += 0.3f * wind * dt * float(std::max(time_.scale(), 1.0));

    flash_clock_ += dt;
    det::Rng rng(lightning_rng_);
    const auto roll = [&] {
        const double r = rng.uniform();
        lightning_rng_ = rng.next();
        return r;
    };
    const float rate = type ? type->lightning : 0.0f;  // a minute
    if (rate <= 0.0f) {
        next_flash_ = -1.0;
    } else {
        if (next_flash_ < 0.0) next_flash_ = flash_clock_ - std::log(1.0 - roll()) * 60.0 / rate;
        if (flash_clock_ >= next_flash_) {
            ++flashes_;
            strikes_ = {flash_clock_};
            if (roll() < 0.6) strikes_.push_back(flash_clock_ + 0.08 + 0.1 * roll());
            if (type && !type->thunder.empty())
                thunder_.emplace_back(flash_clock_ + 1.0 + 3.0 * roll(), type->thunder);
            next_flash_ = flash_clock_ - std::log(1.0 - roll()) * 60.0 / rate;
        }
    }
    float flash = 0.0f;
    for (const double at : strikes_)
        if (flash_clock_ >= at)
            flash = std::max(flash, float(std::exp(-(flash_clock_ - at) / 0.07)));
    look_.flash = flash < 0.01f ? 0.0f : flash;
    for (auto it = thunder_.begin(); it != thunder_.end();) {
        if (flash_clock_ < it->first) {
            ++it;
            continue;
        }
        if (sounds_) sounds_->play(it->second);
        it = thunder_.erase(it);
    }
}

// What falls eases in and out over a few seconds as the weather changes (one kind fading away
// before the next comes), at its fall speed, carried by the wind (east, gusting).
void Game::update_falling(float dt) {
    const weather::WeatherType* type = weather_type();
    using render::Falls;
    Falls kind = Falls::None;
    float amount = 0.0f;
    if (type && type->falls != weather::Falls::none) {
        kind = Falls(int(type->falls));  // (the same order: none, rain, snow, ash, sand)
        amount = type->amount;
    }
    const float ease = 1.0f - std::exp(-std::max(dt, 0.0f) / 3.0f);
    if (falling_.kind != kind) {
        falling_.amount -= falling_.amount * ease + 0.01f * dt;  // (the last of it goes too)
        if (falling_.amount <= 0.01f) {
            falling_.kind = kind;
            falling_.amount = 0.0f;
        }
    } else {
        falling_.amount += (amount - falling_.amount) * ease;
    }
    falling_.time += dt;
    if (falling_.kind == Falls::None) return;
    const glm::dvec3 at = camera(1.0f).origin;
    glm::dvec3 up(0.0, 1.0, 0.0), east(1.0, 0.0, 0.0);
    if (scene_.settings.body) {
        const SurfaceFrame f = scene_.settings.body->frame(at);
        up = f.up;
        east = f.east;
    }
    const double speeds[] = {0.0, 9.0, 1.2, 1.0, 0.4};  // metres a second, falling
    const double t = falling_.time;
    const double gusting =
        type ? 1.0 + type->gusts * 0.6 * std::sin(t * 0.9) * std::sin(t * 0.37 + 1.0) : 1.0;
    const double wind = type ? type->wind * gusting : 0.0;
    const glm::dvec3 velocity = east * wind - up * speeds[size_t(falling_.kind)];
    falling_.velocity = glm::vec3(velocity);
    // (Wrapped at 480 m: a whole number of every kind's box, so nothing jumps.)
    falling_.moved = glm::mod(falling_.moved + velocity * double(dt), glm::dvec3(480.0));
}

double Game::temperature_here() const {
    const weather::WeatherType* type = weather_type();
    const double change = type ? type->temperature : 0.0;
    if (!terrain_ || !scene_.settings.body || !scene_.settings.terrain ||
        !scene_.settings.terrain->climate)
        return 15.0 + change;
    const glm::dvec3 at = player_position();
    const SurfacePoint p = scene_.settings.body->surface(at);
    const Terrain& t = terrain_->terrain();
    return t.temperature_at(p.face, p.u, p.v, p.height) + double(terrain_look().season_offset) +
           change;
}

void Game::update_ground_cover(float dt) {
    const double hours = double(std::max(dt, 0.0f)) * std::max(time_.scale(), 0.0) /
                         double(local_calendar().seconds_per_hour());
    if (hours <= 0.0) return;
    const weather::WeatherType* type = weather_type();
    const bool raining = falling_.kind == render::Falls::Rain && falling_.amount > 0.01f;
    const bool snowing = falling_.kind == render::Falls::Snow && falling_.amount > 0.01f;
    const double temperature = temperature_here();
    const bool climate = scene_.settings.terrain && scene_.settings.terrain->climate;
    // Snow: settling, or melting (fast in rain or the warmth, slowly otherwise; never in a
    // climate's frost).
    double snow = ground_cover_.snow;
    if (snowing) {
        snow += hours * 0.4 * double(falling_.amount);
    } else if (!(climate && temperature < 0.0)) {
        const double rate = raining || temperature > 4.0 ? 0.6 : 0.15;
        snow -= hours * rate;
    }
    snow = std::clamp(snow, 0.0, 1.0);
    const double melted = std::max(double(ground_cover_.snow) - snow, 0.0);
    // Wetness: up to the weather's in about a quarter of an hour while it rains (or a fog's damp
    // settles), drying over about two hours after; melting snow wets it.
    double wet = ground_cover_.wetness;
    const double target =
        type ? double(type->wetness) * (raining || type->falls == weather::Falls::none ? 1.0 : 0.0)
             : 0.0;
    if (target > wet)
        wet += (target - wet) * (1.0 - std::exp(-hours / 0.25));
    else
        wet *= std::exp(-hours / (temperature > 20.0 ? 1.0 : 2.0));
    wet = std::clamp(wet + melted * 2.0, 0.0, 1.0);
    ground_cover_.snow = float(snow);
    ground_cover_.wetness = float(wet);
}

void Game::set_player_wetness(float wetness) {
    exposure_.wetness = std::clamp(wetness, 0.0f, 1.0f);
}

// Shelter (rays upward and sideways from the player's head, four times a second), the wind
// and heat reaching them, how wet they are, and how warm it feels.
void Game::update_exposure(float dt) {
    entt::entity player = entt::null;
    for (const entt::entity e : scene_.registry.view<const Player>()) player = e;
    const glm::dvec3 at = player_position();
    glm::dvec3 up(0.0, 1.0, 0.0), east(1.0, 0.0, 0.0), north(0.0, 0.0, -1.0);
    if (scene_.settings.body) {
        const SurfaceFrame f = scene_.settings.body->frame(at);
        up = f.up;
        east = f.east;
        north = f.north;
    }
    shelter_due_ -= dt;
    if (shelter_due_ <= 0.0 && physics_) {
        shelter_due_ = 0.25;
        const glm::dvec3 head = at + up * 0.6;
        const physics::BodyId self =
            player != entt::null ? physics_->body(player) : physics::kNoBody;
        const auto blocked = [&](const glm::dvec3& d, double reach) {
            return physics_->world()
                .raycast(head, glm::vec3(glm::normalize(d)), reach, physics::Touching::Solid, self)
                .has_value();
        };
        int roof = 0, walls = 0;
        const double lean = 0.36;  // (about 20 degrees off straight up)
        for (const glm::dvec3& d :
             {up, up + east * lean, up - east * lean, up + north * lean, up - north * lean})
            roof += blocked(d, 40.0);
        for (int i = 0; i < 8; ++i) {
            const double a = double(i) * 0.7853981633974483;
            walls += blocked(east * std::cos(a) + north * std::sin(a), 6.0);
        }
        exposure_.roof = float(roof) / 5.0f;
        exposure_.walls = float(walls) / 8.0f;
        exposure_.sheltered = exposure_.roof >= 0.6f;
    }
    // Heat sources near the player.
    double heat = 0.0;
    for (const entt::entity e : scene_.registry.view<const HeatSource>()) {
        const HeatSource& h = scene_.registry.get<HeatSource>(e);
        heat += survival::warmth(h.heat, h.radius, glm::length(scene_.world_position(e) - at));
    }
    exposure_.heat = heat;
    const weather::WeatherType* type = weather_type();
    exposure_.wind = (type ? type->wind : 0.0) * (1.0 - 0.8 * exposure_.walls);
    // Wet in the open while it rains (snow less so), drying under cover, faster by a fire.
    const double hours = double(std::max(dt, 0.0f)) * std::max(time_.scale(), 0.0) /
                         double(local_calendar().seconds_per_hour());
    const bool falling_now =
        falling_.kind == render::Falls::Rain || falling_.kind == render::Falls::Snow;
    double wet = exposure_.wetness;
    const double target =
        falling_now && !exposure_.sheltered
            ? double(falling_.amount) * (falling_.kind == render::Falls::Rain ? 1.0 : 0.4)
            : 0.0;
    if (target > wet)
        wet += (target - wet) * (1.0 - std::exp(-hours / 0.15));
    else
        wet *= std::exp(-hours / (heat > 5.0 ? 0.25 : 1.0));
    exposure_.wetness = float(std::clamp(wet, 0.0, 1.0));
    exposure_.air = temperature_here();
    exposure_.feels_like =
        survival::feels_like(exposure_.air, exposure_.wind, exposure_.wetness, exposure_.heat);
}

render::Environment Game::environment(const glm::dvec3& origin) const {
    render::Environment env = scene_.environment(origin);
    render::Light light;
    apply(look_, env, light);
    env.falling = falling_;
    // (Indoors, a roof and walls all round: none falls where the player can see.)
    env.falling.amount *= 1.0f - exposure_.roof * exposure_.walls;
    // (Under the water, none: the camera is below its surface.)
    if (physics_ && physics_->world().water_depth(origin) > 0.0) env.falling.amount = 0.0f;
    env.ground = ground_cover_;
    env.moon_textures = moon_material_;
    for (size_t i = 0; i < env.moons.size() && i < kMaxMoons; ++i)
        env.moons[i].textured = moon_textured_[i];
    if (in_space()) {  // (the stars, from the world's seed: milestone 5.16)
        env.stars.brightness = 1.0f;
        env.stars.density = 0.35f;
        env.stars.seed = scene_.settings.body ? std::uint32_t(scene_.settings.body->seed) : 1u;
    }
    return env;
}

render::Light Game::light(const glm::dvec3& origin) const {
    render::Light light = scene_.light(origin);
    render::Environment env;
    apply(look_, env, light);
    return light;
}

// The weather's sounds: those of the weather now, looping, fading in as the last weather's fade
// out (each at its sound's volume).
void Game::update_weather_sounds() {
    if (!sounds_ || weather_sounding_ == weather_now_.weather) return;
    constexpr float kFade = 4.0f;
    for (const audio::VoiceId v : weather_voices_) sounds_->fade_out(v, kFade);
    weather_voices_.clear();
    weather_sounding_ = weather_now_.weather;
    if (const weather::WeatherType* type = weather_type()) {
        for (const weather::WeatherType::Sound& s : type->sounds) {
            audio::SoundPlayer::Play play;
            play.volume = s.volume;
            play.fade_in = kFade;
            if (const audio::VoiceId v = sounds_->play(s.event, play)) weather_voices_.push_back(v);
        }
    }
}

audio::VoiceId Game::play_sound(const std::string& event, float volume, entt::entity from,
                                std::optional<glm::dvec3> at) {
    if (!sounds_) return 0;
    audio::SoundPlayer::Play play;
    play.volume = volume;
    if (from != entt::null && scene_.registry.valid(from)) at = scene_.world_position(from);
    play.at = at;
    const audio::VoiceId voice = sounds_->play(event, play);
    if (voice && from != entt::null) attached_[voice] = from;
    return voice;
}

void Game::stop_sources() {
    if (sounds_)
        for (const auto& [e, s] : sources_) sounds_->stop(s.voice);
    sources_.clear();
    attached_.clear();  // (a script's sound from one of its entities plays on where it was)
    walks_.clear();
}

std::string Game::ground_under(entt::entity e) const {
    const glm::dvec3 at = scene_.world_position(e);
    const Body* body = scene_.settings.body ? &*scene_.settings.body : nullptr;
    const glm::dvec3 up = body ? body->up(at) : glm::dvec3(0, 1, 0);
    double reach = 1.5;  // (a character stands on its entity; the player in its middle)
    if (const Player* p = scene_.registry.try_get<Player>(e)) reach += 0.5 * p->height;
    const glm::dvec3 from = at + up * 0.25;
    const auto hit = physics_
                         ? physics_->world().raycast(from, glm::vec3(-up), reach + 0.25,
                                                     physics::Touching::Solid, physics_->body(e))
                         : std::nullopt;
    if (hit && hit->user != kTerrainUser) {
        // An object: its surface (or its group's, or its parents').
        for (entt::entity o = static_cast<entt::entity>(hit->user);
             o != entt::null && scene_.registry.valid(o);) {
            if (const PhysicsMaterial* m = scene_.registry.try_get<PhysicsMaterial>(o);
                m && !m->surface.empty())
                return m->surface;
            const EntityInfo* info = scene_.registry.try_get<EntityInfo>(o);
            o = info ? info->parent : entt::null;
        }
        return "default";
    }
    if (terrain_ && body) return terrain_ground(terrain_->terrain(), *body, hit ? hit->point : at);
    return "default";
}

void Game::step(entt::entity e, const Footsteps& f) {
    Step s;
    s.entity = scene_.registry.get<EntityInfo>(e).id;
    s.surface = ground_under(e);
    auto sound = f.sounds.find(s.surface);
    if (sound == f.sounds.end()) sound = f.sounds.find("default");
    if (sound != f.sounds.end()) {
        s.sound = sound->second;
        play_sound(s.sound, 1.0f, e);
    }
    steps_.push_back(std::move(s));
    ++steps_taken_;
    if (steps_.size() > 64) steps_.erase(steps_.begin());
}

// Footsteps on animation events, or every so many metres; and the sounds characters' other
// animation events play.
void Game::update_footsteps() {
    for (const Characters::Event& ev : characters_.events()) {
        if (!scene_.registry.valid(ev.entity)) continue;
        if (const CharacterRef* c = scene_.registry.try_get<CharacterRef>(ev.entity))
            if (const auto it = c->sounds.find(ev.name); it != c->sounds.end())
                play_sound(it->second, 1.0f, ev.entity);
        if (const Footsteps* f = scene_.registry.try_get<Footsteps>(ev.entity);
            f && ev.name == f->event)
            step(ev.entity, *f);
    }
    for (const entt::entity e : scene_.registry.view<const Footsteps>()) {
        const Footsteps& f = scene_.registry.get<Footsteps>(e);
        if (f.every <= 0.0f) continue;
        const glm::dvec3 at = scene_.world_position(e);
        Walk& w = walks_[e];
        if (!w.started) {
            w = {at, 0.0, true};
            continue;
        }
        // Along the ground (not up and down).
        const glm::dvec3 up =
            scene_.settings.body ? scene_.settings.body->up(at) : glm::dvec3(0, 1, 0);
        const glm::dvec3 moved = at - w.last;
        w.travelled += glm::length(moved - up * glm::dot(moved, up));
        w.last = at;
        if (w.travelled >= f.every) {
            w.travelled = std::fmod(w.travelled, double(f.every));
            step(e, f);
        }
    }
    std::erase_if(walks_, [&](const auto& w) {
        return !scene_.registry.valid(w.first) || !scene_.registry.all_of<Footsteps>(w.first);
    });
}

void Game::update_sounds(double dt) {
    if (!sounds_) return;
    // Entities gone, or their sound changed or turned off: theirs stops.
    for (auto it = sources_.begin(); it != sources_.end();) {
        const SoundSource* s = scene_.registry.valid(it->first)
                                   ? scene_.registry.try_get<SoundSource>(it->first)
                                   : nullptr;
        if (!s || !s->autoplay || s->event != it->second.event) {
            sounds_->stop(it->second.voice);
            it = sources_.erase(it);
            continue;
        }
        if (s->volume != it->second.volume) {
            sounds_->set_volume(it->second.voice, s->volume);
            it->second.volume = s->volume;
        }
        ++it;
    }
    // New ones play (once each while their entity stays: a one-shot isn't played again), from
    // where their entity is.
    listen();
    for (const entt::entity e : scene_.registry.view<const SoundSource>()) {
        const SoundSource& s = scene_.registry.get<SoundSource>(e);
        if (!s.autoplay || sources_.contains(e)) continue;
        sources_[e] = {s.event, s.volume, play_sound(s.event, s.volume, e)};
    }
    // Placed sounds follow their entities (one that's gone leaves its sound where it was).
    for (auto it = attached_.begin(); it != attached_.end();) {
        if (!sounds_->playing(it->first)) {
            it = attached_.erase(it);
            continue;
        }
        if (scene_.registry.valid(it->second))
            sounds_->set_position(it->first, scene_.world_position(it->second));
        ++it;
    }
    update_reverb();
    update_footsteps();
    update_weather_sounds();
    if (music_ || ambience_) {
        const audio::MusicContext where = music_context();
        if (music_) {
            music_->set_context(where);
            music_->update(dt);
        }
        if (ambience_) {
            ambience_->set_context(where);
            ambience_->update(dt);
        }
    }
    sounds_->update(dt);
    for (std::string& p : sounds_->take_problems()) sound_problems_.push_back(std::move(p));
}

std::vector<std::string> Game::take_placed_problems() {
    return std::exchange(placed_problems_, {});
}

std::vector<std::string> Game::take_sound_problems() {
    return std::exchange(sound_problems_, {});
}

void Game::load_characters() {
    for (std::string& p :
         characters_.load(scene_, [this](const std::string& asset) { return read_texture(asset); }))
        character_problems_.push_back(std::move(p));
}

void Game::upload_meshes(render::Renderer& renderer) {
    load_characters();
    characters_.set_player(physics_->player());
    characters_.update(scene_, 0.0f);  // (posed from the start: a first frame draws them)
    characters_.upload(renderer);
    for (entt::entity e : scene_.registry.view<const MeshRef>())
        for (const std::string& asset : scene_.registry.get<MeshRef>(e).assets())
            if (!meshes_.contains(asset))
                meshes_.emplace(asset, renderer.upload_mesh(load_mesh(asset)));
    // A missing texture is drawn without (the cook warned).
    materials_.upload(scene_, renderer, [this](const std::string& t) { return read_texture(t); });
    world_light_.upload(renderer);
    upload_moons(renderer);
}

void Game::upload_moons(render::Renderer& renderer) {
    const SkySettings& sky = scene_.sky_settings();
    std::string names;
    for (const Moon& m : sky.moons) names += m.image + '\n';
    if (names == moon_pictures_) return;
    moon_pictures_ = names;
    moon_textured_ = {};
    render::MaterialTextures set;
    render::TextureId* slots[kMaxMoons] = {&set.base_color, &set.metallic_roughness, &set.normal,
                                           &set.occlusion};
    for (size_t i = 0; i < sky.moons.size() && i < kMaxMoons; ++i) {
        const std::string& image = sky.moons[i].image;
        if (image.empty()) continue;
        try {
            *slots[i] = renderer.upload_texture(load_image(read_texture(image), true));
            moon_textured_[i] = true;
        } catch (const std::exception& ex) {  // (drawn as a plain grey disc)
            moon_problems_.push_back("moon '" + sky.moons[i].name + "''s picture '" + image +
                                     "': " + ex.what());
        }
    }
    moon_material_ =
        std::any_of(moon_textured_.begin(), moon_textured_.end(), [](bool b) { return b; })
            ? renderer.create_material(set)
            : 0u;
}

std::vector<uint8_t> Game::read_texture(const std::string& asset) const {
    for (const ContentEntry& c : package_.manifest.content) {
        if (c.id != asset) continue;
        if (!pak_) throw AssetError("it needs game.pak, which is missing");
        return pak_->read(c.path);
    }
    throw AssetError("it is not in the package");
}

std::vector<std::string> Game::upload_new_meshes(render::Renderer& renderer) {
    std::vector<std::string> errors;
    const size_t known = character_problems_.size();
    load_characters();
    errors.insert(errors.end(), character_problems_.begin() + std::ptrdiff_t(known),
                  character_problems_.end());
    characters_.upload(renderer);
    for (entt::entity e : scene_.registry.view<const MeshRef>()) {
        for (const std::string& asset : scene_.registry.get<MeshRef>(e).assets()) {
            if (meshes_.contains(asset) || failed_meshes_.contains(asset)) continue;
            try {
                meshes_.emplace(asset, renderer.upload_mesh(load_mesh(asset)));
            } catch (const std::exception& ex) {
                failed_meshes_.insert(asset);
                errors.emplace_back(ex.what());
            }
        }
    }
    for (std::string& error : materials_.upload(
             scene_, renderer, [this](const std::string& t) { return read_texture(t); }))
        errors.push_back(std::move(error));
    upload_moons(renderer);  // (a world type's moons changed under the editor)
    errors.insert(errors.end(), moon_problems_.begin(), moon_problems_.end());
    moon_problems_.clear();
    return errors;
}

void Game::put_entity(const nlohmann::json& entity) {
    nav_stale_ = true;
    const auto text = [&](const char* key) {
        const auto it = entity.find(key);
        return it != entity.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    const std::string id = text("id");
    if (id.empty()) throw SceneError("entity.put needs an entity id");
    const auto components = entity.find("components");
    const entt::entity e =
        scene_.put_entity(id, text("name"), text("parent"),
                          components != entity.end() ? *components : nlohmann::json::object());
    physics_->rebuild(scene_, e);
    refresh_camera(e);
}

// After an edit the player or camera may be different entities, or the camera's settings
// changed. The player's view is kept; when the camera itself was edited, only which view it is
// (the rest starts again from the new settings, so the edit shows).
void Game::refresh_camera(entt::entity edited) {
    const CameraRig::State old = camera_->state();
    const bool was_active = camera_->active();
    camera_ = std::make_unique<CameraRig>(scene_);
    const bool camera_edited = edited != entt::null && scene_.registry.valid(edited) &&
                               scene_.registry.all_of<CameraLens>(edited);
    if (was_active && !camera_edited) {
        camera_->restore(scene_, old);
    } else if (was_active) {
        camera_->set_view(scene_, old.view, false);
    }
    camera_->follow(scene_, 0.0f, camera_sweep());
}

void Game::set_object(const std::string& object_id, const std::string& parts_json) {
    for (entt::entity e : scene_.set_object(object_id, parts_json)) physics_->rebuild(scene_, e);
}

void Game::set_component(const std::string& entity_id, const std::string& component,
                         const nlohmann::json& value) {
    nav_stale_ = true;
    const entt::entity e = scene_.find(entity_id);
    if (e == entt::null) throw SceneError("entity '" + entity_id + "' is not in the scene");
    scene_.set_component(e, component, value);
    physics_->rebuild(scene_, e);
    refresh_camera(e);
}

void Game::remove_entity(const std::string& entity_id) {
    nav_stale_ = true;
    physics_->remove(scene_.find(entity_id));
    scene_.remove_entity(entity_id);
    physics_->prune(scene_);  // an instance's parts went with it
    refresh_camera(entt::null);
}

void Game::reload_scene_settings() {
    scene_.settings = Scene::read_settings(package_.root / package_.manifest.database, scene_.id);
    scene_.use_sky();   // a Sky entity outranks the settings
    rebuild_physics();  // the world's shape may have changed
    rebuild_terrain();
    rebuild_weather();
}

void Game::rebuild_terrain() {
    nav_world_.reset();    // (its jobs read the terrain)
    minimap_job_.reset();  // (so does the minimap's: its future waits for it)
    world_map_job_.reset();
    world_map_pixels_.clear();  // (made again from the new terrain when it next opens)
    if (terrain_ && terrain_renderer_) terrain_->release(*terrain_renderer_);
    terrain_.reset();
    place_again();  // (none without terrain)
    // The terrain's sea (its level may have changed): things float or sink, the player swims.
    if (physics_)
        physics_->world().set_water(scene_.settings.body && scene_.settings.terrain
                                        ? std::optional<double>(scene_.settings.terrain->sea_level)
                                        : std::nullopt);
    if (!scene_.settings.body || !scene_.settings.terrain) return;
    if (!jobs_) jobs_ = std::make_unique<JobSystem>();
    terrain_ = std::make_unique<TerrainStreamer>(*scene_.settings.body, *scene_.settings.terrain,
                                                 jobs_.get());
    terrain_->set_stamps(scene_.terrain_stamps);
    // Solid ground. A player who starts below it is lifted onto it.
    if (ground_) ground_->clear(physics_->world());
    ground_ = std::make_unique<TerrainCollision>(terrain_->terrain());
    const entt::entity player = physics_->player();
    if (player != entt::null && scene_.registry.valid(player) &&
        terrain_->terrain().above_ground(scene_.world_position(player)) < 0.0)
        put_on_ground(player);
    keep_clear_.clear();
    // (the ground below each, so a player who starts in the air has their clearing too)
    if (player != entt::null && scene_.registry.valid(player))
        keep_clear_.push_back(terrain_->terrain().ground(scene_.world_position(player)));
    for (const entt::entity a : scene_.registry.view<const Arrival>())
        keep_clear_.push_back(terrain_->terrain().ground(scene_.world_position(a)));
    place_again();
    update_ground(1000);  // everything within reach of the start, now
    nav_world_ = std::make_unique<NavWorld>(terrain_->terrain(), jobs_.get());
    nav_stale_ = true;  // (its scenery is set on the next update)
}

void Game::place_again() {
    if (placed_) {
        placed_->clear(scene_, [this](entt::entity e) { physics_->remove(e); });
        physics_->prune(scene_);
        placed_.reset();
    }
    if (terrain_ && !terrain_->terrain().settings().placements.empty())
        placed_ = std::make_unique<PlacedObjects>(terrain_->terrain());
    if (placed_)
        for (const glm::dvec3& at : keep_clear_) placed_->keep_clear(at, kStartClearing);
}

void Game::put_on_ground(entt::entity e) {
    // Standing on the terrain: the entity's origin (the player's capsule's middle) half its
    // height above the ground, whatever its parents (folders and groups) are.
    const Terrain& t = terrain_->terrain();
    const glm::dvec3 p = scene_.world_position(e);
    const double half =
        scene_.registry.all_of<Player>(e) ? 0.5 * scene_.registry.get<Player>(e).height : 0.0;
    const glm::dvec3 target = t.ground(p) + scene_.settings.body->up(p) * (half + 0.05);
    const entt::entity parent = scene_.registry.get<EntityInfo>(e).parent;
    glm::dvec3 local = target;
    if (parent != entt::null && scene_.registry.valid(parent))
        local = glm::dvec3(glm::inverse(scene_.world_matrix(parent)) * glm::dvec4(target, 1.0));
    scene_.registry.get<Transform>(e).position = local;
}

void Game::update_ground(int max_tiles) {
    if (!ground_) return;
    const entt::entity player = physics_->player();
    const bool has_player = player != entt::null && scene_.registry.valid(player);
    glm::dvec3 at = glm::dvec3(0.0);
    if (physics_->character())
        at = physics_->character()->position();
    else if (has_player)
        at = scene_.world_position(player);
    // A player found well under the ground (fallen through, or put there) is put back on it.
    if (has_player && terrain_->terrain().above_ground(at) < -1.0) {
        put_on_ground(player);
        at = scene_.world_position(player);
    }
    // Where the player is about to be, too (a teleport by a script or the editor).
    std::vector<glm::dvec3> around{at};
    if (has_player) around.push_back(scene_.world_position(player));
    ground_->update(physics_->world(), around);
    // The world type's objects round the player: solid as they come, gone well behind.
    if (placed_) {
        bool removed = false;
        placed_->update(
            scene_, at, max_tiles,
            [this](entt::entity e) {
                try {
                    physics_->add_instance(scene_, e);
                } catch (const SceneError& ex) {
                    // (the physics world is full: this one is drawn but not solid, said once)
                    if (!placed_unsolid_) {
                        placed_unsolid_ = true;
                        placed_problems_.push_back(
                            std::string("some placed objects have no collision: ") + ex.what());
                    }
                }
                placed_changed_ = true;
            },
            [this, &removed](entt::entity e) {
                physics_->remove(e);
                removed = true;
            });
        if (removed) physics_->prune(scene_);  // their parts went with them
    }
}

void Game::set_terrain_stamps(std::vector<TerrainStamp> stamps) {
    scene_.terrain_stamps = stamps;
    if (!terrain_) return;
    if (nav_world_) nav_world_->wait();  // (its jobs read the terrain being changed)
    terrain_->set_stamps(std::move(stamps));
    if (nav_world_) nav_world_->ground_changed();
    // The solid ground follows: made again round the player.
    if (ground_) ground_->clear(physics_->world());
    ground_ = std::make_unique<TerrainCollision>(terrain_->terrain());
    place_again();  // they stand on the ground as it now is
    update_ground(1000);
}

void Game::stream_terrain(render::Renderer& renderer, const glm::dvec3& camera, bool wait) {
    terrain_renderer_ = &renderer;
    stream(&renderer, camera, wait);
}

void Game::stream_terrain(const glm::dvec3& camera, bool wait) {
    stream(nullptr, camera, wait);
}

void Game::stream(render::Renderer* renderer, const glm::dvec3& camera, bool wait) {
    if (stream_all_) {  // a scene just loaded: its meshes at once (its ground as it comes, the
        if (renderer)   // picture dark until it's there: update_scene_change)
            for (const std::string& problem : upload_new_meshes(*renderer)) (void)problem;
        stream_all_ = false;
    }
    if (terrain_) {
        // From space the whole planet is in view (its far side too, round the curve).
        if (in_space() && scene_.settings.body)
            terrain_->set_range(std::max(double(kTerrainViewDistance),
                                         altitude() + 3.0 * scene_.settings.body->shape.radius()));
        terrain_->update(camera, renderer, wait);
        ++streams_since_load_;
        streamed_ = true;
    }
    if (renderer) characters_.upload(*renderer);  // (a player's first-person arms, as made)
    if (placed_changed_ && renderer) {            // the placed objects' meshes, as they come
        upload_new_meshes(*renderer);
        placed_changed_ = false;
    }
}

void Game::reload_entity(const std::string& entity_id) {
    const auto row = Scene::read_entity(package_.root / package_.manifest.database, entity_id);
    if (!row) {
        remove_entity(entity_id);
        return;
    }
    nlohmann::json components;
    try {
        components = nlohmann::json::parse(row->components_json);
    } catch (const std::exception& e) {
        throw SceneError("entity '" + entity_id + "': " + e.what());
    }
    put_entity({{"id", row->id},
                {"name", row->name},
                {"parent", row->parent},
                {"components", std::move(components)}});
}

bool Game::reload_asset(const std::string& asset, render::Renderer& renderer) {
    package_.manifest = load_manifest(package_.root / "manifest.json");
    const auto pak_file = package_.root / "game.pak";
    pak_ = std::filesystem::is_regular_file(pak_file) ? std::make_unique<Pak>(pak_file) : nullptr;
    failed_meshes_.erase(asset);
    outline_meshes_.erase(asset);
    if (asset.starts_with("snd:")) {  // a sound: read again when it next plays
        if (sounds_) sounds_->forget(asset);
        return true;
    }
    // A texture (or a surface shader, 5.17): the materials using it are made again from the
    // new package; a shader in place of its old one, which stays if the new one can't be used.
    materials_.forget(asset);
    bool texture_used = false;
    for (entt::entity e : scene_.registry.view<const Material>())
        texture_used = texture_used || scene_.registry.get<Material>(e).uses(asset);
    if (texture_used)
        for (std::string& problem : materials_.upload(
                 scene_, renderer, [this](const std::string& t) { return read_texture(t); }))
            reload_problems_.push_back(std::move(problem));
    bool used = false;
    for (entt::entity e : scene_.registry.view<const MeshRef>())
        for (const std::string& a : scene_.registry.get<MeshRef>(e).assets())
            used = used || a == asset;
    if (!used) return texture_used;
    render::MeshData mesh = load_mesh(asset);
    if (auto it = meshes_.find(asset); it != meshes_.end())
        renderer.replace_mesh(it->second, mesh);
    else
        meshes_.emplace(asset, renderer.upload_mesh(mesh));
    // Colliders made from this mesh change with it.
    for (entt::entity e : scene_.registry.view<const ColliderShape, const MeshRef>())
        if (scene_.registry.get<MeshRef>(e).asset == asset) physics_->rebuild(scene_, e);
    return true;
}

std::vector<render::DrawItem> Game::draws(const glm::dvec3& origin) const {
    std::vector<render::DrawItem> out;
    const entt::entity hidden = camera_->hides_player() ? camera_->player() : entt::null;
    for (entt::entity e : scene_.registry.view<const MeshRef>()) {
        if (e == hidden) continue;  // first person: the player's own model isn't drawn
        const MeshRef& ref = scene_.registry.get<MeshRef>(e);
        const double distance =
            ref.lods.empty() ? 0.0 : glm::distance(scene_.world_position(e), origin);
        auto it = meshes_.find(ref.at(distance));
        if (it == meshes_.end()) continue;  // not uploaded yet
        render::DrawItem d = scene_.draw_item(e, it->second, origin);
        if (const Material* m = scene_.registry.try_get<Material>(e)) materials_.apply(*m, d);
        out.push_back(d);
    }
    characters_.draws(scene_, origin, materials_, hidden, out);
    if (hidden != entt::null) {  // first person: the player's arms, held at the camera
        if (const auto cam = scene_.camera(1.0f)) {
            glm::mat4 frame(glm::inverse(glm::mat3(cam->view)));
            frame[3] = glm::vec4(glm::vec3(cam->origin - origin), 1.0f);
            characters_.first_person_draws(scene_, hidden, frame, materials_, out);
        }
    }
    if (terrain_) {
        // The season where the camera is (a tilted planet's hemispheres differ).
        const std::optional<LocalSun> sun = scene_.local_sun(origin);
        terrain_->set_season(sun ? sun->season : scene_.sun_clock.season,
                             sun ? sun->autumn : scene_.sun_clock.autumn);
        std::vector<render::DrawItem> ground = terrain_->draws(origin);
        out.insert(out.end(), ground.begin(), ground.end());
    }
    if (const auto light = world_light_.draw(scene_, origin)) out.push_back(*light);
    return out;
}

// A swimming player's body raised so its head is just above the water, whatever its swimming
// clip does with its body (treading water upright, swimming flat): from where the clip has put
// the head this frame (without the lift), eased there by Characters.
void Game::lift_swimmer() {
    const entt::entity player = physics_->player();
    if (player == entt::null || !scene_.registry.valid(player)) return;
    float target = 0.0f;
    const physics::Character* c = physics_->character();
    if (c && c->swimming())
        if (const auto head = characters_.bone_position(scene_, player, HumanBone::Head)) {
            const glm::dvec3 up = glm::normalize(glm::dvec3(scene_.world_matrix(player)[1]));
            const glm::dvec3 unlifted = *head - up * double(characters_.lift(player));
            constexpr double kHeadAbove = 0.12;  // metres
            target =
                float(std::clamp(physics_->world().water_depth(unlifted) + kHeadAbove, 0.0, 1.5));
        }
    characters_.set_lift(player, target);
}

render::TerrainLook Game::terrain_look() const {
    return terrain_ ? terrain_->look() : render::TerrainLook{};
}

const render::MeshData* Game::outline_mesh(const std::string& asset) const {
    auto it = outline_meshes_.find(asset);
    if (it == outline_meshes_.end()) {
        std::unique_ptr<render::MeshData> data;
        try {
            data = std::make_unique<render::MeshData>(load_mesh(asset));
        } catch (const std::exception&) {  // reported when the scene loaded
        }
        it = outline_meshes_.emplace(asset, std::move(data)).first;
    }
    return it->second.get();
}

std::vector<render::DebugLine> Game::debug_lines(const glm::dvec3& origin) const {
    std::vector<render::DebugLine> lines = collider_outlines(
        scene_, origin, [this](const std::string& asset) { return outline_mesh(asset); });
    if (show_navigation_ && nav_world_) {
        const glm::vec4 colour(0.2f, 0.95f, 0.75f, 1.0f);
        for (const auto& [a, b] : nav_world_->edges()) {  // (lifted a little along up)
            const glm::dvec3 up_a = terrain_->terrain().body().up(a) * 0.05;
            const glm::dvec3 up_b = terrain_->terrain().body().up(b) * 0.05;
            lines.push_back({glm::vec3(a + up_a - origin), glm::vec3(b + up_b - origin), colour});
        }
    }
    if (show_navigation_)
        if (const NavMesh* nav = navmesh()) {
            const glm::vec4 colour(0.2f, 0.95f, 0.75f, 1.0f);
            const glm::vec3 lift(0.0f, 0.05f, 0.0f);  // (just over the ground)
            for (const auto& [a, b] : nav->edges())
                lines.push_back({glm::vec3(glm::dvec3(a) - origin) + lift,
                                 glm::vec3(glm::dvec3(b) - origin) + lift, colour});
        }
    return lines;
}

// Characters whose graphs have root motion move as their clips do (along their own frame: its
// scale and rotation), except the player (it walks as its controls say) and physics bodies.
void Game::apply_root_motion() {
    auto& reg = scene_.registry;
    const entt::entity player = physics_ ? physics_->player() : entt::entity(entt::null);
    for (const auto& [e, motion] : characters_.motions()) {
        if (!reg.valid(e) || e == player || reg.all_of<RigidBody>(e)) continue;
        Transform& t = reg.get_or_emplace<Transform>(e);
        const glm::mat3 r(rotation_matrix(t.rotation));
        t.position += glm::dvec3(r * (t.scale * motion));
    }
}

void Game::follow_path(std::vector<glm::dvec3> points) {
    route_ = std::move(points);
}

glm::vec3 Game::route_walk(entt::entity player) {
    if (player == entt::null || !scene_.registry.valid(player)) {
        route_.clear();
        return glm::vec3(0.0f);
    }
    const glm::dvec3 at = scene_.world_position(player);
    const glm::dvec3 up = scene_.settings.body ? scene_.settings.body->up(at) : glm::dvec3(0, 1, 0);
    // The next point not yet reached (within reach along the ground: heights differ a little).
    while (!route_.empty()) {
        glm::dvec3 d = route_.front() - at;
        d -= glm::dot(d, up) * up;
        if (glm::length(d) > (route_.size() == 1 ? 0.3 : 0.8)) {
            const Player& p = scene_.registry.get<Player>(player);
            return glm::vec3(glm::normalize(d) * double(p.speed));
        }
        route_.erase(route_.begin());
    }
    return glm::vec3(0.0f);
}

void Game::stream_navigation(bool wait) {
    if (!nav_world_) return;
    if (nav_stale_) {
        nav_stale_ = false;
        nav_world_->set_scenery(scene_,
                                [this](const std::string& asset) { return outline_mesh(asset); });
    }
    entt::entity player = entt::null;
    for (entt::entity e : scene_.registry.view<const Player>()) player = e;
    const glm::dvec3 around =
        player != entt::null ? scene_.world_position(player) : camera(1.0f).origin;
    nav_world_->update(around, wait);
}

const NavMesh* Game::navmesh() const {
    if (nav_world_) return nullptr;  // (terrain: nav_world())
    if (nav_stale_) {
        nav_stale_ = false;
        nav_.reset();
        if (flat_world(scene_)) {
            const NavGeometry g =
                nav_geometry(scene_, glm::dvec3(0.0),
                             [this](const std::string& asset) { return outline_mesh(asset); });
            nav_ = build_navmesh(NavSettings{}, g, jobs_.get());
        }
    }
    return nav_.get();
}

std::optional<NavMesh::Path> Game::find_path(const glm::dvec3& from, const glm::dvec3& to) const {
    if (nav_world_) return nav_world_->find_path(from, to);
    const NavMesh* nav = navmesh();
    if (!nav) return std::nullopt;
    return nav->find_path(glm::vec3(from), glm::vec3(to));
}

render::Camera Game::camera(float aspect) const {
    if (auto cam = scene_.camera(aspect)) return *cam;
    render::Camera cam;
    cam.view = glm::lookAt(glm::vec3(4.0f, 3.0f, 5.0f), glm::vec3(0.0f), glm::vec3(0, 1, 0));
    const float far_plane = std::max(terrain_ ? kTerrainViewDistance : 500.0f,
                                     float(inside_view_distance(scene_.settings.body)));
    cam.projection = render::perspective(glm::radians(55.0f), aspect, 0.05f, far_plane);
    return cam;
}

// ---- moving between scenes (milestone 5.11a) ---------------------------------------------------

void Game::change_scene(const std::string& scene, const std::string& arrival, float fade) {
    if (change_ && !change_->swapped) return;  // already on the way out
    // (Asked while fading in, say by a script's on_room_enter: it fades out again from as dark
    // as it is now.)
    SceneChange next{scene, arrival, std::clamp(fade, 0.0f, 10.0f)};
    next.t = change_ ? fade_ * next.fade : 0.0f;
    change_ = next;
    scene_change_error_.clear();
}

void Game::update_scene_change(float dt) {
    scene_changed_ = false;
    if (!change_) return;
    SceneChange& c = *change_;
    c.t += dt;
    const float part = c.fade > 0.0f ? std::min(c.t / c.fade, 1.0f) : 1.0f;
    if (!c.swapped) {
        fade_ = part;
        if (part < 1.0f) return;
        try {
            // (Checked first: the scene's scripts hear they are leaving only if they are.)
            if (const std::string problem = arrival_problem(c.scene, c.arrival); !problem.empty())
                throw SceneError(problem);
            const std::string left = scene_.id;
            if (leaving_) leaving_(c.scene);
            load_scene(c.scene, c.arrival);
            previous_scene_ = left;
            scene_changed_ = true;
        } catch (const std::exception& e) {  // (the cook checks exits; scripts may still ask)
            scene_change_error_ = e.what();
        }
        c.swapped = true;
        c.t = 0.0f;
        arrival_settled_ = false;
        arrival_waited_ = 0.0f;
        streamed_ = false;
        return;
    }
    // Dark until where the player arrives is ready (made here when nothing else streams it).
    if (!arrival_settled_) {
        if (!streamed_ && terrain_) stream(nullptr, camera(1.0f).origin, false);
        streamed_ = false;
        arrival_waited_ += dt;
        if (!arrival_ready() && arrival_waited_ < kArrivalWait) {
            fade_ = 1.0f;
            c.t = 0.0f;
            return;
        }
        arrival_settled_ = true;
    }
    fade_ = 1.0f - part;
    if (part >= 1.0f) {
        change_.reset();
        if (world_ && settings_.saves.autosave_room_change)
            arrival_save_wait_ = kArrivalSaveDelay;  // (arrived: saved once the view is of it)
        fade_ = 0.0f;
    }
}

bool Game::arrival_ready() const {
    if (!terrain_) return true;
    return streams_since_load_ > 0 && terrain_->stats().complete;
}

// ---- system space (milestone 5.16) -------------------------------------------------------------

void Game::enter_space(float fade) {
    change_scene(kSystemSpace, "", fade);
}

double Game::altitude() const {
    if (!scene_.settings.body) return player_position().y;
    return scene_.settings.body->surface(player_position()).height;
}

Scene Game::make_space() const {
    const SceneSettings& from = scene_.settings;
    const Shape::Kind kind = from.body ? from.body->shape.kind() : Shape::Kind::BoundedArea;
    const bool planet = kind == Shape::Kind::SphereOutside;
    if (!planet && kind != Shape::Kind::SphereInside && kind != Shape::Kind::CurvedCylinder)
        throw SceneError(
            "only a planet, a habitat or a hollow world has space outside it: "
            "scene '" +
            scene_.id + "' isn't one");
    Scene space;
    space.id = kSystemSpace;
    if (planet) {
        // The planet as it is (its ground, sculpting and all), with no weather: space has none.
        space.settings.body = from.body;
        space.settings.terrain = from.terrain;
        space.settings.world = from.world;
        space.settings.recipe = from.recipe;
        if (space.settings.recipe) space.settings.recipe->weather.clear();
        space.settings.ceiling = from.ceiling;  // (its own, if set: the one crossed back down)
    }  // (an inside world: its hull, from outside, below; no body: up is +Y out here)
    space.settings.sun_mode = from.sun_mode;
    space.settings.sky = glm::vec3(0.0f);
    space.settings.ambient = glm::vec3(0.03f, 0.03f, 0.04f);
    space.terrain_stamps = scene_.terrain_stamps;
    space.objects = scene_.objects;
    space.environments = scene_.environments;
    space.sound_events = scene_.sound_events;
    space.playlists = scene_.playlists;
    space.ambience = scene_.ambience;
    space.bus_volumes = scene_.bus_volumes;
    space.weather_types = scene_.weather_types;
    // The ship: above where the player is (or, outside an inside world, just outside its hull
    // there, the hull drawn).
    const Body& body = *from.body;
    glm::dvec3 ship, up(0.0, 1.0, 0.0);
    if (planet) {
        SurfacePoint p = body.surface(player_position());
        p.height =
            space_start_.value_or(std::max(std::max(p.height, 0.0) + kShipStart, ceiling() + 50.0));
        ship = body.position(p);
        up = body.up(ship);
    } else {
        const double r = body.shape.radius();
        glm::dvec3 out = player_position() - body.origin;
        const bool tube = kind == Shape::Kind::CurvedCylinder;
        if (tube) out.z = 0.0;
        out = glm::length(out) > 1e-6 ? glm::normalize(out) : glm::dvec3(0.0, -1.0, 0.0);
        ship = body.origin + out * (r + 80.0);
        if (tube) ship.z = player_position().z;
        const double d = 2.0 * r;
        const auto hull_vec = [](const glm::dvec3& v) { return nlohmann::json{v.x, v.y, v.z}; };
        space.put_entity("space_hull", "Hull", "",
                         {{"transform",
                           {{"position", hull_vec(body.origin)},
                            {"scale", tube ? nlohmann::json{d, d, body.shape.face_size().y}
                                           : nlohmann::json{d, d, d}}}},
                          {"mesh", {{"asset", tube ? kBuiltinCylinder : kBuiltinSphere}}},
                          {"material",
                           {{"color", tube ? nlohmann::json{0.55, 0.57, 0.62, 1.0}
                                           : nlohmann::json{0.45, 0.38, 0.32, 1.0}},
                            {"metallic", tube ? 0.7 : 0.0},
                            {"roughness", tube ? 0.4 : 0.9}}}});
    }
    const auto vec = [](const glm::dvec3& v) { return nlohmann::json{v.x, v.y, v.z}; };
    space.put_entity(
        "space_ship", "Ship", "",
        {{"transform", {{"position", vec(ship)}, {"scale", {1.6, 0.6, 3.2}}}},
         {"player", {{"fly", true}, {"speed", 40}, {"radius", 1.0}, {"height", 2.0}}},
         {"mesh", {{"asset", kBuiltinCube}}},
         {"material",
          {{"color", {0.75, 0.78, 0.85, 1.0}}, {"metallic", 0.6}, {"roughness", 0.35}}}});
    space.put_entity("space_camera", "Camera", "",
                     {{"transform", {{"position", vec(ship + up * 6.0)}}},
                      {"camera",
                       {{"fov", 60},
                        {"near", 0.5},
                        {"far", 4.0e6},
                        {"view", "third"},
                        {"views",
                         {{"third",
                           {{"distance", 16},
                            {"height", 1.5},
                            {"min_distance", 6},
                            {"max_distance", 400},
                            {"radius", 0.0}}}}}}}});
    // The sun: the planet scene's, as placed (it follows the clock there and here alike).
    for (const entt::entity e : scene_.registry.view<const DirectionalLight, const Transform>()) {
        const DirectionalLight& l = scene_.registry.get<DirectionalLight>(e);
        const Transform& t = scene_.registry.get<Transform>(e);
        space.put_entity("space_sun", "Sun", "",
                         {{"transform", {{"rotation", {t.rotation.x, t.rotation.y, t.rotation.z}}}},
                          {"light",
                           {{"type", "directional"},
                            {"color", {l.color.x, l.color.y, l.color.z}},
                            {"intensity", l.intensity},
                            {"follows_clock", l.follows_clock}}}});
        break;
    }
    return space;
}

double Game::ceiling() const {
    const auto& body = scene_.settings.body;
    if (!body || body->shape.kind() != Shape::Kind::SphereOutside) return 0.0;
    return scene_.settings.ceiling.value_or(std::max(300.0, 0.2 * body->shape.radius()));
}

void Game::set_flying(entt::entity player, bool fly) {
    if (!scene_.registry.valid(player) || !scene_.registry.all_of<Player>(player)) return;
    Player& p = scene_.registry.get<Player>(player);
    if (p.fly == fly) return;
    p.fly = fly;
    physics_->rebuild(scene_, player);  // (a character again, or none)
}

// Up through a planet's ceiling into space; down through it from space, landing below; back
// to an inside world's hull and in through the way out.
void Game::cross_atmosphere() {
    if (change_) return;
    if (!in_space()) {
        const double top = ceiling();
        if (top > 0.0 && altitude() > top) {
            space_start_ = altitude() + 10.0;  // (on, from where they are)
            enter_space(0.6f);
        }
        return;
    }
    if (space_hull_) {
        const Hull& h = *space_hull_;
        const glm::dvec3 d = player_position() - h.centre;
        const double outside = h.kind == Shape::Kind::CurvedCylinder
                                   ? std::max(glm::length(glm::dvec2(d.x, d.y)) - h.radius,
                                              std::abs(d.z) - 0.5 * h.length)
                                   : glm::length(d) - h.radius;
        if (outside < 25.0) change_scene(space_from_, space_return_, 0.6f);
        return;
    }
    if (space_ceiling_ > 0.0 && scene_.settings.body && altitude() < space_ceiling_ - 10.0) {
        landing_ = scene_.settings.body->surface(player_position());
        change_scene(space_from_, "", 0.6f);
    }
}

// A flying player: along where the camera looks (move), up (jump) and down (descend), at its
// speed or a twentieth of its height above the ground a second, whichever is more (run: times
// its run), turned to face the way it goes.
void Game::fly(const Actions& actions, float dt) {
    entt::entity e = entt::null;
    for (const entt::entity p : scene_.registry.view<const Player>())
        if (scene_.registry.get<Player>(p).fly) e = p;
    if (e == entt::null) return;
    const Player& player = scene_.registry.get<Player>(e);
    const render::Camera cam = camera(1.0f);
    const glm::mat3 to_world = glm::inverse(glm::mat3(cam.view));
    const glm::dvec3 ahead = glm::dvec3(to_world * glm::vec3(0.0f, 0.0f, -1.0f));
    const glm::dvec3 right = glm::dvec3(to_world * glm::vec3(1.0f, 0.0f, 0.0f));
    Transform& t = scene_.registry.get<Transform>(e);
    const glm::dvec3 up =
        scene_.settings.body ? scene_.settings.body->up(t.position) : glm::dvec3(0.0, 1.0, 0.0);
    glm::dvec3 way =
        ahead * double(actions.axis("move_y")) + right * double(actions.axis("move_x")) +
        up * double((actions.down("jump") ? 1.0f : 0.0f) - (actions.down("descend") ? 1.0f : 0.0f));
    const double amount = glm::length(way);
    if (amount < 1e-6) return;
    way /= std::max(amount, 1.0);
    const double speed = std::max(double(player.speed), std::abs(altitude()) / 20.0) *
                         (actions.down("run") ? double(player.run) : 1.0);
    t.position += way * speed * double(dt);
    const glm::dvec3 heading = glm::normalize(way);
    t.rotation = look_rotation(glm::vec3(0.0f), glm::vec3(heading));
}

// ---- rooms (milestone 5.16) --------------------------------------------------------------------

namespace {

nlohmann::json transform_json(const Transform& t) {
    return {{"position", {t.position.x, t.position.y, t.position.z}},
            {"rotation", {t.rotation.x, t.rotation.y, t.rotation.z}},
            {"scale", {t.scale.x, t.scale.y, t.scale.z}}};
}

bool moved(const Transform& a, const Transform& b) {
    return glm::length(a.position - b.position) > 1e-3 ||
           glm::length(a.rotation - b.rotation) > 0.01f || glm::length(a.scale - b.scale) > 1e-4f;
}

// An entity's components as its row in the package's database has them (JSON text).
std::string designed_components(const std::filesystem::path& database, const std::string& id) {
    sqlite3* db = nullptr;
    const std::u8string u8 = database.u8string();
    std::string out;
    if (sqlite3_open_v2(std::string(u8.begin(), u8.end()).c_str(), &db, SQLITE_OPEN_READONLY,
                        nullptr) == SQLITE_OK) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT components FROM entity WHERE id = ?", -1, &st,
                               nullptr) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, id.c_str(), -1, SQLITE_TRANSIENT);
            if (sqlite3_step(st) == SQLITE_ROW)
                if (const auto* c = sqlite3_column_text(st, 0))
                    out = reinterpret_cast<const char*>(c);
        }
        sqlite3_finalize(st);
    }
    sqlite3_close(db);
    return out;
}

}  // namespace

void Game::note_loaded() {
    loaded_.clear();
    for (const entt::entity e : scene_.registry.view<const EntityInfo, const Transform>())
        loaded_[scene_.registry.get<EntityInfo>(e).id] = scene_.registry.get<Transform>(e);
}

std::string Game::capture_room() const {
    nlohmann::json moved_ = nlohmann::json::object(), removed = nlohmann::json::array();
    for (const auto& [id, was] : loaded_) {
        const entt::entity e = scene_.find(id);
        if (e == entt::null) {
            removed.push_back(id);
            continue;
        }
        if (scene_.registry.all_of<Player>(e)) continue;  // (the player goes on with them)
        const Transform& now = scene_.registry.get<Transform>(e);
        if (moved(now, was)) moved_[id] = transform_json(now);
    }
    return nlohmann::json{{"moved", moved_}, {"removed", removed}}.dump();
}

void Game::apply_room(const std::string& room) {
    if (room.empty()) return;
    const nlohmann::json j = nlohmann::json::parse(room, nullptr, false);
    if (!j.is_object()) return;
    const nlohmann::json moved_ones = j.value("moved", nlohmann::json::object());
    for (const auto& [id, t] : moved_ones.items()) {  // (named: items() of a temporary dangles)
        const entt::entity e = scene_.find(id);
        if (e == entt::null || !scene_.registry.all_of<Transform>(e)) continue;
        Transform& to = scene_.registry.get<Transform>(e);
        const auto vec = [&](const char* key, auto& into) {
            const auto it = t.find(key);
            if (it != t.end() && it->is_array() && it->size() == 3)
                for (int k = 0; k < 3; ++k)
                    into[k] = static_cast<std::remove_reference_t<decltype(into[k])>>(
                        (*it)[size_t(k)].template get<double>());
        };
        vec("position", to.position);
        vec("rotation", to.rotation);
        vec("scale", to.scale);
    }
    for (const auto& id : j.value("removed", nlohmann::json::array()))
        if (id.is_string()) scene_.remove_entity(id.get<std::string>());
}

void Game::carry_player() {
    if (carried_player_.empty()) return;
    nlohmann::json c = nlohmann::json::parse(carried_player_, nullptr, false);
    if (!c.is_object()) return;
    entt::entity here = entt::null;
    for (const entt::entity e : scene_.registry.view<const Player>()) here = e;
    std::string id = carried_id_, name = carried_name_, parent;
    if (here != entt::null) {  // (in the place of this scene's own, where it stands)
        const EntityInfo& info = scene_.registry.get<EntityInfo>(here);
        id = info.id;
        name = info.name;
        if (info.parent != entt::null && scene_.registry.valid(info.parent))
            parent = scene_.registry.get<EntityInfo>(info.parent).id;
        c["transform"] = transform_json(scene_.registry.get<Transform>(here));
    }
    scene_.put_entity(id, name, parent, c);
}

std::string Game::room_state(const std::string& scene) const {
    if (scene == scene_.id) return capture_room();
    const auto it = rooms_.find(scene);
    return it == rooms_.end() ? std::string() : it->second;
}

void Game::load_scene(const std::string& id, const std::string& arrival) {
    respawn_at_.reset();  // (where the player arrives in the new one)
    // Everything that can fail first, so a failed change leaves the scene as it was.
    const bool to_space = id == kSystemSpace;
    Scene next =
        to_space ? make_space() : Scene::load(package_.root / package_.manifest.database, id);
    if (!to_space) make_home_of(next);  // (the home world, as this world's player chose it)
    std::optional<glm::dmat4> at;
    if (!arrival.empty() && !to_space) {  // (into space, it's the way back in)
        const entt::entity a = next.find(arrival);
        if (a == entt::null ||
            !(next.registry.all_of<Arrival>(a) || next.registry.all_of<Portal>(a)))
            throw SceneError("scene '" + id + "' has no arrival '" + arrival + "'");
        at = next.world_matrix(a);
        if (!next.registry.all_of<Arrival>(a)) {  // a portal: just beyond its front, facing out
            const Portal& portal = next.registry.get<Portal>(a);
            const glm::dvec3 z((*at)[2]);
            const double depth = glm::length(z);
            if (depth > 0.0) {
                const glm::dvec3 ahead = -z / depth;
                // (in the third person, far enough out that the camera behind the player is
                // in front of the portal too, never behind it looking through it)
                const double camera =
                    camera_ && camera_->active() && camera_->view() == CameraView::Third
                        ? double(camera_->distance()) + 1.0
                        : 0.0;
                const double step = double(portal.size.z) * 0.5 * depth + kPortalStep + camera;
                (*at)[3] += glm::dvec4(ahead * step, 0.0);
            }
        }
    }
    const bool had_camera = camera_ && camera_->active();
    const CameraRig::State view = had_camera ? camera_->state() : CameraRig::State{};

    // Leave the scene: its ground, placed objects and physics go, and its entities' sounds stop
    // (a script's music plays on).
    // The scene left is remembered as it is (not space: it's made afresh); the player goes on,
    // as the game began with them.
    if (!in_space() && remember_left_) rooms_[scene_.id] = capture_room();
    if (to_space) {
        space_from_ = scene_.id;
        space_return_ = arrival;
        space_ceiling_ = ceiling();
        space_hull_.reset();
        const auto& body = scene_.settings.body;
        if (body && body->shape.kind() != Shape::Kind::SphereOutside)
            space_hull_ = Hull{body->shape.kind(), body->origin, body->shape.radius(),
                               body->shape.face_size().y};
    } else {
        space_from_.clear();
        space_return_.clear();
        space_ceiling_ = 0.0;
        space_hull_.reset();
    }
    space_start_.reset();
    if (carried_player_.empty() && scene_.id != kSystemSpace) {
        for (const entt::entity e : scene_.registry.view<const Player>()) {
            const EntityInfo& info = scene_.registry.get<EntityInfo>(e);
            carried_id_ = info.id;
            carried_name_ = info.name;
            carried_player_ =
                designed_components(package_.root / package_.manifest.database, info.id);
        }
    }
    stop_sources();
    nav_world_.reset();
    minimap_job_.reset();  // (it reads the terrain: its future waits for it)
    world_map_job_.reset();
    if (terrain_ && terrain_renderer_) terrain_->release(*terrain_renderer_);
    terrain_.reset();
    placed_.reset();
    ground_.reset();
    inside_.clear();
    exits_inside_.clear();
    trigger_events_.clear();
    outline_meshes_.clear();
    characters_.clear_states();
    scene_ = std::move(next);
    attach_design();
    note_loaded();  // (as designed: what moves from here on is what's remembered)
    if (const auto room = rooms_.find(id); room != rooms_.end()) apply_room(room->second);
    if (!to_space) carry_player();  // (in space, the player is the ship)
    if (sounds_)                    // (the game's events, as this scene's package has them)
        for (const auto& [eid, ev] : scene_.sound_events) sounds_->add(ev);
    if (music_)  // (the music plays on: the next update chooses for the new scene)
        for (const auto& [pid, p] : scene_.playlists) music_->add(p);
    if (ambience_)
        for (const auto& [aid, a] : scene_.ambience) ambience_->add(a);

    // The player at the arrival, facing the way it does (level: "up" comes from the world).
    entt::entity player = entt::null;
    for (entt::entity e : scene_.registry.view<const Player>()) player = e;
    if (at && player != entt::null) {
        glm::dmat4 parent(1.0);
        if (const auto* info = scene_.registry.try_get<EntityInfo>(player);
            info && info->parent != entt::null && scene_.registry.valid(info->parent))
            parent = scene_.world_matrix(info->parent);
        Transform& t = scene_.registry.get<Transform>(player);
        t.position = glm::dvec3(glm::inverse(parent) * (*at)[3]);
        const glm::dvec3 ahead = -glm::dvec3((*at)[2]);
        const glm::dvec3 up = scene_.settings.body ? scene_.settings.body->up(glm::dvec3((*at)[3]))
                                                   : glm::dvec3(0.0, 1.0, 0.0);
        const glm::dvec3 level = ahead - glm::dot(ahead, up) * up;
        if (up.y < 0.9999 && glm::length(level) > 1e-6) {
            // (round a planet or inside a cylinder "up" isn't +Y: upright on the ground there,
            // facing the way the arrival does along it)
            t.rotation = upright_rotation(glm::vec3(glm::normalize(level)), glm::vec3(up));
        } else {
            const glm::vec3 turn = look_rotation(glm::vec3(0.0f), glm::vec3(ahead));
            t.rotation = {0.0f, turn.y, 0.0f};
        }
    }
    rebuild_physics();
    // Coming down from space: below where the ship came down (flying, just under the ceiling;
    // walking, on the ground there).
    bool to_ground = false;
    if (landing_ && player != entt::null && scene_.settings.body) {
        SurfacePoint p = *landing_;
        const bool flies = scene_.registry.get<Player>(player).fly;
        p.height = flies ? ceiling() - 30.0 : 0.0;
        scene_.registry.get<Transform>(player).position = scene_.settings.body->position(p);
        to_ground = !flies;
    }
    landing_.reset();
    rebuild_terrain();  // (lifts the player onto the ground there, and makes it solid)
    if (to_ground && terrain_) put_on_ground(player);
    rebuild_weather();
    camera_ = std::make_unique<CameraRig>(scene_);
    if (had_camera && camera_->active()) {  // the same view, behind the player as it faces
        CameraRig::State s = view;
        s.yaw = camera_->facing_yaw(scene_);
        camera_->restore(scene_, s);
    }
    camera_->follow(scene_, 0.0f, camera_sweep());
    update_sun();
    note_exits_inside();
    stream_all_ = true;
    streams_since_load_ = 0;
}

void Game::note_exits_inside() {
    // Exits the player starts or arrives inside wait until they have stepped out.
    exits_inside_.clear();
    for (entt::entity player : scene_.registry.view<const Player>())
        for (entt::entity e : scene_.registry.view<const SceneExit>())
            if (inside_exit(e, scene_.world_position(player))) exits_inside_.insert(e);
}

bool Game::inside_exit(entt::entity exit, const glm::dvec3& p) const {
    const SceneExit& x = scene_.registry.get<SceneExit>(exit);
    const glm::dvec3 local =
        glm::dvec3(glm::inverse(scene_.world_matrix(exit)) * glm::dvec4(p, 1.0));
    const glm::dvec3 half = glm::dvec3(x.size) * 0.5;
    return std::abs(local.x) <= half.x && std::abs(local.y) <= half.y &&
           std::abs(local.z) <= half.z;
}

bool Game::take_exit(entt::entity exit) {
    if (!scene_.registry.valid(exit) || !scene_.registry.all_of<SceneExit>(exit)) return false;
    const SceneExit& x = scene_.registry.get<SceneExit>(exit);
    if (x.scene.empty()) return false;
    change_scene(x.scene, x.arrival, x.fade);
    return true;
}

std::vector<Game::PortalPlace> Game::portals() const {
    if (!portal_places_) {  // (read once: the package doesn't change)
        portal_places_.emplace();
        sqlite3* db = nullptr;
        const std::u8string u8 = (package_.root / package_.manifest.database).u8string();
        if (sqlite3_open_v2(std::string(u8.begin(), u8.end()).c_str(), &db, SQLITE_OPEN_READONLY,
                            nullptr) == SQLITE_OK) {
            sqlite3_stmt* st = nullptr;
            if (sqlite3_prepare_v2(db,
                                   "SELECT e.id, e.scene, e.name, e.components, s.name_key "
                                   "FROM entity e JOIN scene s ON s.id = e.scene "
                                   "WHERE e.components LIKE '%\"portal\"%' "
                                   "ORDER BY s.rowid, e.rowid",
                                   -1, &st, nullptr) == SQLITE_OK) {
                const auto column = [&](int i) {
                    const auto* t = sqlite3_column_text(st, i);
                    return std::string(t ? reinterpret_cast<const char*>(t) : "");
                };
                while (sqlite3_step(st) == SQLITE_ROW) {
                    const nlohmann::json c = nlohmann::json::parse(column(3), nullptr, false);
                    if (!c.is_object() || !c.contains("portal") || !c["portal"].is_object())
                        continue;
                    std::string name = c["portal"].value("name", std::string());
                    if (name.empty()) name = column(2);
                    portal_places_->push_back({column(0), column(1), text(column(4)), name});
                }
                sqlite3_finalize(st);
            }
        }
        sqlite3_close(db);
    }
    std::vector<PortalPlace> out = *portal_places_;
    for (PortalPlace& p : out)
        if (const auto it = portal_names_.find(p.id); it != portal_names_.end())
            p.name = it->second;
    return out;
}

std::string Game::portal_here() const {
    entt::entity player = entt::null;
    for (entt::entity e : scene_.registry.view<const Player>()) player = e;
    if (player == entt::null) return "";
    const glm::dvec3 p = scene_.world_position(player);
    for (entt::entity e : scene_.registry.view<const Portal, const EntityInfo>()) {
        const Portal& portal = scene_.registry.get<Portal>(e);
        const glm::dvec3 local =
            glm::dvec3(glm::inverse(scene_.world_matrix(e)) * glm::dvec4(p, 1.0));
        const glm::dvec3 half = glm::dvec3(portal.size) * 0.5;
        if (std::abs(local.x) <= half.x && std::abs(local.y) <= half.y &&
            std::abs(local.z) <= half.z)
            return scene_.registry.get<EntityInfo>(e).id;
    }
    return "";
}

void Game::open_portal(const std::string& id) {
    for (const PortalPlace& p : portals())
        if (p.id == id) {
            world_map_open_ = false;  // (the menu instead)
            portal_open_ = id;
            return;
        }
}

bool Game::rename_portal(const std::string& id, const std::string& name) {
    std::string trimmed = name;
    const auto space = [](unsigned char ch) { return std::isspace(ch) != 0; };
    while (!trimmed.empty() && space(trimmed.back())) trimmed.pop_back();
    size_t start = 0;
    while (start < trimmed.size() && space(trimmed[start])) ++start;
    trimmed = trimmed.substr(start);
    if (trimmed.size() > 40) {  // (whole UTF-8 characters: back to a character's first byte)
        size_t cut = 40;
        while (cut > 0 && (static_cast<unsigned char>(trimmed[cut]) & 0xC0) == 0x80) --cut;
        trimmed.resize(cut);
    }
    if (trimmed.empty()) return false;
    for (const PortalPlace& p : portals())
        if (p.id == id) {
            portal_names_[id] = trimmed;
            return true;
        }
    return false;
}

bool Game::travel_to_portal(const std::string& id) {
    for (const PortalPlace& p : portals()) {
        if (p.id != id) continue;
        float fade = 0.8f;
        if (const entt::entity e = scene_.find(portal_open_);
            e != entt::null && scene_.registry.all_of<Portal>(e))
            fade = scene_.registry.get<Portal>(e).fade;
        portal_open_.clear();
        change_scene(p.scene, p.id, fade);
        return true;
    }
    return false;
}

bool Game::has_scene(const std::string& scene) const {
    bool found = false;
    sqlite3* db = nullptr;
    const std::u8string u8 = (package_.root / package_.manifest.database).u8string();
    if (sqlite3_open_v2(std::string(u8.begin(), u8.end()).c_str(), &db, SQLITE_OPEN_READONLY,
                        nullptr) == SQLITE_OK) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT 1 FROM scene WHERE id = ?", -1, &st, nullptr) ==
            SQLITE_OK) {
            sqlite3_bind_text(st, 1, scene.c_str(), -1, SQLITE_TRANSIENT);
            found = sqlite3_step(st) == SQLITE_ROW;
            sqlite3_finalize(st);
        }
    }
    sqlite3_close(db);
    return found;
}

std::string Game::arrival_problem(const std::string& scene, const std::string& arrival) const {
    if (scene == kSystemSpace) {  // (space: outside a planet, a habitat or a hollow world)
        const auto& body = scene_.settings.body;
        const bool has = body && (body->shape.kind() == Shape::Kind::SphereOutside ||
                                  body->shape.kind() == Shape::Kind::SphereInside ||
                                  body->shape.kind() == Shape::Kind::CurvedCylinder);
        return has ? std::string()
                   : "only a planet, a habitat or a hollow world has space outside it: scene '" +
                         scene_.id + "' isn't one";
    }
    if (!has_scene(scene)) return "there is no scene '" + scene + "' in the game";
    if (arrival.empty()) return "";
    bool found = false;
    sqlite3* db = nullptr;
    const std::u8string u8 = (package_.root / package_.manifest.database).u8string();
    if (sqlite3_open_v2(std::string(u8.begin(), u8.end()).c_str(), &db, SQLITE_OPEN_READONLY,
                        nullptr) == SQLITE_OK) {
        sqlite3_stmt* st = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT components FROM entity WHERE id = ? AND scene = ?", -1,
                               &st, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, arrival.c_str(), -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 2, scene.c_str(), -1, SQLITE_TRANSIENT);
            if (sqlite3_step(st) == SQLITE_ROW) {
                const auto* text = sqlite3_column_text(st, 0);
                const nlohmann::json c = nlohmann::json::parse(
                    text ? reinterpret_cast<const char*>(text) : "", nullptr, false);
                found = c.is_object() && (c.contains("arrival") || c.contains("portal"));
            }
            sqlite3_finalize(st);
        }
    }
    sqlite3_close(db);
    return found ? "" : "scene '" + scene + "' has no arrival '" + arrival + "'";
}

void Game::update_exits(const Actions& actions) {
    if (change_) return;
    entt::entity player = entt::null;
    for (entt::entity e : scene_.registry.view<const Player>()) player = e;
    if (player == entt::null) return;
    const glm::dvec3 p = scene_.world_position(player);
    for (entt::entity e : scene_.registry.view<const SceneExit>()) {
        const bool inside = inside_exit(e, p);
        const bool was = exits_inside_.contains(e);
        const SceneExit& x = scene_.registry.get<SceneExit>(e);
        if (inside && !was) {
            exits_inside_.insert(e);
            if (x.activation == ExitActivation::Enter && take_exit(e)) return;
        } else if (!inside && was) {
            exits_inside_.erase(e);
        }
        // Use: pressed inside (arriving inside one counts: the player is there to use it).
        if (inside && x.activation == ExitActivation::Use && actions.pressed("use") && take_exit(e))
            return;
    }
}

}  // namespace midgard
