// SPDX-License-Identifier: Apache-2.0
#include "midgard/ui_design.h"

#include <algorithm>
#include <cmath>

#include <nlohmann/json.hpp>

namespace midgard {
namespace {

using json = nlohmann::json;

IntRect rect_of(const json& j, const std::string& who, const char* what) {
    if (!j.is_array() || j.size() != 4)
        throw DesignError(who + ": its " + what + " isn't four numbers");
    IntRect r{};
    for (size_t i = 0; i < 4; ++i) {
        if (!j[i].is_number()) throw DesignError(who + ": its " + what + " isn't four numbers");
        r[i] = static_cast<int>(std::lround(j[i].get<double>()));
    }
    return r;
}

}  // namespace

Design design_from_json(const std::string& text) {
    const json j = json::parse(text, nullptr, false);
    if (!j.is_object() || j.value("format", 0) != 1)
        throw DesignError("not an interface design's bake.json (format 1)");
    Design d;
    d.id = j.value("design", std::string());
    d.name = j.value("name", d.id);
    if (d.id.empty()) throw DesignError("a design without a name");
    for (const json& s : j.value("scales", json::array()))
        if (s.is_number() && s.get<double>() > 0.0) d.scales.push_back(s.get<double>());
    std::sort(d.scales.begin(), d.scales.end());
    const json defaults = j.value("defaults", json::object());  // (kept: items() looks into it)
    for (const auto& [type, element] : defaults.items())
        if (element.is_string()) d.defaults[type] = element.get<std::string>();
    if (j.contains("selection") && j.at("selection").is_object()) {
        const json& sel = j.at("selection");
        const auto numbers = [](const json& a, size_t n) {
            if (!a.is_array() || a.size() != n) return false;
            for (const json& v : a)
                if (!v.is_number()) return false;
            return true;
        };
        if (sel.contains("colour") && numbers(sel.at("colour"), 3)) {
            std::array<double, 3> c{};
            for (size_t i = 0; i < 3; ++i)
                c[i] = std::clamp(sel.at("colour")[i].get<double>(), 0.0, 1.0);
            d.select_colour = c;
        }
        if (sel.contains("text") && numbers(sel.at("text"), 4)) {
            std::array<double, 4> c{};
            for (size_t i = 0; i < 4; ++i)
                c[i] = std::clamp(sel.at("text")[i].get<double>(), 0.0, 1.0);
            d.select_text = c;
        }
    }
    if (!j.contains("pictures") || !j.at("pictures").is_array())
        throw DesignError(d.id + ": it has no pictures");
    for (const json& p : j.at("pictures")) {
        const std::string who = d.id + ": a picture";
        if (!p.is_object() || !p.value("file", std::string()).size())
            throw DesignError(who + " has no file");
        DesignPicture pic;
        pic.file = p.at("file");
        pic.element = p.value("element", std::string());
        pic.type = p.value("type", std::string());
        pic.state = p.value("state", std::string());
        pic.layer = p.value("layer", std::string());
        pic.scale = p.value("scale", 1.0);
        const json size = p.value("picture", json::array());
        if (!size.is_array() || size.size() != 2 || !size[0].is_number() || !size[1].is_number())
            throw DesignError(pic.file + ": its picture size isn't two numbers");
        pic.width = static_cast<int>(std::lround(size[0].get<double>()));
        pic.height = static_cast<int>(std::lround(size[1].get<double>()));
        pic.element_rect = rect_of(p.value("element_rect", json()), pic.file, "element_rect");
        if (p.contains("text_rect") && !p.at("text_rect").is_null())
            pic.text_rect = rect_of(p.at("text_rect"), pic.file, "text_rect");
        if (p.contains("content_rect") && !p.at("content_rect").is_null())
            pic.content_rect = rect_of(p.at("content_rect"), pic.file, "content_rect");
        if (p.contains("content_colour") && p.at("content_colour").is_array() &&
            p.at("content_colour").size() == 4 && p.at("content_colour")[0].is_number()) {
            std::array<double, 4> c{};
            for (size_t i = 0; i < 4; ++i)
                c[i] = std::clamp(p.at("content_colour")[i].get<double>(), 0.0, 1.0);
            pic.content_colour = c;
        }
        if (p.contains("layer_rect") && !p.at("layer_rect").is_null())
            pic.layer_rect = rect_of(p.at("layer_rect"), pic.file, "layer_rect");
        if (p.contains("slice") && !p.at("slice").is_null())
            pic.slice = rect_of(p.at("slice"), pic.file, "slice");
        if (p.contains("text_colour") && p.at("text_colour").is_array() &&
            p.at("text_colour").size() == 4)
            for (size_t i = 0; i < 4; ++i)
                pic.text_colour[i] = std::clamp(p.at("text_colour")[i].get<double>(), 0.0, 1.0);
        if (pic.width < 1 || pic.height < 1 || pic.scale <= 0.0)
            throw DesignError(pic.file + ": its size or scale is not above zero");
        if (pic.slice && (*pic.slice)[0] + (*pic.slice)[2] >= pic.width)
            throw DesignError(pic.file + ": its corners leave no middle to stretch");
        d.pictures.push_back(std::move(pic));
    }
    return d;
}

const DesignPicture* Design::find(const std::string& element, const std::string& state,
                                  double scale, const std::string& layer) const {
    for (const DesignPicture& p : pictures)
        if (p.element == element && p.state == state && p.layer == layer &&
            std::abs(p.scale - scale) < 1e-6)
            return &p;
    return nullptr;
}

std::string Design::element_for(const std::string& type, const std::string& look) const {
    if (look == "none") return "";
    if (!look.empty()) {
        for (const DesignPicture& p : pictures)
            if (p.element == look && p.type == type) return look;
        return "";  // (an element the design doesn't have, or of another type)
    }
    const auto it = defaults.find(type);
    return it == defaults.end() ? std::string() : it->second;
}

std::string Design::content_id(const DesignPicture& picture) const {
    return "design:" + id + "/" + picture.file;
}

}  // namespace midgard
