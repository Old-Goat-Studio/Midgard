// SPDX-License-Identifier: Apache-2.0
// A world's night sky (the 16 November list's Sky milestone): stars that turn with the planet's
// day, and up to four moons, each its own picture going round on its own orbit, lit by the sun
// (so it has phases), giving a little light at night. A world type's recipe holds it as "sky":
//
//   {"stars": true,                    stars at night (false: none)
//    "star_brightness": 1.0,           0 .. 4
//    "star_density": 0.3,              0 .. 1: how many
//    "moons": [{"name": "Luna",
//               "image": "ui:...",     its picture (PNG or JPEG from the Asset Library's
//                                      images; none: a plain grey disc), round, facing you
//               "size": 2.0,           degrees across the sky (the Moon from Earth: 0.5)
//               "period": 27.3,        days to go round once (new moon to new moon)
//               "tilt": 5.0,           degrees its orbit is tilted from the equator's
//               "phase": 0.5,          where it is on the calendar's first day: 0 new,
//                                      0.25 first quarter, 0.5 full, 0.75 last quarter
//               "brightness": 1.0}]}   how bright its lit side is, and its light at night
//
// Where they are each moment is midgard/sunlight.h's sky_now. Stars and moons show over planets
// and flat worlds; inside a hollow world or a cylinder the sky is the world itself.
#pragma once

#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace midgard {

inline constexpr size_t kMaxMoons = 4;

struct Moon {
    std::string name;
    std::string image;  // "ui:..." or none
    double size = 2.0;
    double period = 27.3;
    double tilt = 5.0;
    double phase = 0.5;
    double brightness = 1.0;
    bool operator==(const Moon&) const = default;
};

struct SkySettings {
    bool stars = true;
    double star_brightness = 1.0;
    double star_density = 0.3;
    std::vector<Moon> moons;
    bool operator==(const SkySettings&) const = default;
};

// Throws std::runtime_error naming what can't be read.
SkySettings sky_from_json(const nlohmann::json& j);
nlohmann::json sky_to_json(const SkySettings& sky);
// What the cook refuses: numbers out of range, too many moons, a picture that isn't "ui:".
std::vector<std::string> sky_problems(const SkySettings& sky);

}  // namespace midgard
