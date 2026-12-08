// SPDX-License-Identifier: Apache-2.0
#include "midgard/screen.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <set>

#include <nlohmann/json.hpp>

#include "midgard/ui_design.h"

namespace midgard {
namespace {

using json = nlohmann::json;

bool known(const std::vector<std::string>& names, const std::string& name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

std::string num(double v) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.3g", std::abs(v) < 1e-9 ? 0.0 : v);
    return text;
}

std::string dp(double v) {
    return num(v) + "dp";
}

std::string colour(const Rgba& c) {
    const auto byte = [](double v) { return int(std::lround(std::clamp(v, 0.0, 1.0) * 255.0)); };
    char text[16];
    std::snprintf(text, sizeof(text), "#%02x%02x%02x%02x", byte(c[0]), byte(c[1]), byte(c[2]),
                  byte(c[3]));
    return text;
}

// ---- the interface design (midgard/ui_design.h) -----------------------------------------------

// The design's element an element is drawn as ("" for Midgard's own look): the design has a
// picture for it (one that stretches, but for a tick box's) and the element has no pictures of
// its own. The kinds of the design's elements each can be: the first is what it is unless its
// look names another. (A text box is a text entry, though a text area may be asked for: its
// scrollbar is part of its picture. A slider is drawn from the design's layers: track, fill and
// thumb.)
std::vector<std::string> design_types(const std::string& kind) {
    if (kind == "button") return {"button", "tab"};
    if (kind == "panel") return {"panel", "canvas"};
    if (kind == "field") return {"textentry", "textarea"};
    if (kind == "list") return {"list"};
    if (kind == "slider") return {"slider"};
    if (kind == "check") return {"checkbox"};
    if (kind == "option") return {"radio", "tab"};  // (an option drawn as a tab: a strip of them)
    return {};
}

std::string design_look(const ScreenDef& screen, const ScreenElement& e) {
    if (!screen.design || !e.image.empty() || !e.images.empty() || e.scroll) return "";
    const Design& d = *screen.design;
    std::string id;
    for (const std::string& type : design_types(e.kind)) {
        id = d.element_for(type, e.look);
        if (!id.empty() || e.look.empty()) break;
    }
    if (id.empty() || d.scales.empty()) return "";
    const DesignPicture* normal = d.find(id, "normal", d.scales.front());
    if (!normal) normal = d.find(id, "normal", d.scales.front(), "track");  // (a slider's)
    return normal && (normal->slice || normal->type == "checkbox" || normal->type == "radio") ? id
                                                                                              : "";
}

// An RCSS name: letters, digits and underscores.
std::string css_name(const std::string& text) {
    std::string out;
    for (const char c : text) out += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    return out;
}

std::string design_class(const std::string& element) {
    return "dz-" + css_name(element);
}

// The type of a design's element ("tab", "button"...): of its first picture.
std::string design_type(const Design& d, const std::string& element) {
    for (const DesignPicture& p : d.pictures)
        if (p.element == element) return p.type;
    return "";
}

// The design's pictures (content ids) an element is drawn from: its states at every scale.
std::vector<std::string> design_pictures(const ScreenDef& screen, const ScreenElement& e) {
    std::vector<std::string> out;
    const std::string id = design_look(screen, e);
    if (!id.empty())
        for (const DesignPicture& p : screen.design->pictures)
            if (p.element == id) out.push_back(screen.design->content_id(p));
    return out;
}

}  // namespace

const std::vector<std::string>& screen_kinds() {
    static const std::vector<std::string> kinds = {"panel",  "text",  "button", "slider", "check",
                                                   "option", "image", "field",  "list"};
    return kinds;
}

const std::vector<std::string>& screen_image_states(const std::string& kind) {
    static const std::vector<std::string> button = {"hover", "pressed", "disabled"};
    static const std::vector<std::string> tick = {"unchecked", "checked"};
    static const std::vector<std::string> slider = {"track", "pointer"};
    static const std::vector<std::string> none;
    if (kind == "button") return button;
    if (kind == "check" || kind == "option") return tick;
    if (kind == "slider") return slider;
    return none;
}

const std::vector<std::string>& screen_anchors() {
    static const std::vector<std::string> anchors = {
        "top_left", "top",         "top_right", "left",         "center",
        "right",    "bottom_left", "bottom",    "bottom_right", "fill"};
    return anchors;
}

// A button's control to rebind (midgard/input.h's control_slot): key:<action>, pad:<action>,
// or one way of an axis, key:<action>:+ or key:<action>:-.
bool rebinds(const std::string& binds) {
    if (!binds.starts_with("key:") && !binds.starts_with("pad:")) return false;
    std::string rest = binds.substr(4);
    if (rest.ends_with(":+") || rest.ends_with(":-")) rest.resize(rest.size() - 2);
    return !rest.empty() && rest.find(':') == std::string::npos;
}

const std::vector<std::string>& screen_actions() {
    static const std::vector<std::string> actions = {"none",
                                                     "close",
                                                     "open",
                                                     "quit",
                                                     "respawn",
                                                     "event",
                                                     "reset_controls",
                                                     "rename",
                                                     "play_world",
                                                     "rename_world",
                                                     "delete_world",
                                                     "create_world",
                                                     "choose_character",
                                                     "create_character",
                                                     "rename_character",
                                                     "delete_character",
                                                     "save_slot",
                                                     "load_slot",
                                                     "delete_slot",
                                                     "quicksave",
                                                     "set_language",
                                                     "export_strings"};
    return actions;
}

const std::vector<std::string>& screen_roles() {
    static const std::vector<std::string> roles = {
        "",       "splash", "title",     "pause",      "settings", "game_over",
        "portal", "worlds", "new_world", "characters", "saves",    "languages"};
    return roles;
}

const std::vector<std::string>& screen_buses() {
    static const std::vector<std::string> buses = {"master", "music",    "effects",
                                                   "voice",  "ambience", "interface"};
    return buses;
}

const std::vector<std::string>& screen_world_binds(const std::string& kind) {
    static const std::map<std::string, std::vector<std::string>> binds = {
        {"list",
         {"worlds:list", "characters:list", "world:shapes", "world:difficulties", "saves:list",
          "languages:list"}},
        {"field", {"world:name", "world:description", "world:seed", "character:name", "save:name"}},
        {"image", {"save:thumbnail"}},
        {"slider", {"world:size"}},
        {"text",
         {"world:size", "worlds:said", "world:said", "characters:said", "characters:current",
          "saves:said", "save:details", "languages:said"}}};
    static const std::vector<std::string> none;
    const auto it = binds.find(kind);
    return it == binds.end() ? none : it->second;
}

const ScreenElement* ScreenDef::find(const std::string& element) const {
    for (const ScreenElement& e : elements)
        if (e.id == element) return &e;
    return nullptr;
}

ScreenDef screen_from_json(const std::string& id, const std::string& name,
                           const std::string& text) {
    const std::string who = "Screen '" + (name.empty() ? id : name) + "'";
    const json j = json::parse(text, nullptr, false);
    if (!j.is_object()) throw ScreenError(who + " isn't a JSON object");
    ScreenDef s;
    s.id = id;
    s.name = name.empty() ? id : name;
    if (j.contains("default_fonts") && j.at("default_fonts").is_object()) {
        const json& f = j.at("default_fonts");
        const auto font = [&](const char* key, std::string& out) {
            if (f.contains(key) && f.at(key).is_string() &&
                is_font_name(f.at(key).get<std::string>()))
                out = f.at(key).get<std::string>();
        };
        font("captions", s.fonts.captions);
        font("text", s.fonts.text);
        font("entries", s.fonts.entries);
        font("values", s.fonts.values);
    }
    const auto flag = [&](const json& o, const char* key, bool fallback, const std::string& in) {
        if (!o.contains(key)) return fallback;
        if (!o.at(key).is_boolean()) throw ScreenError(in + ": '" + key + "' isn't true or false");
        return o.at(key).get<bool>();
    };
    const auto number = [&](const json& o, const char* key, double fallback,
                            const std::string& in) {
        if (!o.contains(key)) return fallback;
        const json& v = o.at(key);
        if (!v.is_number() || !std::isfinite(v.get<double>()))
            throw ScreenError(in + ": '" + key + "' isn't a number");
        return v.get<double>();
    };
    const auto rgba = [&](const json& o, const char* key,
                          const std::string& in) -> std::optional<Rgba> {
        if (!o.contains(key) || o.at(key).is_null()) return std::nullopt;
        const json& v = o.at(key);
        if (!v.is_array() || (v.size() != 3 && v.size() != 4))
            throw ScreenError(in + ": '" + key + "' isn't a colour [r, g, b] or [r, g, b, a]");
        Rgba c{0.0, 0.0, 0.0, 1.0};
        for (size_t i = 0; i < v.size(); ++i) {
            if (!v[i].is_number()) throw ScreenError(in + ": '" + key + "' isn't a colour");
            c[i] = v[i].get<double>();
        }
        return c;
    };
    const auto string = [&](const json& o, const char* key, const std::string& fallback,
                            const std::string& in) {
        if (!o.contains(key)) return fallback;
        if (!o.at(key).is_string()) throw ScreenError(in + ": '" + key + "' isn't text");
        return o.at(key).get<std::string>();
    };
    s.role = string(j, "role", "", who);
    if (!known(screen_roles(), s.role))
        throw ScreenError(
            who + ": no role '" + s.role +
            "' (splash, title, pause, settings, game_over, portal, worlds, new_world, "
            "characters, saves or languages)");
    s.stat = string(j, "stat", "health", who);
    s.modal = flag(j, "modal", true, who);
    s.pauses = flag(j, "pauses", false, who);
    s.music = flag(j, "music", true, who);
    s.seconds = std::clamp(number(j, "seconds", 0.0, who), 0.0, 60.0);
    s.background = rgba(j, "background", who);
    s.image = string(j, "image", "", who);
    if (!s.image.empty() && !s.image.starts_with("ui:"))
        throw ScreenError(who + ": its image isn't one from the Asset Library's GUI section");
    const json elements = j.value("elements", json::array());
    if (!elements.is_array()) throw ScreenError(who + ": 'elements' isn't a list");
    std::set<std::string> ids, panels;
    for (const json& e : elements) {
        if (!e.is_object()) throw ScreenError(who + " has an element that isn't a JSON object");
        ScreenElement el;
        el.id = string(e, "id", "", who);
        if (el.id.empty()) throw ScreenError(who + " has an element without an id");
        const std::string in = who + ", element '" + el.id + "'";
        if (!ids.insert(el.id).second) throw ScreenError(in + ": its id is used twice");
        el.kind = string(e, "kind", "text", in);
        if (!known(screen_kinds(), el.kind))
            throw ScreenError(in + ": no kind '" + el.kind +
                              "' (panel, text, button, slider, check, option, image, field or "
                              "list)");
        el.parent = string(e, "parent", "", in);
        if (!el.parent.empty() && !panels.contains(el.parent))
            throw ScreenError(in + ": its parent '" + el.parent + "' isn't a panel before it");
        el.anchor = string(e, "anchor", "top_left", in);
        if (!known(screen_anchors(), el.anchor))
            throw ScreenError(in + ": no anchor '" + el.anchor + "'");
        el.x = number(e, "x", 0.0, in);
        el.y = number(e, "y", 0.0, in);
        el.w = std::max(0.0, number(e, "w", 100.0, in));
        el.h = std::max(0.0, number(e, "h", 40.0, in));
        el.text = string(e, "text", "", in);
        el.image = string(e, "image", "", in);
        if (!el.image.empty() && !el.image.starts_with("ui:"))
            throw ScreenError(in + ": its image '" + el.image +
                              "' isn't one from the Asset Library's GUI section");
        if (e.contains("images")) {
            const json& im = e.at("images");
            if (!im.is_object()) throw ScreenError(in + ": 'images' isn't a set of pictures");
            const auto& states = screen_image_states(el.kind);
            for (const auto& [state, v] : im.items()) {
                if (!known(states, state))
                    throw ScreenError(in + ": a " + el.kind + " has no '" + state + "' picture");
                if (!v.is_string() || !v.get<std::string>().starts_with("ui:"))
                    throw ScreenError(in + ": its '" + state +
                                      "' picture isn't one from the Asset Library's GUI section");
                el.images[state] = v.get<std::string>();
            }
        }
        el.look = string(e, "look", "", in);
        el.enabled = flag(e, "enabled", true, in);
        el.binds = string(e, "binds", "", in);
        if (!el.binds.empty()) {
            const bool volume = el.binds.starts_with("volume:") && el.kind == "slider" &&
                                known(screen_buses(), el.binds.substr(7));
            const bool key = el.kind == "button" && rebinds(el.binds);
            // (a portal menu's parts: its name, its destinations, what it says)
            const bool video = el.kind == "check" && el.binds == "video:vsync";
            const bool portal = (el.kind == "field" && el.binds == "portal:name") ||
                                (el.kind == "list" && el.binds == "portal:destinations") ||
                                (el.kind == "text" && el.binds == "portal:said");
            const bool worlds = known(screen_world_binds(el.kind), el.binds);
            if (!volume && !key && !portal && !video && !worlds)
                throw ScreenError(in + ": it can't be bound to '" + el.binds +
                                  "' (a slider to volume:<bus>, a button to key:<action> or "
                                  "pad:<action>, an axis's way to key:<action>:+ or :-; a "
                                  "portal menu's field to portal:name, its list to "
                                  "portal:destinations, a text to portal:said; a check to "
                                  "video:vsync; or one of the worlds' and characters' parts)");
        }
        el.group = string(e, "group", "", in);
        if (e.contains("style")) {
            const json& st = e.at("style");
            if (!st.is_object()) throw ScreenError(in + ": 'style' isn't a set of settings");
            if (st.contains("font_size")) el.style.font_size = number(st, "font_size", 18.0, in);
            el.style.color = rgba(st, "color", in);
            el.style.background = rgba(st, "background", in);
            el.style.border = rgba(st, "border", in);
            if (st.contains("border_width"))
                el.style.border_width = number(st, "border_width", 0.0, in);
            if (st.contains("radius")) el.style.radius = number(st, "radius", 0.0, in);
            el.style.align = string(st, "align", "", in);
            if (!el.style.align.empty() && el.style.align != "left" && el.style.align != "center" &&
                el.style.align != "right")
                throw ScreenError(in + ": no alignment '" + el.style.align + "'");
            el.style.bold = flag(st, "bold", false, in);
            el.style.italic = flag(st, "italic", false, in);
            el.style.font = string(st, "font", "", in);
            if (!el.style.font.empty() && el.style.font != "Inconsolata" &&
                el.style.font != "OpenDyslexic" && !el.style.font.starts_with("ui:"))
                throw ScreenError(in + ": no font '" + el.style.font +
                                  "' (Inconsolata, OpenDyslexic, or one from the Asset "
                                  "Library's Fonts)");
        }
        if (e.contains("action")) {
            const json& a = e.at("action");
            if (!a.is_object()) throw ScreenError(in + ": 'action' isn't a set of settings");
            el.action = string(a, "do", "none", in);
            if (!known(screen_actions(), el.action))
                throw ScreenError(in + ": no action '" + el.action +
                                  "' (none, close, open, quit, respawn, event, reset_controls, "
                                  "rename, or a world's, character's or save slot's)");
            el.target = string(a, "screen", "", in);
            if (el.action == "open" && el.target.empty())
                throw ScreenError(in + ": it opens a screen but doesn't say which");
        }
        el.min = number(e, "min", 0.0, in);
        el.max = number(e, "max", 1.0, in);
        el.step = std::max(0.0, number(e, "step", 0.0, in));
        if (el.kind == "check" || el.kind == "option")
            el.value = flag(e, "value", false, in) ? 1.0 : 0.0;
        else
            el.value = number(e, "value", el.min, in);
        if (el.kind == "slider" && el.max <= el.min)
            throw ScreenError(in + ": its most isn't above its least");
        el.editable = flag(e, "editable", false, in);
        el.scroll = flag(e, "scroll", false, in);
        el.lines = std::clamp(static_cast<int>(number(e, "lines", 1.0, in)), 1, 20);
        if (el.kind == "field" && el.binds.find(':') != std::string::npos &&
            !el.binds.starts_with("portal:"))
            el.editable = true;  // (a world's or a character's: typed in)
        if (el.kind == "panel") panels.insert(el.id);
        s.elements.push_back(std::move(el));
    }
    return s;
}

std::vector<std::string> screen_images(const ScreenDef& screen) {
    std::vector<std::string> out;
    const auto add = [&](const std::string& image) {
        if (!image.empty() && std::find(out.begin(), out.end(), image) == out.end())
            out.push_back(image);
    };
    add(screen.image);
    for (const ScreenElement& e : screen.elements) {
        add(e.image);
        for (const auto& [state, image] : e.images) add(image);
    }
    for (const ScreenElement& e : screen.elements)  // (the design's, after the screen's own)
        for (const std::string& picture : design_pictures(screen, e)) add(picture);
    return out;
}

std::string default_font_for(const DefaultFonts& fonts, const std::string& kind) {
    if (kind == "button" || kind == "check" || kind == "option") return fonts.captions;
    if (kind == "text") return fonts.text;
    if (kind == "field" || kind == "list") return fonts.entries;
    return "";
}

bool is_font_name(const std::string& font) {
    return font.empty() || font == "Inconsolata" || font == "OpenDyslexic" ||
           font.starts_with("ui:");
}

std::vector<std::string> screen_fonts(const ScreenDef& screen) {
    std::vector<std::string> out;
    for (const ScreenElement& e : screen.elements) {
        const std::string& font =
            e.style.font.empty() ? default_font_for(screen.fonts, e.kind) : e.style.font;
        // (a Library font, or a language pack's own: "lang:<code>", set by the game)
        if ((font.starts_with("ui:") || font.starts_with("lang:")) &&
            std::find(out.begin(), out.end(), font) == out.end())
            out.push_back(font);
    }
    return out;
}

std::string screen_font_family(const std::string& font) {
    std::string out = "font_";  // (letters, digits and underscores: an RCSS name)
    for (const char c : font) out += std::isalnum(static_cast<unsigned char>(c)) ? c : '_';
    return out;
}

std::string screen_image_name(const std::string& content) {
    // (letters, digits and a few marks: it goes in a URL)
    std::string out = "screen_";
    for (const char c : content)
        out += (std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-') ? c : '_';
    return out;
}

std::string rml_escape(const std::string& text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            case '&':
                out += "&amp;";
                break;
            case '"':
                out += "&quot;";
                break;
            default:
                out += c;
        }
    }
    return out;
}

