// SPDX-License-Identifier: Apache-2.0
#include "midgard/sky.h"

#include <cmath>
#include <stdexcept>

#include <nlohmann/json.hpp>

namespace midgard {

namespace {

double number(const nlohmann::json& j, const char* key, double fallback, const std::string& who) {
    if (!j.contains(key)) return fallback;
    const nlohmann::json& v = j.at(key);
    if (!v.is_number() || !std::isfinite(v.get<double>()))
        throw std::runtime_error(who + ": '" + key + "' isn't a number");
    return v.get<double>();
}

}  // namespace

SkySettings sky_from_json(const nlohmann::json& j) {
    if (!j.is_object()) throw std::runtime_error("the sky isn't a set of settings");
    SkySettings s;
    if (j.contains("stars")) {
        if (!j.at("stars").is_boolean())
            throw std::runtime_error("the sky: 'stars' isn't true or false");
        s.stars = j.at("stars").get<bool>();
    }
    s.star_brightness = number(j, "star_brightness", s.star_brightness, "the sky");
    s.star_density = number(j, "star_density", s.star_density, "the sky");
    if (j.contains("moons")) {
        const nlohmann::json& moons = j.at("moons");
        if (!moons.is_array()) throw std::runtime_error("the sky: 'moons' isn't a list");
        for (const nlohmann::json& m : moons) {
            if (!m.is_object()) throw std::runtime_error("the sky: a moon isn't a set of settings");
            Moon moon;
            moon.name = m.value("name", std::string());
            const std::string who = "moon '" + (moon.name.empty() ? "?" : moon.name) + "'";
            if (m.contains("image")) {
                if (!m.at("image").is_string())
                    throw std::runtime_error(who + ": 'image' isn't a picture's name");
                moon.image = m.at("image").get<std::string>();
            }
            moon.size = number(m, "size", moon.size, who);
            moon.period = number(m, "period", moon.period, who);
            moon.tilt = number(m, "tilt", moon.tilt, who);
            moon.phase = number(m, "phase", moon.phase, who);
            moon.brightness = number(m, "brightness", moon.brightness, who);
            s.moons.push_back(std::move(moon));
        }
    }
    return s;
}

nlohmann::json sky_to_json(const SkySettings& s) {
    nlohmann::json moons = nlohmann::json::array();
    for (const Moon& m : s.moons) {
        nlohmann::json j = {{"name", m.name}, {"size", m.size},   {"period", m.period},
                            {"tilt", m.tilt}, {"phase", m.phase}, {"brightness", m.brightness}};
        if (!m.image.empty()) j["image"] = m.image;
        moons.push_back(std::move(j));
    }
    return {{"stars", s.stars},
            {"star_brightness", s.star_brightness},
            {"star_density", s.star_density},
            {"moons", std::move(moons)}};
}

std::vector<std::string> sky_problems(const SkySettings& s) {
    std::vector<std::string> out;
    if (s.star_brightness < 0.0 || s.star_brightness > 4.0)
        out.push_back("the stars' brightness isn't 0 to 4");
    if (s.star_density < 0.0 || s.star_density > 1.0)
        out.push_back("how many stars there are isn't 0 to 1");
    if (s.moons.size() > kMaxMoons)
        out.push_back("the sky has " + std::to_string(s.moons.size()) + " moons (4 at most)");
    for (const Moon& m : s.moons) {
        const std::string who = "moon '" + (m.name.empty() ? "?" : m.name) + "'";
        if (m.size <= 0.0 || m.size > 60.0) out.push_back(who + " isn't 0 to 60 degrees across");
        if (m.period <= 0.0) out.push_back(who + " takes no time to go round (its period)");
        if (m.tilt < -90.0 || m.tilt > 90.0) out.push_back(who + "'s tilt isn't -90 to 90");
        if (m.brightness < 0.0 || m.brightness > 4.0)
            out.push_back(who + "'s brightness isn't 0 to 4");
        if (!m.image.empty() && !m.image.starts_with("ui:"))
            out.push_back(who + "'s picture '" + m.image + "' isn't one from the Asset Library");
    }
    return out;
}

}  // namespace midgard
