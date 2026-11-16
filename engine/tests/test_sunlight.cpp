// SPDX-License-Identifier: Apache-2.0
// Light models per world shape (midgard/sunlight.h): against the shared table
// (schema/tests/light_models.json, from tools/reference/light.py), and the behaviour milestone 5.8
// asks for: a planet's noon moving with longitude, polar day and night in Latitude mode, and the
// stylised sun of inside worlds.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "midgard/sunlight.h"

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::optional<midgard::Body> body_named(const json& bodies, const std::string& name) {
    const json& b = bodies.at(name);
    if (b.is_null()) return std::nullopt;
    json settings{{"id", name}, {"shape", b.at("shape")}, {"origin", b.at("origin")}};
    const std::string shape = b.at("shape").get<std::string>();
    if (shape == "bounded_area") {
        settings["width"] = 4000;
        settings["length"] = 4000;
    } else if (shape == "curved_cylinder") {
        settings["radius"] = 1000;
        settings["length"] = 5000;
    } else {
        settings["radius"] = 1000;
    }
    return midgard::body_from_json(settings);
}

midgard::SunClock clock_from(const json& c) {
    midgard::SunClock clock;
    clock.time = c.at("time").get<double>();
    clock.daylight = c.at("daylight").get<double>();
    clock.noon = c.at("noon").get<double>();
    clock.mode = *midgard::sun_mode_from_name(c.at("mode").get<std::string>());
    clock.tilt = c.at("tilt").get<double>();
    clock.year = c.at("year").get<double>();
    return clock;
}

glm::dvec3 vec(const json& v) {
    return {v[0].get<double>(), v[1].get<double>(), v[2].get<double>()};
}

// A planet like the table's, its surface through the origin.
const midgard::Body kPlanet = midgard::body_from_json(json::parse(
    R"({"id": "planet", "shape": "sphere_outside", "radius": 1000, "origin": [0, -1000, 0]})"));
const glm::dvec3 kPlaced = glm::normalize(glm::dvec3(0.3, 0.75, -0.6));

// The point on the planet `degrees` round the equator under the start, east of it.
glm::dvec3 on_planet(double ex, double ey, double ez) {
    return kPlanet.origin + glm::normalize(glm::dvec3(ex, ey, ez)) * 1000.0;
}

}  // namespace

TEST_CASE("light models match the shared table") {
    std::ifstream in(fs::path(MIDGARD_SCHEMA_DIR) / "tests" / "light_models.json");
    REQUIRE(in);
    const json table = json::parse(in);
    const glm::dvec3 placed = vec(table.at("placed"));
    int checked = 0;
    for (const json& c : table.at("cases")) {
        CAPTURE(c.dump());
        const auto body = body_named(table.at("bodies"), c.at("body").get<std::string>());
        const midgard::LocalSun sun =
            midgard::local_sun(body, placed, clock_from(c.at("clock")), vec(c.at("point")));
        CHECK(sun.phase == doctest::Approx(c.at("phase").get<double>()).epsilon(1e-9));
        CHECK(glm::length(sun.to_sun - vec(c.at("to_sun"))) < 1e-9);
        CHECK(sun.height == doctest::Approx(c.at("height").get<double>()).epsilon(1e-9));
        ++checked;
    }
    CHECK(checked == 288);
}

TEST_CASE("solar phase and time of day undo each other") {
    for (const double daylight : {0.3, 0.5, 0.7})
        for (int i = 0; i < 100; ++i) {
            const double phase = i / 100.0;
            const double t = midgard::time_of_phase(phase, daylight, 0.5);
            // (0 and 1 are the same moment: sunrise.)
            const double back = midgard::phase_of_time(t, daylight, 0.5);
            const double apart = std::abs(back - phase);
            CHECK(std::min(apart, 1.0 - apart) < 1e-12);
        }
    // Sunrise and sunset fall at the calendar's times: 70% daylight round noon.
    CHECK(midgard::time_of_phase(0.0, 0.7, 0.5) == doctest::Approx(0.15));
    CHECK(midgard::time_of_phase(0.5, 0.7, 0.5) == doctest::Approx(0.85));
}