namespace {

// Where an element sits on its parent: left/top as a share of the parent, then a margin.
std::string placement(const ScreenElement& e) {
    if (e.anchor == "fill")
        return "left: " + dp(e.x) + "; top: " + dp(e.y) + "; right: " + dp(e.x) +
               "; bottom: " + dp(e.y) + ";";
    const std::string& a = e.anchor;
    const double across = a.ends_with("left") ? 0.0 : a.ends_with("right") ? 1.0 : 0.5;
    const double down = a.starts_with("top") ? 0.0 : a.starts_with("bottom") ? 1.0 : 0.5;
    return "left: " + num(across * 100.0) + "%; top: " + num(down * 100.0) +
           "%; margin-left: " + dp(e.x - across * e.w) + "; margin-top: " + dp(e.y - down * e.h) +
           "; width: " + dp(e.w) + "; height: " + dp(e.h) + ";";
}

std::string look(const ScreenElement& e) {
    const ScreenStyle& s = e.style;
    std::string out;
    if (!e.image.empty() && e.kind != "button")  // (a button's: in the screen's rules)
        out += " decorator: image(midgard://image/" + screen_image_name(e.image) + " fill);";
    if (s.font_size) out += " font-size: " + dp(*s.font_size) + ";";
    if (s.color) out += " color: " + colour(*s.color) + ";";
    if (s.background) out += " background-color: " + colour(*s.background) + ";";
    if (s.border || s.border_width)
        out += " border: " + dp(s.border_width.value_or(2.0)) + " " +
               colour(s.border.value_or(Rgba{0.27, 0.33, 0.43, 1.0})) + ";";
    if (s.radius) out += " border-radius: " + dp(*s.radius) + ";";
    if (!s.align.empty()) out += " text-align: " + s.align + ";";
    if (s.bold) out += " font-weight: bold;";
    if (s.italic) out += " font-style: italic;";
    if (!s.font.empty())
        out +=
            " font-family: " +
            (s.font.starts_with("ui:") || s.font.starts_with("lang:") ? screen_font_family(s.font)
                                                                      : s.font) +
            ";";
    return out;
}

// An element drawn from the design that can't hold the skin itself (a text box, a list): a box in
// its place holding it, which fills the box, and the skin after it (it shows through behind: the
// design's rules give the control a higher layer, and its states move the skin by sibling).
std::string design_open(const std::string& from, const ScreenElement& e) {
    return "<div class=\"" + design_class(from) +
           "\" style=\"position: absolute; box-sizing: border-box; " + placement(e) + "\">";
}

std::string design_fill(const ScreenElement& e) {
    // (the design draws the box: a border, fill or corner of the element's own style would be
    // drawn over it; its text keeps its style)
    ScreenElement bare = e;
    bare.style.border.reset();
    bare.style.border_width.reset();
    bare.style.background.reset();
    bare.style.radius.reset();
    return "position: absolute; box-sizing: border-box; left: 0dp; top: 0dp; width: 100%;"
           " height: 100%;" +
           look(bare);
}

const char* const kSkin = "<div class=\"skin\"></div>";

// What a text on a panel drawn from the design takes from it. A text that starts in the panel's
// header band (a title at the top) is fitted into the band, in the screen's own colour unless it
// names one (the design's header text is light); any other text takes the body's colour (dark on
// a light body) when it names none. "" when no design panel holds it.
std::string panel_text_style(const ScreenDef& screen, const ScreenElement& e) {
    if (!screen.design || screen.design->scales.empty()) return "";
    const ScreenElement* parent = screen.find(e.parent);
    const ScreenElement* up = parent;
    for (int depth = 0; up && depth < 8; ++depth, up = screen.find(up->parent)) {
        const std::string from = design_look(screen, *up);
        if (from.empty()) continue;
        const double scale = screen.design->scales.front();
        const DesignPicture* p = screen.design->find(from, "normal", scale);
        if (!p) return "";
        if (p->text_rect && up == parent && e.anchor.starts_with("top")) {
            const double top = (p->text_rect->at(1) - p->element_rect[1]) / scale;
            const double height = p->text_rect->at(3) / scale;
            if (e.y < top + height) {  // (in the header band: fitted to it)
                const double size = std::min(e.style.font_size.value_or(20.0), height * 0.75);
                return " margin-top: " + dp(top) + "; height: " + dp(height) +
                       "; line-height: " + dp(height) + "; font-size: " + dp(size) + ";";
            }
        }
        if (e.style.color || !p->content_colour) return "";
        return " color: " + colour(*p->content_colour) + ";";
    }
    return "";
}

// A slider drawn from the design: the control over all of it (so it takes the pointer and the
// keys), then the track, then a "travel" as long as the thumb's centre goes, holding the fill (up
// to the thumb's centre) and a "mark" at the value with the thumb on it. The game moves the
// mark and the fill as the value changes (screens.cpp), as percentages of the travel.
double slider_fraction(const ScreenElement& e) {
    const double span = e.max - e.min;
    return span > 0.0 ? std::clamp((e.value - e.min) / span, 0.0, 1.0) * 100.0 : 0.0;
}

void write(const ScreenDef& screen, const std::string& parent, std::string& out,
           const std::string& indent) {
    for (const ScreenElement& e : screen.elements) {
        if (e.parent != parent) continue;
        const std::string id = "el-" + rml_escape(e.id);
        const std::string style =
            "position: absolute; box-sizing: border-box; " + placement(e) + look(e);
        if (e.kind == "panel") {
            const std::string from = design_look(screen, e);
            // (drawn from the design: its own border, fill and corners would show past it)
            std::string panel_style = style;
            if (!from.empty()) {
                ScreenElement bare = e;
                bare.style.border.reset();
                bare.style.border_width.reset();
                bare.style.background.reset();
                bare.style.radius.reset();
                panel_style =
                    "position: absolute; box-sizing: border-box; " + placement(e) + look(bare);
            }
            out += indent + "<div id=\"" + id + "\" class=\"panel" +
                   (from.empty() ? "" : " " + design_class(from)) + "\" style=\"" + panel_style +
                   (e.scroll ? " overflow-x: hidden; overflow-y: auto;" : "") + "\">\n";
            if (!from.empty()) out += indent + "    <div class=\"skin\"></div>\n";
            if (e.scroll) {
                // (what it holds sits in a box in the flow, as tall as the lowest of it: that is
                // what scrolls; boxes placed absolutely aren't clipped by their container)
                double bottom = 0.0;
                for (const ScreenElement& c : screen.elements)
                    if (c.parent == e.id) bottom = std::max(bottom, c.y + c.h);
                out += indent +
                       "    <div style=\"position: relative; width: 100%; height: " + dp(bottom) +
                       ";\">\n";
                write(screen, e.id, out, indent + "        ");
                out += indent + "    </div>\n";
            } else {
                write(screen, e.id, out, indent + "    ");
            }
            out += indent + "</div>\n";
        } else if (e.kind == "image") {
            out +=
                indent + "<div id=\"" + id + "\" class=\"image\" style=\"" + style + "\"></div>\n";
        } else if (e.kind == "text") {
            out += indent + "<div id=\"" + id + "\" class=\"text\" style=\"" + style +
                   panel_text_style(screen, e) + "\">" + rml_escape(e.text) + "</div>\n";
        } else if (e.kind == "button") {
            // (the text in the button's middle: a flex row, centred; drawn from the interface
            // design, a skin inside it takes the design's pictures and its class the rest)
            const std::string from = design_look(screen, e);
            const std::string classes = (from.empty() ? "" : design_class(from)) +
                                        (from.empty() || e.enabled ? "" : " ") +
                                        (e.enabled ? "" : "disabled");
            out += indent + "<button id=\"" + id + "\"" +
                   (classes.empty() ? "" : " class=\"" + classes + "\"") +
                   (e.enabled ? "" : " disabled=\"\"") + " style=\"" + style +
                   " display: flex; align-items: center; justify-content: center;" +
                   (from.empty() ? " padding: 0dp 8dp;" : "") + "\">" +
                   (from.empty() ? "" : "<div class=\"skin\"></div>") + "<span>" +
                   rml_escape(e.text) + "</span></button>\n";
        } else if (e.kind == "slider" && !design_look(screen, e).empty()) {
            const double percent = slider_fraction(e);
            out +=
                indent + design_open(design_look(screen, e), e) + "<input type=\"range\" id=\"" +
                id + "\"" + (e.enabled ? "" : " disabled=\"\"") + " min=\"" + num(e.min) +
                "\" max=\"" + num(e.max) + "\" step=\"" +
                num(e.step > 0.0 ? e.step : (e.max - e.min) / 100.0) + "\" value=\"" +
                num(std::clamp(e.value, e.min, e.max)) + "\"/>" + kSkin +
                "<div class=\"travel\"><div class=\"fill\" style=\"right: " + num(100.0 - percent) +
                "%;\"></div><div class=\"mark\" style=\"left: " + num(percent) +
                "%;\"><div class=\"thumb\"></div></div></div></div>\n";
        } else if (e.kind == "slider") {
            out += indent + "<input type=\"range\" id=\"" + id + "\"" +
                   (e.enabled ? "" : " disabled=\"\"") + " min=\"" + num(e.min) + "\" max=\"" +
                   num(e.max) + "\" step=\"" +
                   num(e.step > 0.0 ? e.step : (e.max - e.min) / 100.0) + "\" value=\"" +
                   num(std::clamp(e.value, e.min, e.max)) + "\" style=\"" + style + "\"/>\n";
        } else if (e.kind == "field" && e.lines > 1) {
            // (a text box of a few lines: a world's description)
            const std::string from = design_look(screen, e);
            out += indent + (from.empty() ? "" : design_open(from, e)) +
                   "<textarea class=\"field\" id=\"" + id + "\" rows=\"" + std::to_string(e.lines) +
                   "\" maxlength=\"400\"" + (e.editable ? "" : " disabled=\"\"") + " style=\"" +
                   (from.empty() ? style : design_fill(e)) + "\">" + rml_escape(e.text) +
                   "</textarea>" + (from.empty() ? "" : std::string(kSkin) + "</div>") + "\n";
        } else if (e.kind == "field") {
            // (a text box: read-only unless editable, or until something makes it so, such
            // as a portal menu's Rename)
            const std::string from = design_look(screen, e);
            out += indent + (from.empty() ? "" : design_open(from, e)) +
                   "<input type=\"text\" class=\"field\" id=\"" + id + "\" maxlength=\"40\"" +
                   (e.editable ? "" : " disabled=\"\"") + " value=\"" + rml_escape(e.text) +
                   "\" style=\"" + (from.empty() ? style : design_fill(e)) + "\"/>" +
                   (from.empty() ? "" : std::string(kSkin) + "</div>") + "\n";
        } else if (e.kind == "list") {
            // (rows the game fills, such as a portal menu's destinations: three to show its look
            // until then, in the Menu editor)
            const std::string from = design_look(screen, e);
            out += indent + (from.empty() ? "" : design_open(from, e)) + "<div id=\"" + id +
                   "\" class=\"list\" style=\"" + (from.empty() ? style : design_fill(e)) +
                   " overflow-y: auto;\">";
            for (const char* row : {"First place", "Second place", "Third place"})
                out += "<button class=\"row\">" + std::string(row) + "</button>";
            out += "</div>" + (from.empty() ? "" : std::string(kSkin) + "</div>") + "\n";
        } else if (e.kind == "check" || e.kind == "option") {
            // (the box is "el-<id>-box" inside it: the element's own id is the whole row's; an
            // option's box is a radio button, one of its group's)
            const std::string box = e.kind == "check"
                                        ? std::string("checkbox\"")
                                        : "radio\" name=\"" +
                                              rml_escape(e.group.empty() ? "options" : e.group) +
                                              "\" value=\"" + rml_escape(e.id) + "\"";
            // (drawn from the design: the box is a square as tall as the row, holding the input
            // and the skin)
            const std::string from = design_look(screen, e);
            const std::string side = dp(e.h > 0.0 ? e.h : 28.0);
            if (e.kind == "option" && !from.empty() && design_type(*screen.design, from) == "tab") {
                // (drawn as a tab: the whole element is the tab, its radio button invisible over
                // all of it, the skin and the text after it; chosen, it is the selected tab)
                out += indent + "<div id=\"" + id + "\" class=\"option " + design_class(from) +
                       "\" style=\"" + style +
                       " display: flex; align-items: center; justify-content: center;\">" +
                       "<input type=\"" + box + " id=\"" + id + "-box\"" +
                       (e.value != 0.0 ? " checked=\"\"" : "") +
                       (e.enabled ? "" : " disabled=\"\"") + "/>" + kSkin + "<span>" +
                       rml_escape(e.text) + "</span></div>\n";
                continue;
            }
            out += indent + "<div id=\"" + id + "\" class=\"" + e.kind +
                   (from.empty() ? "" : " " + design_class(from)) + "\" style=\"" + style +
                   " display: flex; align-items: center;\">" +
                   (from.empty() ? ""
                                 : "<span class=\"tickbox\" style=\"position: relative; flex: 0 0"
                                   " auto; width: " +
                                       side + "; height: " + side + ";\">") +
                   "<input type=\"" + box + " id=\"" + id + "-box\"" +
                   (e.value != 0.0 ? " checked=\"\"" : "") + (e.enabled ? "" : " disabled=\"\"") +
                   " style=\"" + (from.empty() ? "flex: 0 0 auto;" : "") + "\"/>" +
                   (from.empty() ? "" : std::string(kSkin) + "</span>") +
                   "<span style=\"margin-left: 10dp;\">" + rml_escape(e.text) + "</span></div>\n";
        }
    }
}

// The sprites a baked picture is cut into: the whole picture, and the middle that stretches.
std::string design_sprite(const Design& d, const DesignPicture& p) {
    return "dz_" + css_name(d.id + "_" + p.file);
}

// A slider's rules (see slider_fraction): the track stretches along its length, the fill
// likewise from the left end to the thumb's centre, the thumb is a picture that slides. The
// control's own bar is as wide as the thumb (so its travel is the one drawn) and invisible.
void design_slider_rules(const Design& d, const std::string& id, std::string& out) {
    const std::string cls = "." + design_class(id);
    const std::string input = cls + " > input";
    out += "        " + input +
           " { position: absolute; left: 0dp; top: 0dp; width: 100%; height: 100%; margin: 0dp;"
           " min-width: 0dp; z-index: 1; }\n";
    out += "        " + input + ":disabled { opacity: 1; }\n";
    out += "        " + input +
           " slidertrack { margin-top: 0dp; height: 100%; background-color: #00000000;"
           " border-radius: 0dp; }\n";
    out += "        " + input + " sliderbar, " + input +
           ":focus-visible sliderbar { height: 100%; background-color: #00000000;"
           " border-width: 0dp; border-radius: 0dp; }\n";
    out += "        " + cls + " > .skin, " + cls + " > .travel, " + cls + " .fill, " + cls +
           " .thumb { position: absolute; pointer-events: none; }\n";
    out += "        " + cls + " > .travel { top: 0dp; bottom: 0dp; }\n";
    out += "        " + cls + " .mark { position: absolute; top: 0dp; bottom: 0dp; width: 0dp; }\n";
    const char* states[] = {"normal", "hover", "selected", "disabled"};
    const char* pseudo[] = {"", ":hover", ":active", ":disabled"};
    for (size_t k = 0; k < d.scales.size(); ++k) {
        const double scale = d.scales[k];
        const DesignPicture* track = d.find(id, "normal", scale, "track");
        const DesignPicture* fill = d.find(id, "normal", scale, "fill");
        const DesignPicture* thumb = d.find(id, "normal", scale, "thumb");
        if (!track || !fill || !thumb || !track->layer_rect || !fill->layer_rect ||
            !thumb->layer_rect)
            continue;
        const auto length = [&](double px) { return dp(px / scale); };
        const IntRect& er = track->element_rect;
        const IntRect &t = *track->layer_rect, &f = *fill->layer_rect, &b = *thumb->layer_rect;
        // (a layer's place: from the element's centre line, so the element can be any height)
        const auto middle = [&](const IntRect& r) {
            return " top: 50%; margin-top: " + length(r[1] - er[1] - er[3] / 2.0) +
                   "; height: " + length(r[3]) + ";";
        };
        if (k > 0) out += "        @media (min-resolution: " + num(scale) + "x) {\n";
        const std::string at = k > 0 ? "            " : "        ";
        out += at + input + " sliderbar { width: " + length(er[3]) + "; }\n";
        out += at + cls + " > .travel { left: " + length(er[3] / 2.0) +
               "; right: " + length(er[3] / 2.0) + "; }\n";
        out += at + cls + " > .skin { left: " + length(t[0] - er[0]) +
               "; right: " + length(er[0] + er[2] - t[0] - t[2]) + ";" + middle(t) + " }\n";
        out += at + cls + " .fill { left: " + length(f[0] - er[0] - er[3] / 2.0) + ";" + middle(f) +
               " }\n";
        out += at + cls + " .thumb { left: " + length(b[0] - (er[0] + er[2] / 2.0)) +
               "; width: " + length(b[2]) + ";" + middle(b) + " }\n";
        for (int s = 0; s < 4; ++s) {
            const auto layer = [&](const char* name) {
                const DesignPicture* p = d.find(id, states[s], scale, name);
                return p ? p : d.find(id, "normal", scale, name);
            };
            const std::string from = s == 0 ? cls + " > " : input + pseudo[s] + " ~ ";
            for (const char* name : {"track", "fill", "thumb"}) {
                const DesignPicture* p = layer(name);
                if (!p) continue;
                const std::string sprite = design_sprite(d, *p);
                const std::string where = std::string(name) == "track" ? from + ".skin"
                                          : std::string(name) == "fill"
                                              ? from + ".travel > .fill"
                                              : from + ".travel > .mark > .thumb";
                const std::string decorator =
                    p->slice ? " decorator: ninepatch(" + sprite + "_o, " + sprite + "_i);"
                             : " decorator: image(" + sprite + "_o fill);";
                out += at + where + " {" + decorator + " }\n";
                if (s == 1)  // (a key or the gamepad on it: shown as the pointer on it)
                    out += at +
                           std::string(where).replace(where.find(":hover"), 6, ":focus-visible") +
                           " {" + decorator + " }\n";
            }
        }
        if (k > 0) out += "        }\n";
    }
}

// The rules for a tab drawn by an option (see write): the control over all of it, the skin
// following its state (chosen is the selected tab), the text in the picture's colour for it.
// (A button drawn as a tab takes the button rules.)
void design_tab_option_rules(const Design& d, const std::string& id, std::string& out) {
    const std::string cls = "." + design_class(id);
    const std::string input = cls + " > input";
    out += "        " + input +
           " { position: absolute; left: 0dp; top: 0dp; width: 100%; height: 100%; margin: 0dp;"
           " z-index: 1; min-height: 0dp; opacity: 0; }\n";
    out += "        " + input + ":disabled { opacity: 0; }\n";
    out +=
        "        " + input + " ~ span { position: relative; z-index: 1; pointer-events: none; }\n";
    const char* states[] = {"normal", "hover", "selected", "disabled"};
    const char* pseudo[] = {"", ":hover", ":checked", ":disabled"};
    for (size_t k = 0; k < d.scales.size(); ++k) {
        const double scale = d.scales[k];
        if (!d.find(id, "normal", scale)) continue;
        if (k > 0) out += "        @media (min-resolution: " + num(scale) + "x) {\n";
        const std::string at = k > 0 ? "            " : "        ";
        for (int s = 1; s < 4; ++s) {  // (normal's are the button rules': the same selectors)
            const DesignPicture* p = d.find(id, states[s], scale);
            if (!p) continue;  // (no such state: the one before shows)
            const std::string sprite = design_sprite(d, *p);
            out += at + input + pseudo[s] + " ~ .skin { decorator: ninepatch(" + sprite + "_o, " +
                   sprite + "_i); }\n";
            out += at + input + pseudo[s] + " ~ span { color: " + colour(p->text_colour) + "; }\n";
        }
        if (k > 0) out += "        }\n";
    }
}

// Style rules for the elements drawn from the design. A picture is baked at each UI scale; the
// one baked for the display's scale (RmlUi's "resolution") is drawn one to one, the least for any
// scale below it. Lengths are in dp: a picture's pixels at its baked scale divided by that scale.
// The picture is wider than its element (shadows, raised edges): a "skin" inside the element
// reaches out to it by the amounts the design says and takes its pictures, so the element keeps
// its own size and place; the text's padding is where the design wants it. What the skin shows
// follows the element's state: a button's own, a text box's by its control (the skin follows
// it), a list's by the pointer, a tick box's by its input.
std::string design_rules(const ScreenDef& screen) {
    if (!screen.design) return "";
    const Design& d = *screen.design;
    std::set<std::string> looks;
    for (const ScreenElement& e : screen.elements) {
        const std::string id = design_look(screen, e);
        if (!id.empty()) looks.insert(id);
    }
    std::string out;
    for (const std::string& id : looks) {
        const std::string cls = "." + design_class(id);
        std::string type;
        for (const DesignPicture& p : d.pictures)
            if (p.element == id) {
                type = p.type;
                break;
            }
        const bool button = type == "button" || type == "tab",
                   box = type == "panel" || type == "canvas",
                   entry = type == "textentry" || type == "textarea", list = type == "list",
                   tick = type == "checkbox" || type == "radio";
        for (const DesignPicture& p : d.pictures) {
            if (p.element != id) continue;
            const std::string sprite = design_sprite(d, p);
            out += "        @spritesheet " + sprite + " { src: midgard://image/" +
                   screen_image_name(d.content_id(p)) + "; resolution: " + num(p.scale) + "x; " +
                   sprite + "_o: 0px 0px " + std::to_string(p.width) + "px " +
                   std::to_string(p.height) + "px;";
            if (p.slice)
                out += " " + sprite + "_i: " + std::to_string((*p.slice)[0]) + "px " +
                       std::to_string((*p.slice)[1]) + "px " +
                       std::to_string(p.width - (*p.slice)[0] - (*p.slice)[2]) + "px " +
                       std::to_string(p.height - (*p.slice)[1] - (*p.slice)[3]) + "px;";
            out += " }\n";
        }
        if (type == "slider") {
            design_slider_rules(d, id, out);
            continue;
        }
        if (type == "tab") design_tab_option_rules(d, id, out);
        // The skin's selector in each state (normal, hover, selected, disabled; none where the
        // element has no such state), and the part that takes the colours.
        std::string skin[4], fore[4], pad;
        const std::string input = cls + " > .tickbox > input";
        if (button) {
            const char* s[] = {"", ":hover", ":active", ".disabled"};
            for (int i = 0; i < 4; ++i) skin[i] = cls + s[i] + " > .skin", fore[i] = cls + s[i];
            pad = cls;
        } else if (box) {
            skin[0] = cls + " > .skin";
        } else if (entry) {
            const char* s[] = {"", ":hover", ":focus", ":disabled"};
            skin[0] = cls + " > .skin";
            for (int i = 0; i < 4; ++i) {
                if (i > 0) skin[i] = cls + " > .field" + s[i] + " ~ .skin";
                fore[i] = cls + " > .field" + s[i];
            }
            pad = cls + " > .field";
        } else if (list) {
            skin[0] = cls + " > .skin";
            skin[1] = cls + ":hover > .skin";
            fore[0] = cls + " .row";
            pad = cls + " > .list";
        } else if (tick) {
            const char* s[] = {"", ":hover", ":checked", ":disabled"};
            skin[0] = cls + " > .tickbox > .skin";
            for (int i = 0; i < 4; ++i) {
                if (i > 0) skin[i] = input + s[i] + " ~ .skin";
                fore[i] = input + s[i];
            }
        }
        // (clear what the base style gives each control in each state: it outranks a class)
        const std::string bare =
            " background-color: #00000000; border-width: 0dp; border-radius: 0dp;";
        out += "        " + skin[0] + " { position: absolute; pointer-events: none; }\n";
        if (button) {
            out += "        " + cls + " {" + bare + " }\n";
            out += "        " + cls + " > span { position: relative; z-index: 1; }\n";
        } else if (box) {
            out += "        " + cls + " {" + bare + " }\n";
        } else if (entry) {
            out += "        " + cls + " > .field { z-index: 1; min-height: 0dp; }\n";
        } else if (list) {
            out += "        " + cls + " > .list { z-index: 1; min-height: 0dp; }\n";
            out += "        " + cls + " .row { min-height: 44dp; }\n";
            // (a row the pointer is on, and the chosen one: the design's button face, as a tint
            // and in full, with the button's text on it)
            const bool borrowed = d.select_colour.has_value();
            const Rgba face = borrowed ? Rgba{(*d.select_colour)[0], (*d.select_colour)[1],
                                              (*d.select_colour)[2], 1.0}
                                       : Rgba{1.0, 1.0, 1.0, 1.0};
            Rgba tint = face;
            tint[3] = borrowed ? 0.45 : 0.15;
            out += "        " + cls + " .row:hover, " + cls +
                   " .row:active { background-color: " + colour(tint) + "; }\n";
            if (borrowed) {
                out += "        " + cls +
                       " > .list .row.selected { background-color: " + colour(face) +
                       "; border-color: #00000000;" +
                       (d.select_text ? " color: " + colour(*d.select_text) + ";" : "") + " }\n";
            }
        } else if (tick) {
            out += "        " + input +
                   " { position: absolute; left: 0dp; top: 0dp; width: 100%; height: 100%;"
                   " margin: 0dp; z-index: 1; min-height: 0dp; }\n";
        }
        if (entry || list) {  // (their scrollbars: no track, a thumb in the text's colour)
            const DesignPicture* first = d.find(id, "normal", d.scales.front());
            Rgba thumb = first ? first->text_colour : Rgba{1.0, 1.0, 1.0, 1.0};
            thumb[3] = 0.45;
            const std::string bars =
                (entry ? cls + " > .field" : cls + " > .list") + " scrollbarvertical";
            out += "        " + bars + " slidertrack { background-color: #00000000; }\n";
            out += "        " + bars + " sliderbar { background-color: " + colour(thumb) + "; }\n";
        }
        const char* states[] = {"normal", "hover", "selected", "disabled"};
        for (size_t k = 0; k < d.scales.size(); ++k) {
            const double scale = d.scales[k];
            const auto pick = [&](int state) {  // (a state the design lacks looks like the next)
                for (int s = state; s >= 0; s = s == 3 ? 0 : s - 1) {
                    const DesignPicture* p = d.find(id, states[s], scale);
                    if (p) return p;
                    if (s == 0) break;
                }
                return static_cast<const DesignPicture*>(nullptr);
            };
            const DesignPicture* normal = pick(0);
            if (!normal) continue;
            if (k > 0) out += "        @media (min-resolution: " + num(scale) + "x) {\n";
            const std::string at = k > 0 ? "            " : "        ";
            const auto length = [&](int px) { return dp(px / scale); };
            const IntRect& er = normal->element_rect;
            const int right = normal->width - er[0] - er[2], below = normal->height - er[1] - er[3];
            if (tick) {  // (a box of any size: the skin reaches out in parts of it)
                const auto share = [&](int px, int of) {
                    return num(-100.0 * px / std::max(1, of)) + "%";
                };
                out += at + skin[0] + " { left: " + share(er[0], er[2]) +
                       "; top: " + share(er[1], er[3]) + "; right: " + share(right, er[2]) +
                       "; bottom: " + share(below, er[3]) + "; }\n";
            } else {
                out += at + skin[0] + " { left: " + length(-er[0]) + "; top: " + length(-er[1]) +
                       "; right: " + length(-right) + "; bottom: " + length(-below) + "; }\n";
            }
            if (tick)  // (the label beside the box: in the design's text colour for it)
                out += at + cls + " { color: " + colour(normal->text_colour) + "; }\n";
            // (the text: where the design puts it inside the element)
            if (normal->text_rect && !pad.empty()) {
                const IntRect& t = *normal->text_rect;
                out += at + pad + " { padding: " + length(std::max(0, t[1] - er[1])) + " " +
                       length(std::max(0, er[0] + er[2] - t[0] - t[2])) + " " +
                       length(std::max(0, er[1] + er[3] - t[1] - t[3])) + " " +
                       length(std::max(0, t[0] - er[0])) + "; }\n";
            }
            for (int s = 0; s < 4; ++s) {
                const DesignPicture* p = pick(s);
                if (!p || skin[s].empty()) continue;
                const std::string sprite = design_sprite(d, *p);
                const std::string decorator =
                    tick ? " decorator: image(" + sprite + "_o fill);"
                         : " decorator: ninepatch(" + sprite + "_o, " + sprite + "_i);";
                out += at + skin[s] + " {" + decorator + " }\n";
                if (!fore[s].empty() && !box)
                    out += at + fore[s] + " {" +
                           (tick ? "" : " color: " + colour(p->text_colour) + ";") + bare +
                           (s == 3 ? " opacity: 1;" : "") + " }\n";
                if (s == 1 && button)  // (a key or the gamepad on it: shown as the pointer on it)
                    out += at + cls + ":focus-visible > .skin {" + decorator + " }\n";
                if (s == 1 && tick)
                    out += at + input + ":focus-visible ~ .skin {" + decorator + " }\n";
            }
            if (k > 0) out += "        }\n";
        }
    }
    return out;
}

// The pictures that change with an element's state (a button hovered or pressed, a box
// ticked), and the screen's own picture: style rules, by the elements' ids.
std::string rules(const ScreenDef& screen) {
    const auto picture = [](const std::string& image) {
        return "decorator: image(midgard://image/" + screen_image_name(image) + " fill);";
    };
    const auto first = [](std::initializer_list<std::string> images) {
        for (const std::string& i : images)
            if (!i.empty()) return i;
        return std::string();
    };
    std::string out;
    if (!screen.image.empty()) out += "        body { " + picture(screen.image) + " }\n";
    for (const ScreenElement& e : screen.elements) {
        const std::string id = "#el-" + e.id;
        const auto state = [&](const char* s) {
            const auto it = e.images.find(s);
            return it == e.images.end() ? std::string() : it->second;
        };
        if (e.kind == "button") {
            // (each picture with no fill or border of its own, unless its style gives them
            // back: inline, first)
            const std::string bare = "background-color: #00000000; border-width: 0dp; ";
            if (!e.image.empty()) out += "        " + id + " { " + bare + picture(e.image) + " }\n";
            const std::string hover = first({state("hover"), e.image});
            if (!hover.empty())
                out += "        " + id + ":hover { " + bare + picture(hover) + " }\n";
            const std::string pressed = first({state("pressed"), state("hover"), e.image});
            if (!pressed.empty())
                out += "        " + id + ":active { " + bare + picture(pressed) + " }\n";
            const std::string off = first({state("disabled"), e.image});
            // (RmlUi's buttons don't take :disabled: the class says so, as the attribute)
            if (!off.empty())
                out += "        " + id + ".disabled { " + bare + picture(off) + " }\n";
        }
        if ((e.kind == "check" || e.kind == "option") && !e.images.empty()) {
            const std::string off = first({state("unchecked"), state("checked")});
            const std::string on = first({state("checked"), state("unchecked")});
            out += "        " + id + "-box { background-color: #00000000; border-width: 0dp; " +
                   picture(off) + " }\n";
            out += "        " + id + "-box:checked { background-color: #00000000; " + picture(on) +
                   " }\n";
        }
        if (e.kind == "slider") {
            if (!state("track").empty())
                out += "        " + id +
                       " slidertrack { margin-top: 0dp; height: 100%; border-radius: 0dp;"
                       " background-color: #00000000; " +
                       picture(state("track")) + " }\n";
            if (!state("pointer").empty())
                out += "        " + id +
                       " sliderbar { background-color: #00000000; border-width: 0dp; " +
                       picture(state("pointer")) + " }\n";
        }
    }
    return out;
}

}  // namespace

