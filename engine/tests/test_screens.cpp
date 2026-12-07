// SPDX-License-Identifier: Apache-2.0
// Screens made in the Menu editor (milestone 6.0, midgard/screen.h and midgard/ui/screens.h): the
// format and its checks, each element placed by its anchor, and what the player does on them.
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <RmlUi/Core.h>

#include "midgard/render/renderer.h"
#include "midgard/screen.h"
#include "midgard/ui/fonts.h"
#include "midgard/ui/screens.h"
#include "midgard/ui/ui.h"
#include "midgard/ui_design.h"

namespace render = midgard::render;
namespace ui = midgard::ui;
using midgard::screen_from_json;
using midgard::ScreenError;
using T = ui::Input::Type;

namespace {

const char* kPause = R"({"modal": true, "pauses": true, "background": [0, 0, 0, 0.5],
  "elements": [
    {"id": "shade", "kind": "panel", "anchor": "fill", "x": 8, "y": 8,
     "style": {"background": [0, 0, 1, 0.1]}},
    {"id": "box", "kind": "panel", "anchor": "center", "w": 400, "h": 300},
    {"id": "title", "kind": "text", "parent": "box", "anchor": "top", "y": 20, "w": 360, "h": 40,
     "text": "Paused <now>", "style": {"font_size": 28, "align": "center", "bold": true}},
    {"id": "resume", "kind": "button", "parent": "box", "anchor": "center", "w": 240, "h": 56,
     "text": "Resume", "action": {"do": "close"}},
    {"id": "volume", "kind": "slider", "parent": "box", "anchor": "bottom", "y": -70, "w": 300,
     "h": 44, "min": 0, "max": 1, "value": 0.5},
    {"id": "subs", "kind": "check", "parent": "box", "anchor": "bottom_left", "x": 20, "y": -10,
     "w": 240, "h": 44, "text": "Subtitles", "value": true},
    {"id": "quit", "kind": "button", "anchor": "bottom_right", "x": -16, "y": -16, "w": 120,
     "h": 48, "text": "Quit", "action": {"do": "quit"}}]})";

std::unique_ptr<render::Renderer> offscreen(uint32_t w, uint32_t h) {
    try {
        render::RendererDesc desc;
        desc.offscreen = true;
        desc.width = w;
        desc.height = h;
        return std::make_unique<render::Renderer>(desc);
    } catch (const std::exception& e) {
        MESSAGE("no Vulkan here: " << e.what());
        return nullptr;
    }
}

struct Box {
    float x, y, w, h;
};
Box box(Rml::Element* e) {
    const Rml::Vector2f at = e->GetAbsoluteOffset(Rml::BoxArea::Border);
    const Rml::Vector2f size = e->GetBox().GetSize(Rml::BoxArea::Border);
    return {at.x, at.y, size.x, size.y};
}

ui::Input pointer(T type, float x, float y) {
    ui::Input in;
    in.type = type;
    in.x = x;
    in.y = y;
    return in;
}

}  // namespace

TEST_CASE("screens: the format, and what it refuses") {
    const midgard::ScreenDef s = screen_from_json("scr_pause", "Pause", kPause);
    CHECK(s.modal);
    CHECK(s.pauses);
    REQUIRE(s.elements.size() == 7);
    CHECK(s.elements.front().id == "shade");
    CHECK(s.find("resume")->action == "close");
    CHECK(s.find("subs")->value == 1.0);
    CHECK(s.find("volume")->value == 0.5);
    CHECK(s.find("title")->style.font_size == 28.0);
    CHECK(s.find("nothing") == nullptr);
    // Defaults: modal, not pausing, nothing in it.
    const midgard::ScreenDef empty = screen_from_json("e", "", "{}");
    CHECK(empty.modal);
    CHECK_FALSE(empty.pauses);
    CHECK(empty.name == "e");
    // What it refuses, saying which.
    const auto refuses = [](const char* json, const char* words) {
        CAPTURE(json);
        try {
            screen_from_json("s", "Menu", json);
            FAIL("accepted");
        } catch (const ScreenError& e) {
            CHECK(std::string(e.what()).find(words) != std::string::npos);
        }
    };
    refuses("[]", "isn't a JSON object");
    refuses(R"({"elements": [{"kind": "text"}]})", "without an id");
    refuses(R"({"elements": [{"id": "a"}, {"id": "a"}]})", "used twice");
    refuses(R"({"elements": [{"id": "a", "kind": "video"}]})", "no kind 'video'");
    refuses(R"({"elements": [{"id": "a", "anchor": "middle"}]})", "no anchor 'middle'");
    refuses(R"({"elements": [{"id": "a", "parent": "b"}]})", "isn't a panel before it");
    refuses(R"({"elements": [{"id": "b", "kind": "text"}, {"id": "a", "parent": "b"}]})",
            "isn't a panel before it");
    refuses(R"({"elements": [{"id": "a", "x": "left"}]})", "'x' isn't a number");
    refuses(R"({"elements": [{"id": "a", "kind": "button", "action": {"do": "open"}}]})",
            "doesn't say which");
    refuses(R"({"elements": [{"id": "a", "kind": "button", "action": {"do": "fly"}}]})",
            "no action 'fly'");
    refuses(R"({"elements": [{"id": "a", "kind": "slider", "min": 1, "max": 1}]})",
            "most isn't above its least");
    refuses(R"({"elements": [{"id": "a", "style": {"color": "red"}}]})", "isn't a colour");
    refuses(R"({"modal": 1})", "isn't true or false");
    // Its RML: escaped text, every element by id.
    const std::string rml = midgard::screen_rml(s);
    CHECK(rml.find("Paused &lt;now&gt;") != std::string::npos);
    for (const char* id : {"el-box", "el-title", "el-resume", "el-volume", "el-subs", "el-subs-box",
                           "el-quit", "el-shade"})
        CHECK(rml.find(std::string("id=\"") + id + "\"") != std::string::npos);
}