TEST_CASE("Uniform: a planet's noon moves round it with longitude") {
    midgard::SunClock clock;
    clock.time = 0.5;  // noon at the start
    const auto at = [&](const glm::dvec3& p) {
        return midgard::local_sun(kPlanet, kPlaced, clock, p);
    };
    const midgard::LocalSun start = at(glm::dvec3(0.0));
    CHECK(start.phase == doctest::Approx(0.25));
    CHECK(std::asin(start.height) == doctest::Approx(std::asin(kPlaced.y)));  // as placed
    CHECK(at(on_planet(0, -1, 0)).phase == doctest::Approx(0.75));  // midnight on the far side
    // A quarter of the way round, east and west: sunset and sunrise there.
    const glm::dvec3 east = glm::normalize(glm::cross(glm::dvec3(0, 1, 0), -kPlaced));
    double east_phase = at(kPlanet.origin + glm::normalize(east) * 1000.0).phase;
    double west_phase = at(kPlanet.origin - glm::normalize(east) * 1000.0).phase;
    CHECK(std::min(east_phase, west_phase) < 0.02);                  // one is at sunrise...
    CHECK(std::abs(std::max(east_phase, west_phase) - 0.5) < 0.02);  // ...the other at sunset
    // Noon reaches the east side a quarter of a day earlier.
    for (int i = 0; i < 4; ++i) {
        clock.time = 0.25 + i * 0.25;
        CHECK(at(glm::dvec3(0.0)).phase ==
              doctest::Approx(midgard::phase_of_time(clock.time, 0.5, 0.5)));
    }
}

TEST_CASE("Latitude: polar day in summer, polar night in winter, and seasons at the start") {
    midgard::SunClock clock;
    clock.mode = midgard::SunMode::Latitude;
    clock.tilt = 23.5;
    // The start's latitude is set by the sun's noon height: placed at 48 degrees, 42 north.
    const auto noon_height = [&](double year) {
        clock.time = 0.5;
        clock.year = year;
        return std::asin(midgard::local_sun(kPlanet, kPlaced, clock, glm::dvec3(0.0)).height);
    };
    const double equinox = noon_height(0.0), summer = noon_height(0.25), winter = noon_height(0.75);
    CHECK(glm::degrees(equinox) == doctest::Approx(glm::degrees(std::asin(kPlaced.y))));
    CHECK(glm::degrees(summer - equinox) == doctest::Approx(23.5).epsilon(1e-6));
    CHECK(glm::degrees(equinox - winter) == doctest::Approx(23.5).epsilon(1e-6));
    // The north pole: the planet's axis, through the start's north (away from the noon sun).
    const glm::dvec3 north0 = -glm::normalize(kPlaced - glm::dvec3(0, kPlaced.y, 0));
    const double lat0 = glm::radians(90.0) - std::asin(kPlaced.y);
    const glm::dvec3 axis = north0 * std::cos(lat0) + glm::dvec3(0, 1, 0) * std::sin(lat0);
    const glm::dvec3 pole = kPlanet.origin + axis * 1000.0;
    for (int hour = 0; hour < 24; ++hour) {
        clock.time = hour / 24.0;
        clock.year = 0.25;  // midsummer: the sun never sets
        const midgard::LocalSun day = midgard::local_sun(kPlanet, kPlaced, clock, pole);
        CHECK(day.height > 0.3);
        CHECK(day.phase < 0.5);
        clock.year = 0.75;  // midwinter: it never rises
        const midgard::LocalSun night = midgard::local_sun(kPlanet, kPlaced, clock, pole);
        CHECK(night.height < -0.3);
        CHECK(night.phase >= 0.5);
    }
}