ScreenStyle text_style_from_json(const std::string& text, const std::string& who) {
    const json j = json::parse(text, nullptr, false);
    if (!j.is_object()) throw ScreenError(who + ": its look isn't a set of settings");
    ScreenStyle s;
    if (j.contains("font_size")) {
        if (!j.at("font_size").is_number()) throw ScreenError(who + ": its size isn't a number");
        s.font_size = std::clamp(j.at("font_size").get<double>(), 4.0, 200.0);
    }
    if (j.contains("color")) {
        const json& c = j.at("color");
        if (!c.is_array() || c.size() < 3 || c.size() > 4)
            throw ScreenError(who + ": its colour isn't [r, g, b] or [r, g, b, a]");
        Rgba rgba{0.0, 0.0, 0.0, 1.0};
        for (size_t i = 0; i < c.size(); ++i) {
            if (!c[i].is_number()) throw ScreenError(who + ": its colour isn't numbers");
            rgba[i] = std::clamp(c[i].get<double>(), 0.0, 1.0);
        }
        s.color = rgba;
    }
    s.bold = j.value("bold", false);
    s.italic = j.value("italic", false);
    s.font = j.value("font", std::string());
    if (!s.font.empty() && s.font != "Inconsolata" && s.font != "OpenDyslexic" &&
        !s.font.starts_with("ui:"))
        throw ScreenError(who + ": no font '" + s.font +
                          "' (Inconsolata, OpenDyslexic, or one from the Asset Library's Fonts)");
    return s;
}