TEST_CASE("screens: each element where its anchor puts it; clicks and changes told back") {
    auto renderer = offscreen(1280, 720);
    if (!renderer) return;
    ui::Options o;
    o.width = 1280;
    o.height = 720;
    ui::Ui u(*renderer, o);
    ui::Screens screens(u);
    const std::vector<midgard::ScreenDef> defs = {screen_from_json("pause", "Pause", kPause)};
    std::map<std::string, std::string> texts;
    std::map<std::string, double> values;
    screens.sync(defs, {"pause"}, texts, values);
    u.update(0.0);
    Rml::ElementDocument* doc = screens.document("pause");
    REQUIRE(doc);
    CHECK(u.modal());
    CHECK(screens.pauses());
    const auto at = [&](const char* id) {
        Rml::Element* e = doc->GetElementById(id);
        REQUIRE(e);
        return box(e);
    };
    const Box panel = at("el-box");  // centred: 400 x 300
    CHECK(panel.x == doctest::Approx(440.0f));
    CHECK(panel.y == doctest::Approx(210.0f));
    CHECK(panel.w == doctest::Approx(400.0f));
    const Box resume = at("el-resume");  // the panel's middle
    CHECK(resume.x + resume.w / 2 == doctest::Approx(640.0f));
    CHECK(resume.y + resume.h / 2 == doctest::Approx(360.0f));
    const Box volume = at("el-volume");  // the panel's bottom, 70 up
    // (inside the panel's 1 dp border: within a pixel)
    CHECK(std::abs(volume.y + volume.h - (210.0f + 300.0f - 70.0f)) <= 1.0f);
    CHECK(std::abs(volume.x - 490.0f) <= 1.0f);
    const Box subs = at("el-subs");  // the panel's bottom left, 20 in and 10 up
    CHECK(std::abs(subs.x - 460.0f) <= 1.0f);
    CHECK(std::abs(subs.y + subs.h - 500.0f) <= 1.0f);
    const Box quit = at("el-quit");  // the screen's bottom right, 16 in
    CHECK(quit.x + quit.w == doctest::Approx(1280.0f - 16.0f));
    CHECK(quit.y + quit.h == doctest::Approx(720.0f - 16.0f));
    const Box shade = at("el-shade");  // the whole screen less 8 each side
    CHECK(shade.x == doctest::Approx(8.0f));
    CHECK(shade.w == doctest::Approx(1280.0f - 16.0f));
    CHECK(shade.h == doctest::Approx(720.0f - 16.0f));
    // (the player's changes are heard from the next frame: the game syncs every frame)
    screens.sync(defs, {"pause"}, texts, values);
    CHECK(screens.take_events().empty());  // (the slider settling as it opened)
    // A gamepad reaches every control; text fits; big enough for a finger.
    for (const ui::Problem& p : u.check(doc, true)) FAIL(p.kind << ": " << p.message);
    screens.take_events();  // (the checks worked its controls as a gamepad would)

    // Clicking Resume: told back as a click.
    u.handle(pointer(T::PointerMove, 640, 360));
    u.handle(pointer(T::PointerDown, 640, 360));
    u.handle(pointer(T::PointerUp, 640, 360));
    std::vector<ui::Screens::Event> events = screens.take_events();
    REQUIRE(events.size() == 1);
    CHECK(events[0].screen == "pause");
    CHECK(events[0].element == "resume");
    CHECK(events[0].kind == "click");
    screens.sync(defs, {"pause"}, texts, values);
    // Ticking the check off: a change to 0.
    Rml::Element* tick = doc->GetElementById("el-subs-box");
    REQUIRE(tick);
    const Box t = box(tick);
    u.handle(pointer(T::PointerMove, t.x + t.w / 2, t.y + t.h / 2));
    u.handle(pointer(T::PointerDown, t.x + t.w / 2, t.y + t.h / 2));
    u.handle(pointer(T::PointerUp, t.x + t.w / 2, t.y + t.h / 2));
    events = screens.take_events();
    REQUIRE_FALSE(events.empty());
    CHECK(events.back().element == "subs");
    CHECK(events.back().kind == "change");
    CHECK(events.back().value == 0.0);

    // Scripts' text and values show; the game setting a value isn't a change.
    texts["pause/title"] = "Still paused";
    values["pause/volume"] = 0.8;
    screens.sync(defs, {"pause"}, texts, values);
    u.update(0.1);
    CHECK(doc->GetElementById("el-title")->GetInnerRML() == "Still paused");
    CHECK(doc->GetElementById("el-volume")->GetAttribute<float>("value", 0.0f) ==
          doctest::Approx(0.8f));
    CHECK(screens.take_events().empty());

    // A changed design opens it again; not shown, it goes.
    std::vector<midgard::ScreenDef> changed = defs;
    changed[0].elements[3].text = "Carry on";
    screens.sync(changed, {"pause"}, texts, values);
    u.update(0.2);
    REQUIRE(screens.document("pause"));
    CHECK(screens.document("pause")->GetElementById("el-resume")->GetInnerRML() ==
          "<span>Carry on</span>");
    screens.sync(changed, {}, texts, values);
    u.update(0.3);
    CHECK(screens.document("pause") == nullptr);
    CHECK_FALSE(u.modal());
    CHECK_FALSE(screens.pauses());
}

TEST_CASE("screens: pictures from the Asset Library's GUI section, on any element") {
    const midgard::ScreenDef s = screen_from_json("p", "Pictures", R"({"elements": [
        {"id": "logo", "kind": "image", "image": "ui:library/gui/logo.png", "w": 96, "h": 96},
        {"id": "play", "kind": "button", "text": "Play", "image": "ui:library/gui/button.png"},
        {"id": "box", "kind": "panel", "image": "ui:library/gui/button.png"}]})");
    CHECK(s.find("logo")->image == "ui:library/gui/logo.png");
    // Each picture once, in order; a name a URL can hold.
    CHECK(midgard::screen_images(s) ==
          std::vector<std::string>{"ui:library/gui/logo.png", "ui:library/gui/button.png"});
    const std::string name = midgard::screen_image_name("ui:library/gui/logo.png");
    CHECK(name == "screen_ui_library_gui_logo.png");
    const std::string rml = midgard::screen_rml(s);
    CHECK(rml.find("decorator: image(midgard://image/" + name + " fill)") != std::string::npos);
    // (a button with a picture has no fill or border of its own)
    CHECK(rml.find("background-color: #00000000; border-width: 0dp;") != std::string::npos);
    CHECK_THROWS_AS(screen_from_json("p", "P", R"({"elements": [{"id": "a", "image": "tex:a"}]})"),
                    ScreenError);

    auto renderer = offscreen(640, 480);
    if (!renderer) return;
    ui::Options o;
    o.width = 640;
    o.height = 480;
    ui::Ui u(*renderer, o);
    // A 2 x 2 PNG (red, green, blue, white), as a picture file holds it.
    const std::vector<uint8_t> png = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48,
        0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x02, 0x00, 0x00,
        0x00, 0xFD, 0xD4, 0x9A, 0x73, 0x00, 0x00, 0x00, 0x16, 0x49, 0x44, 0x41, 0x54, 0x78,
        0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xC0, 0xF0, 0x9F, 0x81, 0xE1, 0x3F, 0x03, 0xC3, 0x7F,
        0x20, 0x00, 0x00, 0x4E, 0xF5, 0x07, 0xF9, 0x1B, 0x3E, 0x12, 0x30, 0x00, 0x00, 0x00,
        0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
    std::vector<std::string> asked;
    ui::Screens screens(u, [&](const std::string& content) {
        asked.push_back(content);
        return content.ends_with("logo.png") ? png : std::vector<uint8_t>{};
    });
    screens.sync({s}, {"p"}, {}, {});
    u.update(0.0);
    REQUIRE(screens.document("p"));
    CHECK(asked.size() == 2);
    CHECK(u.has_image(name));  // (the logo: read)
    CHECK_FALSE(u.has_image(midgard::screen_image_name("ui:library/gui/button.png")));  // (missing)
    // Asked once each, however often the screen opens.
    screens.sync({s}, {}, {}, {});
    screens.sync({s}, {"p"}, {}, {});
    CHECK(asked.size() == 2);
    CHECK_FALSE(u.set_image_file("bad", {1, 2, 3}));
}