TEST_CASE("inside worlds: the light comes straight down from the centre, brightest at noon") {
    for (const char* settings :
         {R"({"id": "w", "shape": "sphere_inside", "radius": 1000, "origin": [0, 1000, 0]})",
          R"({"id": "w", "shape": "curved_cylinder", "radius": 1000, "length": 5000,
              "origin": [0, 1000, 0]})"}) {
        const midgard::Body world = midgard::body_from_json(json::parse(settings));
        midgard::SunClock clock;
        CAPTURE(settings);
        clock.time = 0.5;  // noon at the start: overhead
        CHECK(midgard::local_sun(world, kPlaced, clock, glm::dvec3(0.0)).height ==
              doctest::Approx(1.0));
        clock.time = midgard::time_of_phase(0.02, 0.5, 0.5);  // just after its sunrise
        const midgard::LocalSun dawn = midgard::local_sun(world, kPlaced, clock, glm::dvec3(0.0));
        CHECK(dawn.phase == doctest::Approx(0.02));
        CHECK(dawn.height > 0.0);
        CHECK(dawn.height < 0.2);  // little light gets through the shades yet
        // From the rod on the axis, or the sphere at the centre: straight down, at any time.
        for (const double time : {0.1, 0.5, 0.8})
            for (const glm::dvec3 p : {glm::dvec3(0.0), glm::dvec3(700.0, 300.0, 40.0)}) {
                clock.time = time;
                const glm::dvec3 to_sun = midgard::local_sun(world, kPlaced, clock, p).to_sun;
                const glm::dvec3 up = world.up(p);
                CHECK(glm::length(to_sun - up) < 1e-12);
            }
        // Halfway round the world it's the middle of the night.
        clock.time = 0.5;
        CHECK(midgard::local_sun(world, kPlaced, clock, glm::dvec3(0.0, 2000.0, 0.0)).phase ==
              doctest::Approx(0.75));
    }
}

TEST_CASE("each place's season matches the shared table") {
    std::ifstream in(fs::path(MIDGARD_SCHEMA_DIR) / "tests" / "seasons.json");
    REQUIRE(in);
    const json table = json::parse(in);
    const glm::dvec3 placed = vec(table.at("placed"));
    int checked = 0;
    for (const json& c : table.at("cases")) {
        CAPTURE(c.dump());
        const auto body = body_named(table.at("bodies"), c.at("body").get<std::string>());
        midgard::SunClock clock = clock_from(c.at("clock"));
        clock.season = c.at("clock").at("season").get<double>();
        const midgard::LocalSun sun = midgard::local_sun(body, placed, clock, vec(c.at("point")));
        CHECK(sun.season == doctest::Approx(c.at("season").get<double>()).epsilon(1e-9));
        ++checked;
    }
    CHECK(checked == 108);
}

TEST_CASE("Latitude: summer in the north is winter in the south, and the equator has neither") {
    midgard::SunClock clock;
    clock.mode = midgard::SunMode::Latitude;
    clock.tilt = 23.5;
    clock.year = 0.25;    // the north's midsummer
    clock.season = -0.3;  // the calendar's, ignored here
    // The start's latitude is 90 degrees less the sun's height at noon, as placed.
    const double lat0 = std::acos(-1.0) / 2 - std::asin(kPlaced.y);
    const double start = midgard::local_sun(kPlanet, kPlaced, clock, {0, 0, 0}).season;
    CHECK(start == doctest::Approx(std::min(lat0 / (std::acos(-1.0) / 4), 1.0)));
    const glm::dvec3 north0 = glm::normalize(glm::dvec3(-kPlaced.x, 0.0, -kPlaced.z));
    const glm::dvec3 pole_axis = north0 * std::cos(lat0) + glm::dvec3(0, 1, 0) * std::sin(lat0);
    const glm::dvec3 south = kPlanet.origin - pole_axis * 1000.0;
    CHECK(midgard::local_sun(kPlanet, kPlaced, clock, south).season == doctest::Approx(-1.0));
    // After the north's midsummer it's autumn there, and spring in the south.
    clock.year = 0.375;
    CHECK(midgard::local_sun(kPlanet, kPlaced, clock, {0, 0, 0}).autumn > 0.3);
    CHECK(midgard::local_sun(kPlanet, kPlaced, clock, south).autumn < -0.3);
    clock.year = 0.25;
    clock.tilt = 0.0;  // no tilt: the calendar's season everywhere
    CHECK(midgard::local_sun(kPlanet, kPlaced, clock, south).season == doctest::Approx(-0.3));
}