std::string text_style_css(const ScreenStyle& s) {
    std::string out;
    if (s.font_size) out += "font-size: " + dp(*s.font_size) + "; ";
    if (s.color) out += "color: " + colour(*s.color) + "; ";
    if (s.bold) out += "font-weight: bold; ";
    if (s.italic) out += "font-style: italic; ";
    if (!s.font.empty())
        out +=
            "font-family: " +
            (s.font.starts_with("ui:") || s.font.starts_with("lang:") ? screen_font_family(s.font)
                                                                      : s.font) +
            "; ";
    return out;
}

const char* default_portal_screen_json() {
    return R"({"role": "portal", "modal": true, "pauses": true, "music": false,
  "background": [0.04, 0.05, 0.08, 0.7],
  "elements": [
    {"id": "panel", "kind": "panel", "anchor": "center", "x": 0, "y": 0, "w": 340, "h": 330,
     "style": {"background": [0.086, 0.106, 0.157, 0.95], "border": [0.69, 0.48, 1.0, 1.0],
               "border_width": 2, "radius": 8}},
    {"id": "title", "kind": "text", "parent": "panel", "anchor": "top_left", "x": 16, "y": 6,
     "w": 308, "h": 38, "text": "Portal",
     "style": {"font_size": 24, "bold": true}},
    {"id": "name", "kind": "field", "parent": "panel", "anchor": "top_left", "x": 16, "y": 48,
     "w": 200, "h": 44, "binds": "portal:name", "style": {"font_size": 16}},
    {"id": "rename", "kind": "button", "parent": "panel", "anchor": "top_left", "x": 224,
     "y": 48, "w": 100, "h": 44, "text": "Rename", "action": {"do": "rename"},
     "style": {"font_size": 16}},
    {"id": "said", "kind": "text", "parent": "panel", "anchor": "top_left", "x": 16, "y": 96,
     "w": 308, "h": 20, "text": "", "binds": "portal:said",
     "style": {"font_size": 14, "italic": true}},
    {"id": "travel", "kind": "text", "parent": "panel", "anchor": "top_left", "x": 16, "y": 118,
     "w": 308, "h": 22, "text": "Travel to",
     "style": {"font_size": 16, "bold": true}},
    {"id": "places", "kind": "list", "parent": "panel", "anchor": "top_left", "x": 16, "y": 142,
     "w": 308, "h": 120, "binds": "portal:destinations",
     "style": {"font_size": 16, "border": [0.23, 0.27, 0.38, 1.0], "border_width": 1}},
    {"id": "close", "kind": "button", "parent": "panel", "anchor": "bottom", "x": 0, "y": -12,
     "w": 308, "h": 44, "text": "Close", "action": {"do": "close"},
     "style": {"font_size": 18}}]})";
}