TEST_CASE("screens: a save slot's picture is read when the game names it, once") {
    const midgard::ScreenDef s = screen_from_json("sv", "Saves", R"({"role": "saves",
      "elements": [{"id": "picture", "kind": "image", "w": 100, "h": 60, "binds": "save:thumbnail"},
                   {"id": "details", "kind": "text", "binds": "save:details"}]})");
    CHECK(s.find("picture")->binds == "save:thumbnail");
    CHECK_THROWS_AS(screen_from_json("sv", "S", R"({"elements": [{"id": "a", "kind": "image",
                        "binds": "volume:music"}]})"),
                    ScreenError);
    auto renderer = offscreen(640, 480);
    if (!renderer) return;
    ui::Options o;
    o.width = 640;
    o.height = 480;
    ui::Ui u(*renderer, o);
    // The same 2 x 2 PNG as above.
    const std::vector<uint8_t> png = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48,
        0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x02, 0x00, 0x00,
        0x00, 0xFD, 0xD4, 0x9A, 0x73, 0x00, 0x00, 0x00, 0x16, 0x49, 0x44, 0x41, 0x54, 0x78,
        0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xC0, 0xF0, 0x9F, 0x81, 0xE1, 0x3F, 0x03, 0xC3, 0x7F,
        0x20, 0x00, 0x00, 0x4E, 0xF5, 0x07, 0xF9, 0x1B, 0x3E, 0x12, 0x30, 0x00, 0x00, 0x00,
        0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
    std::vector<std::string> asked;
    ui::Screens screens(u, [&](const std::string& content) {
        asked.push_back(content);
        return content == "slot:quick@3" ? png : std::vector<uint8_t>{};
    });
    std::map<std::string, std::string> texts;
    std::map<std::string, double> values;
    std::map<std::string, bool> enabled;
    screens.sync({s}, {"sv"}, texts, values, enabled);
    u.update(0.0);
    CHECK(asked.empty());  // (no slot chosen: no picture)
    texts["sv/picture"] = "quick@3";
    screens.sync({s}, {"sv"}, texts, values, enabled);
    REQUIRE(asked.size() == 1);
    CHECK(asked[0] == "slot:quick@3");
    CHECK(u.has_image(midgard::screen_image_name("slot:quick@3")));
    Rml::Element* el = screens.document("sv")->GetElementById("el-picture");
    REQUIRE(el);
    CHECK(el->GetInnerRML().empty());  // (a picture, not the slot's name written in it)
    // Chosen again after another: not read again.
    texts["sv/picture"] = "";
    screens.sync({s}, {"sv"}, texts, values, enabled);
    texts["sv/picture"] = "quick@3";
    screens.sync({s}, {"sv"}, texts, values, enabled);
    CHECK(asked.size() == 1);
}

TEST_CASE("screens: pictures for each state; options in groups; disabled controls") {
    const midgard::ScreenDef s = screen_from_json("m", "Menu", R"({"image": "ui:bg.png",
      "elements": [
        {"id": "play", "kind": "button", "text": "Play", "image": "ui:n.png", "y": 10, "w": 200,
         "h": 50, "images": {"hover": "ui:h.png", "pressed": "ui:p.png", "disabled": "ui:d.png"}},
        {"id": "load", "kind": "button", "text": "Load", "enabled": false, "y": 70, "w": 200,
         "h": 50},
        {"id": "easy", "kind": "option", "group": "level", "text": "Easy", "y": 130, "w": 200,
         "h": 50, "images": {"unchecked": "ui:o.png", "checked": "ui:x.png"}},
        {"id": "hard", "kind": "option", "group": "level", "text": "Hard", "value": true,
         "y": 190, "w": 200, "h": 50},
        {"id": "volume", "kind": "slider", "y": 250, "w": 200, "h": 50,
         "images": {"track": "ui:t.png", "pointer": "ui:k.png"}}]})");
    CHECK(s.image == "ui:bg.png");
    CHECK(s.find("load")->enabled == false);
    CHECK(s.find("hard")->value == 1.0);
    CHECK(s.find("easy")->group == "level");
    CHECK(midgard::screen_images(s).size() == 9);
    const std::string rml = midgard::screen_rml(s);
    const auto has = [&](const std::string& rule, const std::string& picture) {
        const size_t at = rml.find(rule + " {");
        CAPTURE(rule);
        REQUIRE(at != std::string::npos);
        CHECK(rml.find(midgard::screen_image_name(picture), at) <
              rml.find("}", at));  // (in that rule)
    };
    CHECK(rml.find("body { decorator: image(midgard://image/" +
                   midgard::screen_image_name("ui:bg.png")) != std::string::npos);
    has("#el-play", "ui:n.png");
    has("#el-play:hover", "ui:h.png");
    has("#el-play:active", "ui:p.png");
    has("#el-play.disabled", "ui:d.png");
    has("#el-easy-box", "ui:o.png");
    has("#el-easy-box:checked", "ui:x.png");
    has("#el-volume slidertrack", "ui:t.png");
    has("#el-volume sliderbar", "ui:k.png");
    CHECK(rml.find("type=\"radio\" name=\"level\" value=\"easy\"") != std::string::npos);
    // Pictures a kind hasn't, or that aren't the GUI section's, are refused.
    CHECK_THROWS_AS(screen_from_json("m", "M", R"({"elements": [{"id": "a", "kind": "text",
                        "images": {"hover": "ui:h.png"}}]})"),
                    ScreenError);
    CHECK_THROWS_AS(screen_from_json("m", "M", R"({"elements": [{"id": "a", "kind": "button",
                        "images": {"hover": "tex:h.png"}}]})"),
                    ScreenError);

    auto renderer = offscreen(640, 480);
    if (!renderer) return;
    ui::Options o;
    o.width = 640;
    o.height = 480;
    ui::Ui u(*renderer, o);
    ui::Screens screens(u);
    std::map<std::string, std::string> texts;
    std::map<std::string, double> values;
    std::map<std::string, bool> enabled;
    screens.sync({s}, {"m"}, texts, values, enabled);
    u.update(0.0);
    screens.sync({s}, {"m"}, texts, values, enabled);
    Rml::ElementDocument* doc = screens.document("m");
    REQUIRE(doc);
    const auto press = [&](const char* id) {
        Rml::Element* e = doc->GetElementById(id);
        REQUIRE(e);
        const Box b = box(e);
        u.handle(pointer(T::PointerMove, b.x + b.w / 2, b.y + b.h / 2));
        u.handle(pointer(T::PointerDown, b.x + b.w / 2, b.y + b.h / 2));
        u.handle(pointer(T::PointerUp, b.x + b.w / 2, b.y + b.h / 2));
    };
    // A disabled button says nothing; enabled by a script, it clicks.
    press("el-load");
    CHECK(screens.take_events().empty());
    CHECK(doc->GetElementById("el-load")->IsClassSet("disabled"));
    enabled["m/load"] = true;
    screens.sync({s}, {"m"}, texts, values, enabled);
    u.update(0.1);
    CHECK_FALSE(doc->GetElementById("el-load")->IsClassSet("disabled"));
    press("el-load");
    std::vector<ui::Screens::Event> events = screens.take_events();
    REQUIRE(events.size() == 1);
    CHECK(events[0].element == "load");
    // Choosing Easy: chosen, and Hard (its group's) not.
    press("el-easy-box");
    events = screens.take_events();
    const auto chose = std::find_if(events.begin(), events.end(), [](const auto& ev) {
        return ev.element == "easy" && ev.value == 1.0;
    });
    CHECK(chose != events.end());
    CHECK(doc->GetElementById("el-easy-box")->HasAttribute("checked"));
    CHECK_FALSE(doc->GetElementById("el-hard-box")->HasAttribute("checked"));
}