TEST_CASE("a body centred on the scene's origin still gives a sun everywhere (no NaN)") {
    // The start (the scene's origin) is then the centre, where "up" is undefined: +Y is used.
    for (const char* shape : {"sphere_outside", "sphere_inside", "curved_cylinder"}) {
        CAPTURE(shape);
        const midgard::Body body = midgard::body_from_json(
            json{{"id", "b"}, {"shape", shape}, {"radius", 3000}, {"length", 5000}});
        for (const midgard::SunMode mode :
             {midgard::SunMode::Uniform, midgard::SunMode::Latitude}) {
            midgard::SunClock clock;
            clock.mode = mode;
            clock.time = 0.4;
            const midgard::LocalSun s =
                midgard::local_sun(body, kPlaced, clock, glm::dvec3(2593.4, 3241.8, -1426.4));
            CHECK(std::isfinite(s.phase));
            CHECK(std::isfinite(s.height));
            CHECK(std::isfinite(s.to_sun.x));
            CHECK(std::isfinite(s.to_sun.y));
            CHECK(std::isfinite(s.to_sun.z));
        }
    }
}

TEST_CASE("the night sky: settings read and checked") {
    const midgard::SkySettings plain = midgard::sky_from_json(json::object());
    CHECK(plain.stars);
    CHECK(plain.moons.empty());
    const midgard::SkySettings s = midgard::sky_from_json(json::parse(
        R"({"stars": false, "star_brightness": 2, "moons": [
             {"name": "Luna", "image": "ui:images/luna", "size": 3, "period": 10, "tilt": 5,
              "phase": 0.25, "brightness": 1.5}, {"name": "Pip"}]})"));
    CHECK_FALSE(s.stars);
    REQUIRE(s.moons.size() == 2);
    CHECK(s.moons[0].image == "ui:images/luna");
    CHECK(s.moons[0].period == 10.0);
    CHECK(s.moons[1].period == doctest::Approx(27.3));  // (the defaults)
    CHECK(midgard::sky_problems(s).empty());
    CHECK(midgard::sky_from_json(midgard::sky_to_json(s)) == s);
    midgard::SkySettings bad = s;
    bad.moons[0].size = 0.0;
    bad.moons[1].image = "luna.png";
    bad.moons.resize(5, s.moons[0]);
    const auto problems = midgard::sky_problems(bad);
    CHECK(problems.size() == 3);  // Luna's size, Pip's picture, and five moons
    CHECK_THROWS_AS(midgard::sky_from_json(json::parse(R"({"moons": [{"period": "long"}]})")),
                    std::runtime_error);
}