const ScreenDef& default_portal_screen() {
    static const ScreenDef screen =
        screen_from_json("scr_portal", "Portal menu", default_portal_screen_json());
    return screen;
}

namespace {
// The design's default progress bar, and its track and fill at a scale (null if not both).
std::string hud_bar_element(const Design& d) {
    const auto it = d.defaults.find("progress");
    return it == d.defaults.end() ? "" : it->second;
}
}  // namespace

std::vector<std::string> hud_bar_images(const Design& d) {
    std::vector<std::string> out;
    const std::string id = hud_bar_element(d);
    for (const double scale : d.scales)
        for (const char* layer : {"track", "fill"})
            if (const DesignPicture* p = id.empty() ? nullptr : d.find(id, "normal", scale, layer))
                out.push_back(d.content_id(*p));
    return out;
}

std::string hud_bar_rules(const Design& d) {
    const std::string id = hud_bar_element(d);
    if (id.empty()) return "";
    std::string sheets, rules;
    for (size_t k = 0; k < d.scales.size(); ++k) {
        const double scale = d.scales[k];
        const DesignPicture* track = d.find(id, "normal", scale, "track");
        const DesignPicture* fill = d.find(id, "normal", scale, "fill");
        if (!track || !fill || !track->layer_rect || !fill->layer_rect) continue;
        for (const DesignPicture* p : {track, fill}) {
            const std::string sprite = design_sprite(d, *p);
            sheets += "        @spritesheet " + sprite + " { src: midgard://image/" +
                      screen_image_name(d.content_id(*p)) + "; resolution: " + num(p->scale) +
                      "x; " + sprite + "_o: 0px 0px " + std::to_string(p->width) + "px " +
                      std::to_string(p->height) + "px;";
            if (p->slice)
                sheets += " " + sprite + "_i: " + std::to_string((*p->slice)[0]) + "px " +
                          std::to_string((*p->slice)[1]) + "px " +
                          std::to_string(p->width - (*p->slice)[0] - (*p->slice)[2]) + "px " +
                          std::to_string(p->height - (*p->slice)[1] - (*p->slice)[3]) + "px;";
            sheets += " }\n";
        }
        // (the fill sits inside the track by the amounts the design drew it with; the track's
        // padding keeps it there, so its share is a share of what is left)
        const IntRect &t = *track->layer_rect, &f = *fill->layer_rect;
        const auto length = [&](double px) { return dp(std::max(0.0, px) / scale); };
        const std::string side = length(f[0] - t[0]);
        if (k > 0) rules += "        @media (min-resolution: " + num(scale) + "x) {\n";
        const std::string at = k > 0 ? "            " : "        ";
        const auto decorator = [&](const DesignPicture& p) {
            const std::string sprite = design_sprite(d, p);
            return p.slice ? "ninepatch(" + sprite + "_o, " + sprite + "_i)"
                           : "image(" + sprite + "_o fill)";
        };
        rules += at + "#frame .stat .track { box-sizing: border-box; height: " + length(t[3]) +
                 "; padding: " + length(f[1] - t[1]) + " " + side + " " +
                 length(t[1] + t[3] - f[1] - f[3]) + " " + side +
                 "; margin-top: 3dp; border-width: 0dp; border-radius: 0dp;" +
                 " background-color: #00000000; decorator: " + decorator(*track) + "; }\n";
        rules +=
            at + "#frame .stat .fill { height: " + length(f[3]) +
            "; border-radius: 0dp; background-color: #00000000; decorator: " + decorator(*fill) +
            "; }\n";
        if (k > 0) rules += "        }\n";
    }
    return rules.empty() ? "" : sheets + rules;
}