TEST_CASE("screens: text in a font from the Asset Library, loaded as the screen opens") {
    auto renderer = offscreen(640, 480);
    if (!renderer) return;
    ui::Options o;
    o.width = 640;
    o.height = 480;
    ui::Ui u(*renderer, o);
    const midgard::ScreenDef s = screen_from_json("f", "Fonts", R"({"elements": [
        {"id": "plain", "kind": "text", "text": "Wide words here and there", "y": 10, "w": 120,
         "h": 10},
        {"id": "fancy", "kind": "text", "text": "Wide words here and there", "y": 200, "w": 120,
         "h": 10,
         "style": {"font": "ui:library/fonts/dyslexic"}}]})");
    std::vector<std::string> asked;
    ui::Screens screens(u, {}, [&](const std::string& folder) {
        asked.push_back(folder);
        const auto font = midgard::ui::fonts::opendyslexic_regular();
        return std::vector<std::pair<std::string, std::vector<uint8_t>>>{
            {"Dyslexic-Regular.otf", std::vector<uint8_t>(font.begin(), font.end())}};
    });
    screens.sync({s}, {"f"}, {}, {});
    u.update(0.0);
    REQUIRE(screens.document("f"));
    CHECK(asked == std::vector<std::string>{"ui:library/fonts/dyslexic"});
    Rml::Element* plain = screens.document("f")->GetElementById("el-plain");
    Rml::Element* fancy = screens.document("f")->GetElementById("el-fancy");
    CHECK(fancy->GetComputedValues().font_family() ==
          midgard::screen_font_family("ui:library/fonts/dyslexic"));
    (void)plain;
    // The family has a face now (an unknown one has none).
    Rml::FontEngineInterface* engine = Rml::GetFontEngineInterface();
    CHECK(engine->GetFontFaceHandle(midgard::screen_font_family("ui:library/fonts/dyslexic"),
                                    Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal,
                                    16) != 0);
    CHECK(engine->GetFontFaceHandle("font_not_loaded", Rml::Style::FontStyle::Normal,
                                    Rml::Style::FontWeight::Normal, 16) == 0);
}

namespace {

// A design as the cook bakes it (editor/ui_baker.py): buttons at two UI scales.
const char* kDesign = R"({"format": 1, "design": "walnut", "name": "Walnut", "scales": [1.0, 2.0],
  "defaults": {"button": "buttons_1"},
  "pictures": [
    {"element": "buttons_1", "type": "button", "state": "normal", "scale": 1.0,
     "file": "b_normal_1x.png", "picture": [293, 89], "element_rect": [18, 18, 256, 52],
     "text_rect": [24, 22, 244, 44], "text_colour": [0.96, 0.96, 0.96, 1], "slice": [31, 31, 31, 31]},
    {"element": "buttons_1", "type": "button", "state": "hover", "scale": 1.0,
     "file": "b_hover_1x.png", "picture": [293, 89], "element_rect": [18, 18, 256, 52],
     "text_rect": [24, 22, 244, 44], "text_colour": [0.1, 0.1, 0.1, 1], "slice": [31, 31, 31, 31]},
    {"element": "buttons_1", "type": "button", "state": "normal", "scale": 2.0,
     "file": "b_normal_2x.png", "picture": [586, 178], "element_rect": [36, 36, 512, 104],
     "text_rect": [48, 44, 488, 88], "text_colour": [0.96, 0.96, 0.96, 1], "slice": [62, 62, 62, 62]},
    {"element": "wood_2", "type": "button", "state": "normal", "scale": 1.0,
     "file": "w_normal_1x.png", "picture": [100, 60], "element_rect": [10, 10, 80, 40],
     "text_rect": null, "text_colour": [1, 1, 1, 1], "slice": [20, 20, 20, 20]}]})";

}  // namespace

TEST_CASE("an interface design: its bake.json, and what a screen draws from it") {
    const midgard::Design d = midgard::design_from_json(kDesign);
    CHECK(d.id == "walnut");
    CHECK(d.scales == std::vector<double>{1.0, 2.0});
    CHECK(d.pictures.size() == 4);
    const midgard::DesignPicture* hover = d.find("buttons_1", "hover", 1.0);
    REQUIRE(hover);
    CHECK(hover->width == 293);
    CHECK(hover->element_rect == midgard::IntRect{18, 18, 256, 52});
    CHECK(hover->text_colour[0] == doctest::Approx(0.1));
    CHECK(d.find("buttons_1", "hover", 2.0) == nullptr);  // (not baked at that scale)
    CHECK(d.element_for("button", "") == "buttons_1");    // the kind's own
    CHECK(d.element_for("button", "wood_2") == "wood_2");
    CHECK(d.element_for("button", "none").empty());
    CHECK(d.element_for("button", "nope").empty());
    CHECK(d.element_for("panel", "").empty());  // (the design has none)
    CHECK(d.content_id(*hover) == "design:walnut/b_hover_1x.png");
    const auto refuses = [](const std::string& json, const char* why) {
        CHECK_THROWS_WITH_AS(midgard::design_from_json(json), doctest::Contains(why),
                             midgard::DesignError);
    };
    refuses("[]", "format 1");
    refuses(R"({"format": 1, "pictures": []})", "without a name");
    refuses(R"({"format": 1, "design": "x"})", "no pictures");
    refuses(R"({"format": 1, "design": "x", "pictures": [{"file": "a.png", "picture": [10, 10],
              "element_rect": [1, 2, 3], "scale": 1}]})",
            "element_rect");
    refuses(R"({"format": 1, "design": "x", "pictures": [{"file": "a.png", "picture": [20, 20],
              "element_rect": [1, 1, 5, 5], "slice": [10, 5, 10, 5], "scale": 1}]})",
            "no middle");
}