TEST_CASE("the night sky turns with the day; moons lag a little more each day, lit by the sun") {
    midgard::SkySettings sky;
    sky.moons.push_back({"Luna", "", 2.0, 10.0, 0.0, 0.5, 1.0});  // full on day 0, 10-day month
    midgard::SunClock clock;
    clock.time = 0.5;  // noon
    const auto at = [&](double time, double days) {
        clock.time = time;
        return midgard::sky_now(sky, kPlanet, kPlaced, clock, days);
    };
    const midgard::SkyNow noon = at(0.5, 0.0);
    REQUIRE(noon.shown);
    // The sun on the turning sky is where local_sun puts it (Uniform, at the start).
    const glm::dvec3 sun = midgard::local_sun(kPlanet, kPlaced, clock, glm::dvec3(0.0)).to_sun;
    CHECK(glm::dot(noon.to_sun, sun) == doctest::Approx(1.0).epsilon(1e-9));
    // Full moon: opposite the sun, all lit.
    REQUIRE(noon.moons.size() == 1);
    CHECK(glm::dot(noon.moons[0].to_moon, noon.to_sun) == doctest::Approx(-1.0).epsilon(1e-9));
    CHECK(noon.moons[0].lit == doctest::Approx(1.0));
    // Half a day on, the sky has turned half way round: the moon is overhead-ish where the sun
    // was (a full moon at midnight, as on Earth).
    const midgard::SkyNow midnight = at(1.0, 0.5);
    const glm::dvec3 up0 = glm::normalize(-kPlanet.origin);
    CHECK(glm::dot(midnight.moons[0].to_moon, up0) > 0.5);
    // The turn is a rotation (the stars keep their shape).
    const glm::dmat3 t = midnight.turn;
    CHECK(glm::determinant(t) == doctest::Approx(1.0));
    CHECK(glm::length(t * glm::dvec3(0.3, 0.4, 0.5)) == doctest::Approx(std::sqrt(0.5)));
    // A quarter of its month on: a quarter moon (half lit), 90 degrees from the sun.
    const midgard::SkyNow later = at(0.5, 2.5);
    CHECK(later.moons[0].lit == doctest::Approx(0.5));
    CHECK(glm::dot(later.moons[0].to_moon, later.to_sun) == doctest::Approx(0.0).epsilon(1e-9));
    // New moon: with the sun, dark.
    CHECK(at(0.5, 5.0).moons[0].lit == doctest::Approx(0.0));
    // The same time of day a day later, the moon has slipped 36 degrees east of where it was
    // against the sun (a 10-day month): so it rises later each day.
    const auto apart = [](const glm::dvec3& a, const glm::dvec3& b) {
        return std::acos(std::clamp(glm::dot(a, b), -1.0, 1.0));
    };
    const double a0 = apart(at(0.5, 0.0).moons[0].to_moon, noon.to_sun);
    const midgard::SkyNow next = at(0.5, 1.0);
    const double a1 = apart(next.moons[0].to_moon, next.to_sun);
    CHECK(glm::degrees(a0 - a1) == doctest::Approx(36.0).epsilon(1e-6));
}

TEST_CASE("the night sky shows over planets and flat worlds, not inside a world") {
    midgard::SkySettings sky;
    sky.moons.push_back({});
    midgard::SunClock clock;
    CHECK(midgard::sky_now(sky, std::nullopt, kPlaced, clock, 0.0).shown);  // flat ground
    const midgard::Body inside = midgard::body_from_json(json::parse(
        R"({"id": "in", "shape": "sphere_inside", "radius": 1000, "origin": [0, 1000, 0]})"));
    CHECK_FALSE(midgard::sky_now(sky, inside, kPlaced, clock, 0.0).shown);
    // Flat: the sky turns along the sun's own arc; the moon at full stays opposite the sun.
    sky.moons[0].phase = 0.5;
    for (double time : {0.3, 0.5, 0.8}) {
        clock.time = time;
        const midgard::SkyNow now = midgard::sky_now(sky, std::nullopt, kPlaced, clock, 0.0);
        const midgard::LocalSun sun =
            midgard::local_sun(std::nullopt, kPlaced, clock, glm::dvec3(0.0));
        CHECK(glm::dot(now.to_sun, sun.to_sun) == doctest::Approx(1.0).epsilon(1e-9));
        CHECK(glm::dot(now.moons[0].to_moon, now.to_sun) == doctest::Approx(-1.0).epsilon(1e-9));
    }
}