std::string screen_rml(const ScreenDef& given) {
    ScreenDef screen = given;  // (with the default fonts where an element has none of its own)
    for (ScreenElement& e : screen.elements)
        if (e.style.font.empty()) e.style.font = default_font_for(screen.fonts, e.kind);
    std::string out =
        "<rml>\n<head>\n    <title>" + rml_escape(screen.name) +
        "</title>\n"
        "    <link type=\"text/rcss\" href=\"midgard://base.rcss\"/>\n"
        "    <style>\n"
        "        body { box-sizing: border-box;" +
        (screen.background ? " background-color: " + colour(*screen.background) + ";" : "") +
        " }\n"
        "        #frame { position: relative; width: 100%; height: 100%; }\n"
        "        .panel { background-color: #1c2230f0; border: 1dp #3a4660;"
        " border-radius: 8dp; }\n"
        "        .text { white-space: pre-wrap; }\n"
        "        .field:disabled { opacity: 1; }\n"
        "        .list { padding: 2dp; }\n"
        "        .list .row { display: block; margin: 3dp; text-align: left; }\n"
        "        .list .row.selected { background-color: #4a6a9a; border-color: #ffd27a; }\n"
        "        button.disabled { focus: none; tab-index: none; opacity: 0.6; }\n" +
        design_rules(screen) + rules(screen) +
        "    </style>\n</head>\n<body>\n    <form id=\"frame\">\n";
    write(screen, "", out, "        ");
    out += "    </form>\n</body>\n</rml>\n";
    return out;
}

}  // namespace midgard