TEST_CASE("an interface design: buttons drawn as its pictures, with their own text colours") {
    const auto design = std::make_shared<const midgard::Design>(midgard::design_from_json(kDesign));
    const auto make = [&](const char* elements) {
        midgard::ScreenDef s =
            screen_from_json("s", "S", std::string(R"({"elements": [)") + elements + "]}");
        s.design = design;
        return s;
    };
    const midgard::ScreenDef s = make(R"(
        {"id": "play", "kind": "button", "text": "Play", "w": 220, "h": 52},
        {"id": "off", "kind": "button", "text": "Off", "enabled": false},
        {"id": "wood", "kind": "button", "text": "Wood", "look": "wood_2"},
        {"id": "plain", "kind": "button", "text": "Plain", "look": "none"},
        {"id": "own", "kind": "button", "text": "Own", "image": "ui:own.png"},
        {"id": "unknown", "kind": "button", "text": "Unknown", "look": "nope"},
        {"id": "title", "kind": "text", "text": "Title"})");
    const std::string rml = midgard::screen_rml(s);
    const auto has = [&](const std::string& text) { return rml.find(text) != std::string::npos; };
    // each look's pictures cut into the whole and the middle that stretches, at their own scale
    CHECK(
        has("@spritesheet dz_walnut_b_normal_1x_png { src: midgard://image/"
            "screen_design_walnut_b_normal_1x.png; resolution: 1x; dz_walnut_b_normal_1x_png_o: "
            "0px 0px 293px 89px; dz_walnut_b_normal_1x_png_i: 31px 31px 231px 27px; }"));
    CHECK(has("resolution: 2x;"));
    CHECK(has("decorator: ninepatch(dz_walnut_b_hover_1x_png_o, dz_walnut_b_hover_1x_png_i);"));
    // (a state the design lacks at a scale looks like the one before it: hover at 2x is normal's)
    CHECK(has(".dz-buttons_1:hover > .skin { decorator: ninepatch(dz_walnut_b_normal_2x_png_o"));
    // the least scale for any display below the others, then each larger scale's own
    CHECK(has("@media (min-resolution: 2x) {"));
    // the skin reaches out to the picture's edges by the design's own margins, in dp
    CHECK(has(".dz-buttons_1 > .skin { left: -18dp; top: -18dp; right: -19dp; bottom: -19dp; }"));
    // the text: padded in where the design wants it, in the design's colour for each state
    CHECK(has(".dz-buttons_1 { padding: 4dp 6dp 4dp 6dp; }"));
    CHECK(has(".dz-buttons_1:hover { color: #1a1a1aff;"));
    CHECK(has(".dz-buttons_1 { color: #f5f5f5ff;"));
    CHECK(has(".dz-buttons_1:focus-visible > .skin {"));  // (a key or the pad shows as the pointer)
    // the elements: the skin and class where the design draws them, Midgard's own look elsewhere
    CHECK(has("<button id=\"el-play\" class=\"dz-buttons_1\""));
    CHECK(has("<div class=\"skin\"></div><span>Play</span>"));
    CHECK(has("<button id=\"el-off\" class=\"dz-buttons_1 disabled\" disabled=\"\""));
    CHECK(has("<button id=\"el-wood\" class=\"dz-wood_2\""));
    CHECK(has("<button id=\"el-plain\" style=\""));    // (no class: its own look)
    CHECK(has("<button id=\"el-own\" style=\""));      // (its own picture wins)
    CHECK(has("<button id=\"el-unknown\" style=\""));  // (a look the design hasn't)
    CHECK(rml.find("<button id=\"el-plain\" class=") == std::string::npos);
    CHECK(rml.find("<button id=\"el-title\"") == std::string::npos);
    // the pictures the screen needs: its own, then the design's for what is drawn from it
    const std::vector<std::string> images = midgard::screen_images(s);
    CHECK(images.front() == "ui:own.png");
    CHECK(std::count(images.begin(), images.end(), "design:walnut/b_hover_1x.png") == 1);
    CHECK(std::count(images.begin(), images.end(), "design:walnut/w_normal_1x.png") == 1);
    CHECK(std::count(images.begin(), images.end(), "design:walnut/b_normal_2x.png") == 1);
    // with no design, or an element the design doesn't draw, nothing changes
    midgard::ScreenDef bare = s;
    bare.design.reset();
    const std::string plain = midgard::screen_rml(bare);
    CHECK(plain.find("dz-") == std::string::npos);
    CHECK(plain.find("@spritesheet") == std::string::npos);
    CHECK(plain.find("padding: 0dp 8dp;") != std::string::npos);
    CHECK(midgard::screen_images(bare) == std::vector<std::string>{"ui:own.png"});
}

TEST_CASE("an interface design: panels and canvases, one picture each behind what they hold") {
    const auto design = std::make_shared<const midgard::Design>(midgard::design_from_json(R"({
      "format": 1, "design": "walnut", "name": "Walnut", "scales": [1.0],
      "defaults": {"panel": "panels_1"},
      "pictures": [
        {"element": "panels_1", "type": "panel", "state": "normal", "scale": 1.0,
         "file": "p_normal.png", "picture": [120, 80], "element_rect": [10, 10, 100, 60],
         "text_rect": [14, 14, 92, 52], "text_colour": [1, 1, 1, 1], "slice": [20, 20, 20, 20]},
        {"element": "panels_1", "type": "panel", "state": "hover", "scale": 1.0,
         "file": "p_hover.png", "picture": [120, 80], "element_rect": [10, 10, 100, 60],
         "text_rect": [14, 14, 92, 52], "text_colour": [1, 1, 1, 1], "slice": [20, 20, 20, 20]},
        {"element": "canvases_1", "type": "canvas", "state": "normal", "scale": 1.0,
         "file": "c_normal.png", "picture": [200, 160], "element_rect": [8, 8, 184, 144],
         "text_rect": null, "text_colour": [1, 1, 1, 1], "slice": [30, 30, 30, 30]}]})"));
    midgard::ScreenDef s = screen_from_json("s", "S", R"({"elements": [
        {"id": "box", "kind": "panel", "w": 300, "h": 200},
        {"id": "in", "kind": "text", "parent": "box", "text": "Inside"},
        {"id": "wide", "kind": "panel", "look": "canvases_1"},
        {"id": "plain", "kind": "panel", "look": "none"},
        {"id": "wrong", "kind": "panel", "look": "buttons_1"}]})");
    s.design = design;
    const std::string rml = midgard::screen_rml(s);
    const auto has = [&](const std::string& text) { return rml.find(text) != std::string::npos; };
    // the panel is the design's, with the skin first so what it holds is drawn over it
    CHECK(has("<div id=\"el-box\" class=\"panel dz-panels_1\""));
    CHECK(has("<div class=\"skin\"></div>\n            <div id=\"el-in\""));
    CHECK(has("<div id=\"el-wide\" class=\"panel dz-canvases_1\""));
    CHECK(has("<div id=\"el-plain\" class=\"panel\""));  // (its own look)
    CHECK(has("<div id=\"el-wrong\" class=\"panel\""));  // (a button isn't a panel)
    CHECK(has(".dz-panels_1 > .skin { left: -10dp; top: -10dp; right: -10dp; bottom: -10dp; }"));
    CHECK(has(".dz-canvases_1 > .skin { left: -8dp; top: -8dp; right: -8dp; bottom: -8dp; }"));
    // a box has one look, no text colour, and keeps no padding or rounded corner of its own
    CHECK(has(
        ".dz-panels_1 { background-color: #00000000; border-width: 0dp; border-radius: 0dp; }"));
    CHECK(rml.find(".dz-panels_1:hover") == std::string::npos);
    CHECK(rml.find(".dz-panels_1 { padding") == std::string::npos);
    CHECK(rml.find(".dz-panels_1 { color") == std::string::npos);
    const std::vector<std::string> images = midgard::screen_images(s);
    CHECK(std::count(images.begin(), images.end(), "design:walnut/p_normal.png") == 1);
    CHECK(std::count(images.begin(), images.end(), "design:walnut/c_normal.png") == 1);
}

TEST_CASE("a panel that scrolls holds its contents in a box as tall as the lowest of them") {
    auto s = midgard::screen_from_json("s", "S", R"({"elements": [
        {"id": "rows", "kind": "panel", "w": 200, "h": 100, "scroll": true},
        {"id": "a", "kind": "button", "parent": "rows", "y": 0, "h": 44, "text": "A"},
        {"id": "z", "kind": "button", "parent": "rows", "y": 180, "h": 44, "text": "Z"},
        {"id": "still", "kind": "panel", "w": 50, "h": 50}]})");
    const std::string rml = midgard::screen_rml(s);
    CHECK(rml.find("overflow-x: hidden; overflow-y: auto;\">") != std::string::npos);
    CHECK(rml.find("<div style=\"position: relative; width: 100%; height: 224dp;\">") !=
          std::string::npos);
    CHECK(rml.find("overflow-y: auto", rml.find("el-still")) ==
          std::string::npos);  // (a plain panel)
    // (never drawn from a design, whatever its look: the skin would scroll away)
    auto d = midgard::screen_from_json("s", "S", R"({"elements": [
        {"id": "rows", "kind": "panel", "scroll": true}]})");
    d.design = std::make_shared<const midgard::Design>(midgard::design_from_json(kDesign));
    CHECK(midgard::screen_rml(d).find("dz-") == std::string::npos);
}

TEST_CASE("an interface design: a chosen list row borrows the design's button face") {
    auto d = midgard::design_from_json(R"({"format": 1, "design": "walnut", "name": "W",
        "scales": [1.0], "defaults": {"list": "l"},
        "selection": {"colour": [0.8, 0.4, 0.2], "text": [1, 1, 0.5, 1]},
        "pictures": [{"element": "l", "type": "list", "state": "normal", "scale": 1.0,
          "file": "l.png", "picture": [60, 40], "element_rect": [6, 6, 48, 28],
          "text_rect": [8, 8, 44, 24], "text_colour": [0, 0, 0, 1], "slice": [10, 10, 10, 10]}]})");
    REQUIRE(d.select_colour.has_value());
    auto s = midgard::screen_from_json("s", "S", R"({"elements": [
        {"id": "places", "kind": "list", "w": 200, "h": 100}]})");
    s.design = std::make_shared<const midgard::Design>(d);
    const std::string rml = midgard::screen_rml(s);
    const auto has = [&](const std::string& text) { return rml.find(text) != std::string::npos; };
    CHECK(
        has(".dz-l .row:hover, .dz-l .row:active { background-color: #cc66337"
            "3; }"));
    CHECK(
        has(".dz-l > .list .row.selected { background-color: #cc6633ff; border-color: "
            "#00000000; color: #ffff80ff; }"));
    // (a bad selection is ignored, not fatal)
    CHECK_FALSE(midgard::design_from_json(R"({"format": 1, "design": "x", "pictures": [],
        "selection": {"colour": "red"}})")
                    .select_colour.has_value());
}

TEST_CASE("an interface design: the HUD's stat bars are drawn from its progress bar") {
    const auto layer = [](const char* name, const char* rect, const char* slice) {
        return std::string(R"({"element": "bar", "type": "progress", "state": "normal",
            "scale": 1.0, "file": "bar_)") +
               name + R"(.png", "layer": ")" + name + R"(", "layer_rect": )" + rect +
               R"(, "picture": [100, 17], "element_rect": [8, 8, 100, 20],
            "slice": )" +
               slice + "}";
    };
    const auto d = midgard::design_from_json(
        R"({"format": 1, "design": "walnut", "scales": [1.0], "defaults": {"progress": "bar"},
            "pictures": [)" +
        layer("track", "[5, 9, 100, 17]", "[10, 0, 10, 0]") + "," +
        layer("fill", "[7, 11, 60, 14]", "[10, 0, 2, 0]") + "]}");
    const std::string rules = midgard::hud_bar_rules(d);
    const auto has = [&](const std::string& t) { return rules.find(t) != std::string::npos; };
    CHECK(has("@spritesheet dz_walnut_bar_track_png { src: midgard://image/"));
    // (the track as thick as its picture, the fill held inside it by the picture's own margins)
    CHECK(
        has("#frame .stat .track { box-sizing: border-box; height: 17dp; padding: 2dp 2dp 1dp "
            "2dp;"));
    CHECK(has("decorator: ninepatch(dz_walnut_bar_track_png_o, dz_walnut_bar_track_png_i); }"));
    CHECK(has("#frame .stat .fill { height: 14dp;"));
    CHECK(midgard::hud_bar_images(d).size() == 2);
    // (no progress bar in the design: the HUD keeps its own)
    const auto none = midgard::design_from_json(R"({"format": 1, "design": "x", "pictures": []})");
    CHECK(midgard::hud_bar_rules(none).empty());
    CHECK(midgard::hud_bar_images(none).empty());
}

TEST_CASE("the project's default fonts fill in where an element picks none") {
    auto s = midgard::screen_from_json("s", "S", R"({"default_fonts": {"captions": "OpenDyslexic",
        "text": "ui:fonts/Serif", "entries": "Inconsolata", "values": "bogus"},
        "elements": [
        {"id": "go", "kind": "button", "text": "Go"},
        {"id": "ok", "kind": "check", "text": "Ok"},
        {"id": "hi", "kind": "text", "text": "Hi"},
        {"id": "own", "kind": "text", "text": "Own", "style": {"font": "OpenDyslexic"}},
        {"id": "name", "kind": "field"},
        {"id": "rows", "kind": "list"},
        {"id": "vol", "kind": "slider"}]})");
    CHECK(s.fonts.captions == "OpenDyslexic");
    CHECK(s.fonts.values.empty());  // (not a font: ignored)
    CHECK(midgard::default_font_for(s.fonts, "option") == "OpenDyslexic");
    CHECK(midgard::default_font_for(s.fonts, "slider").empty());
    const std::string rml = midgard::screen_rml(s);
    const auto in_element = [&](const std::string& id) {
        const size_t at = rml.find("id=\"el-" + id + "\"");
        REQUIRE(at != std::string::npos);
        return rml.substr(at, rml.find('>', at) - at);
    };
    CHECK(in_element("go").find("font-family: OpenDyslexic;") != std::string::npos);
    CHECK(in_element("ok").find("font-family: OpenDyslexic;") != std::string::npos);
    CHECK(in_element("hi").find("font-family: " + midgard::screen_font_family("ui:fonts/Serif")) !=
          std::string::npos);
    CHECK(in_element("own").find("font-family: OpenDyslexic;") != std::string::npos);  // (its own)
    CHECK(in_element("name").find("font-family: Inconsolata;") != std::string::npos);
    // (a list takes the entry boxes' font)
    CHECK(in_element("rows").find("font-family: Inconsolata;") != std::string::npos);
    CHECK(in_element("vol").find("font-family") == std::string::npos);
    // (the Asset Library font is one the screen needs loaded)
    CHECK(midgard::screen_fonts(s) == std::vector<std::string>{"ui:fonts/Serif"});
    // none set: nothing added
    auto plain = midgard::screen_from_json("p", "P", R"({"elements": [
        {"id": "go", "kind": "button", "text": "Go"}]})");
    CHECK(midgard::screen_rml(plain).find("font-family") == std::string::npos);
}

TEST_CASE("an interface design: a tab is a button's look, or an option's (a strip of tabs)") {
    const auto picture = [](const char* state, const char* colour) {
        return std::string(R"({"element": "t", "type": "tab", "state": ")") + state +
               R"(", "scale": 1.0, "file": "t_)" + state + R"(.png", "picture": [60, 40],
               "element_rect": [6, 6, 48, 28], "text_rect": [8, 8, 44, 24],
               "text_colour": )" +
               colour + R"(, "slice": [10, 10, 10, 10]})";
    };
    const auto design = std::make_shared<const midgard::Design>(midgard::design_from_json(
        R"({"format": 1, "design": "walnut", "name": "Walnut", "scales": [1.0],
            "defaults": {"tab": "t"}, "pictures": [)" +
        picture("normal", "[1, 1, 1, 1]") + "," + picture("selected", "[0, 0, 0, 1]") + "," +
        picture("disabled", "[0.5, 0.5, 0.5, 1]") + "]}"));
    auto s = midgard::screen_from_json("s", "S", R"({"elements": [
        {"id": "video", "kind": "option", "group": "tabs", "text": "Video", "look": "t"},
        {"id": "audio", "kind": "option", "group": "tabs", "text": "Audio", "look": "t",
         "value": true},
        {"id": "go", "kind": "button", "text": "Go", "look": "t"},
        {"id": "plain", "kind": "option", "group": "x", "text": "Plain"}]})");
    s.design = design;
    const std::string rml = midgard::screen_rml(s);
    const auto has = [&](const std::string& text) { return rml.find(text) != std::string::npos; };
    // an option drawn as a tab: the radio button over all of it, then the skin and the text
    CHECK(has("<div id=\"el-video\" class=\"option dz-t\""));
    CHECK(
        has("<input type=\"radio\" name=\"tabs\" value=\"video\" id=\"el-video-box\"/>"
            "<div class=\"skin\"></div><span>Video</span></div>"));
    CHECK(has("id=\"el-audio-box\" checked=\"\"/>"));
    CHECK(
        has(".dz-t > input:checked ~ .skin { decorator: ninepatch(dz_walnut_t_selected_png_o, "
            "dz_walnut_t_selected_png_i); }"));
    CHECK(has(".dz-t > input:checked ~ span { color: #000000ff; }"));
    CHECK(has(".dz-t > input:disabled ~ span { color: #808080ff; }"));
    // a button asking for it takes the button's rules, with the same pictures
    CHECK(has("<button id=\"el-go\" class=\"dz-t\""));
    CHECK(has(".dz-t:active > .skin { decorator: ninepatch(dz_walnut_t_selected_png_o"));
    // an option with no look keeps its tick box (the design has no radio button here)
    CHECK(has("<div id=\"el-plain\" class=\"option\""));
    CHECK(has("<span class=\"tickbox\"") == false);
}

TEST_CASE(
    "an interface design: a slider is its track, fill and thumb, the last two following the "
    "value") {
    // (as the cook bakes them: each layer cropped to its box, with that box in the whole picture)
    const auto layer = [](const char* name, const char* state, const char* box, const char* size,
                          const char* slice) {
        return std::string(R"({"element": "s", "type": "slider", "state": ")") + state +
               R"(", "scale": 1.0, "layer": ")" + name + R"(", "file": "s_)" + state + "_" + name +
               R"(.png", "picture": )" + size +
               R"(, "element_rect": [10, 10, 200, 30], )"
               R"("layer_rect": )" +
               box + R"(, "slice": )" + slice + "}";
    };
    std::string pictures;
    for (const char* state : {"normal", "hover", "selected", "disabled"}) {
        if (!pictures.empty()) pictures += ",";
        pictures += layer("track", state, "[14, 18, 192, 14]", "[192, 14]", "[9, 0, 9, 0]") + "," +
                    layer("fill", state, "[14, 19, 100, 12]", "[100, 12]", "[8, 0, 2, 0]") + "," +
                    layer("thumb", state, "[96, 8, 34, 34]", "[34, 34]", "null");
    }
    const auto design = std::make_shared<const midgard::Design>(midgard::design_from_json(
        R"({"format": 1, "design": "walnut", "name": "Walnut", "scales": [1.0],
            "defaults": {"slider": "s"}, "pictures": [)" +
        pictures + "]}"));
    CHECK(design->find("s", "normal", 1.0) == nullptr);  // (no whole picture: layers)
    REQUIRE(design->find("s", "hover", 1.0, "thumb") != nullptr);
    CHECK(*design->find("s", "hover", 1.0, "thumb")->layer_rect == midgard::IntRect{96, 8, 34, 34});

    auto s = midgard::screen_from_json("t", "T", R"({"elements": [
        {"id": "vol", "kind": "slider", "w": 200, "h": 30, "min": 0, "max": 4, "value": 1},
        {"id": "own", "kind": "slider", "w": 200, "h": 30, "look": "none"}]})");
    s.design = design;
    const std::string rml = midgard::screen_rml(s);
    const auto has = [&](const std::string& text) { return rml.find(text) != std::string::npos; };
    // the control over the whole box, then the skin (the track), then the travel with the fill
    // and the thumb on its mark: the value is a share of the travel
    CHECK(has("<div class=\"dz-s\" style=\"position: absolute; box-sizing: border-box; "));
    CHECK(
        has("<input type=\"range\" id=\"el-vol\" min=\"0\" max=\"4\" step=\"0.04\" "
            "value=\"1\"/><div class=\"skin\"></div><div class=\"travel\"><div class=\"fill\" "
            "style=\"right: 75%;\"></div><div class=\"mark\" style=\"left: 25%;\"><div "
            "class=\"thumb\"></div></div></div></div>"));
    // the thumb's centre travels the element's width less its height: the control's bar is as wide
    CHECK(has(".dz-s > input sliderbar { width: 30dp; }"));
    CHECK(has(".dz-s > .travel { left: 15dp; right: 15dp; }"));
    // each layer where the design puts it, from the element's centre line
    CHECK(
        has(".dz-s > .skin { left: 4dp; right: 4dp; top: 50%; margin-top: -7dp; height: 14dp; }"));
    CHECK(has(
        ".dz-s .thumb { left: -14dp; width: 34dp; top: 50%; margin-top: -17dp; height: 34dp; }"));
    // the states are the control's: the pointer on it, a drag, off
    CHECK(
        has(".dz-s > .skin { decorator: ninepatch(dz_walnut_s_normal_track_png_o, "
            "dz_walnut_s_normal_track_png_i); }"));
    CHECK(
        has(".dz-s > input:hover ~ .travel > .mark > .thumb { decorator: image(dz_walnut_s_hover_"
            "thumb_png_o fill); }"));
    CHECK(
        has(".dz-s > input:active ~ .travel > .fill { decorator: ninepatch(dz_walnut_s_selected_"
            "fill_png_o"));
    CHECK(has(".dz-s > input:disabled ~ .skin { decorator: ninepatch(dz_walnut_s_disabled_track"));
    // (a look of "none": its own, native slider)
    CHECK(has("<input type=\"range\" id=\"el-own\""));
    // all its layers are pictures the screen needs
    const auto images = midgard::screen_images(s);
    CHECK(std::count(images.begin(), images.end(), "design:walnut/s_hover_thumb.png") == 1);
    CHECK(std::count(images.begin(), images.end(), "design:walnut/s_normal_track.png") == 1);
}

TEST_CASE("an interface design: text on a panel takes the body's colour, a title fits the header") {
    // (a panel whose header band is 2 to 34 dp down, light header text, a light body)
    const auto design = std::make_shared<const midgard::Design>(midgard::design_from_json(R"({
      "format": 1, "design": "walnut", "name": "Walnut", "scales": [1.0],
      "defaults": {"panel": "panels_1"},
      "pictures": [
        {"element": "panels_1", "type": "panel", "state": "normal", "scale": 1.0,
         "file": "p.png", "picture": [120, 80], "element_rect": [10, 10, 100, 60],
         "text_rect": [14, 12, 92, 32], "text_colour": [1, 1, 1, 1], "slice": [20, 20, 20, 20],
         "content_rect": [14, 46, 92, 20], "content_colour": [0.1, 0.1, 0.1, 1]}]})"));
    midgard::ScreenDef s = screen_from_json("s", "S", R"({"elements": [
        {"id": "box", "kind": "panel", "w": 300, "h": 200,
         "style": {"background": [1, 0, 0, 1], "border": [0, 1, 0, 1], "border_width": 2}},
        {"id": "title", "kind": "text", "parent": "box", "anchor": "top", "y": 10, "h": 50,
         "text": "T", "style": {"font_size": 34}},
        {"id": "label", "kind": "text", "parent": "box", "anchor": "top_left", "y": 80, "h": 20,
         "text": "L"},
        {"id": "own", "kind": "text", "parent": "box", "anchor": "top_left", "y": 120, "h": 20,
         "text": "O", "style": {"color": [1, 0, 0, 1]}},
        {"id": "loose", "kind": "text", "text": "X"}]})");
    s.design = design;
    const std::string rml = midgard::screen_rml(s);
    const auto has = [&](const std::string& text) { return rml.find(text) != std::string::npos; };
    CHECK(has("margin-top: 2dp; height: 32dp; line-height: 32dp; font-size: 24dp;\">T"));
    CHECK(has(" color: #1a1a1aff;\">L"));
    // (the design draws the panel: its own fill and border don't show past it)
    CHECK(rml.find("background-color: #ff0000ff") == std::string::npos);
    CHECK(rml.find("border: 2dp") == std::string::npos);
    CHECK(has("color: #ff0000ff;\">O"));                            // (its own colour stays)
    CHECK(rml.find("color: #1a1a1aff;\">X") == std::string::npos);  // (not on a design panel)
}

TEST_CASE(
    "an interface design: text boxes, lists and tick boxes, each with a skin that follows it") {
    const auto design = std::make_shared<const midgard::Design>(midgard::design_from_json(R"({
      "format": 1, "design": "walnut", "name": "Walnut", "scales": [1.0],
      "defaults": {"textentry": "entry_1", "list": "list_1", "checkbox": "check_1",
                   "radio": "radio_1"},
      "pictures": [
        {"element": "entry_1", "type": "textentry", "state": "normal", "scale": 1.0,
         "file": "e_n.png", "picture": [120, 60], "element_rect": [8, 8, 104, 44],
         "text_rect": [16, 14, 88, 32], "text_colour": [0.2, 0.1, 0.1, 1], "slice": [16, 16, 16, 16]},
        {"element": "entry_1", "type": "textentry", "state": "selected", "scale": 1.0,
         "file": "e_s.png", "picture": [120, 60], "element_rect": [8, 8, 104, 44],
         "text_rect": [16, 14, 88, 32], "text_colour": [0, 0, 0, 1], "slice": [16, 16, 16, 16]},
        {"element": "entry_2", "type": "textarea", "state": "normal", "scale": 1.0,
         "file": "a_n.png", "picture": [120, 60], "element_rect": [8, 8, 104, 44],
         "text_rect": [16, 14, 80, 32], "text_colour": [0.2, 0.1, 0.1, 1], "slice": [16, 16, 16, 16]},
        {"element": "list_1", "type": "list", "state": "normal", "scale": 1.0,
         "file": "l_n.png", "picture": [120, 60], "element_rect": [8, 8, 104, 44],
         "text_rect": [16, 14, 80, 32], "text_colour": [0.2, 0.1, 0.1, 1], "slice": [16, 16, 16, 16]},
        {"element": "check_1", "type": "checkbox", "state": "normal", "scale": 1.0,
         "file": "c_n.png", "picture": [48, 48], "element_rect": [4, 4, 40, 40],
         "text_rect": null, "text_colour": [1, 1, 1, 1], "slice": null},
        {"element": "check_1", "type": "checkbox", "state": "selected", "scale": 1.0,
         "file": "c_s.png", "picture": [48, 48], "element_rect": [4, 4, 40, 40],
         "text_rect": null, "text_colour": [1, 1, 1, 1], "slice": null},
        {"element": "radio_1", "type": "radio", "state": "normal", "scale": 1.0,
         "file": "r_n.png", "picture": [48, 48], "element_rect": [4, 4, 40, 40],
         "text_rect": null, "text_colour": [1, 1, 1, 1], "slice": null}]})"));
    midgard::ScreenDef s = screen_from_json("s", "S", R"({"elements": [
        {"id": "name", "kind": "field", "w": 200, "h": 40, "text": "Ragnar", "editable": true},
        {"id": "about", "kind": "field", "w": 200, "h": 80, "lines": 3, "look": "entry_2"},
        {"id": "places", "kind": "list", "w": 200, "h": 100},
        {"id": "hints", "kind": "check", "w": 120, "h": 30, "text": "Hints", "value": true},
        {"id": "easy", "kind": "option", "w": 120, "h": 30, "text": "Easy", "group": "g"},
        {"id": "own", "kind": "field", "w": 200, "h": 40, "look": "none"},
        {"id": "slide", "kind": "slider", "w": 200, "h": 30}]})");
    s.design = design;
    const std::string rml = midgard::screen_rml(s);
    const auto has = [&](const std::string& text) { return rml.find(text) != std::string::npos; };
    // a text box sits in a box at its place, filling it, with the skin after it
    CHECK(has("<div class=\"dz-entry_1\" style=\"position: absolute; box-sizing: border-box; "));
    CHECK(
        has("<input type=\"text\" class=\"field\" id=\"el-name\" maxlength=\"40\" "
            "value=\"Ragnar\" style=\"position: absolute; box-sizing: border-box; left: 0dp; "
            "top: 0dp; width: 100%; height: 100%;\"/><div class=\"skin\"></div></div>"));
    CHECK(has("<div class=\"dz-entry_2\""));  // (a text area, asked for)
    CHECK(has("<textarea class=\"field\" id=\"el-about\""));
    CHECK(has("<div id=\"el-places\" class=\"list\" style=\"position: absolute;"));
    CHECK(has("<div class=\"dz-list_1\""));
    // its states are the control's: the skin follows it
    CHECK(
        has(".dz-entry_1 > .field:focus ~ .skin { decorator: ninepatch(dz_walnut_e_s_png_o, "
            "dz_walnut_e_s_png_i); }"));
    CHECK(has(".dz-entry_1 > .field:disabled ~ .skin { decorator: ninepatch(dz_walnut_e_n_png_o"));
    CHECK(has(".dz-entry_1 > .field:focus { color: #000000ff;"));
    CHECK(has(".dz-entry_1 > .field { padding: 6dp 8dp 6dp 8dp; }"));
    CHECK(has(".dz-list_1:hover > .skin { decorator: ninepatch(dz_walnut_l_n_png_o"));
    CHECK(has(".dz-list_1 .row { color: #331a1aff;"));
    // (no selection colours in this design: a row the pointer is on gets a white tint)
    CHECK(has(".dz-list_1 .row:hover, .dz-list_1 .row:active { background-color: #ffffff26; }"));
    CHECK(rml.find(".dz-list_1 > .list .row.selected") == std::string::npos);
    CHECK(has(".dz-list_1 > .list scrollbarvertical slidertrack { background-color: #00000000; }"));
    // a tick box is a square as tall as the row, its picture in whole, reaching out in parts of it
    CHECK(
        has("<span class=\"tickbox\" style=\"position: relative; flex: 0 0 auto; width: 30dp; "
            "height: 30dp;\"><input type=\"checkbox\" id=\"el-hints-box\" checked=\"\" "
            "style=\"\"/><div class=\"skin\"></div></span>"));
    CHECK(has("<span class=\"tickbox\""));
    CHECK(
        has(".dz-check_1 > .tickbox > .skin { left: -10%; top: -10%; right: -10%; bottom: "
            "-10%; }"));
    CHECK(
        has(".dz-check_1 > .tickbox > input:checked ~ .skin { decorator: image(dz_walnut_c_s_"
            "png_o fill); }"));
    CHECK(has(".dz-radio_1 > .tickbox > input:disabled ~ .skin { decorator: image(dz_walnut_r_n_"));
    // not drawn from the design: its own look, and a slider
    CHECK(
        has("<input type=\"text\" class=\"field\" id=\"el-own\" maxlength=\"40\" "
            "disabled=\"\" value=\"\" style=\"position: absolute; box-sizing: border-box; "));
    CHECK(rml.find("el-own\" maxlength=\"40\" disabled=\"\" value=\"\" style=\"position: absolute; "
                   "box-sizing: border-box; left: 0dp;") == std::string::npos);  // (not filling)
    CHECK(has("<input type=\"range\" id=\"el-slide\""));
}
