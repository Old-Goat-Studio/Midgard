// SPDX-License-Identifier: Apache-2.0
// Screens made in the Menu editor (milestone 6.0): menus, the title screen, pause and game over.
//
// A screen (the screen table, migration 21) is JSON:
//
//   {"role": "pause",      what the game uses it for itself: "splash" (shown while the game
//                          loads, before anything else), "title" (shown when the game
//                          starts), "pause" (the menu action opens it, and goes back from
//                          it), "settings", "game_over" (shown when "stat" runs out: the
//                          player died), "portal" (the menu Use opens at a portal, in place
//                          of Midgard's own: its field is the portal's name, its list the
//                          other portals, a "rename" button renames it), "worlds" (the
//                          player's worlds: play, rename, delete; the title's Play opens it),
//                          "new_world" (a new world's name, description, seed, shape, size and
//                          difficulty), "characters" (choose, make, rename or delete one), or ""
//                          (only as scripts and buttons show it)
//    "stat": "health",     a game_over screen's stat
//    "modal": true,        takes the player's input and frees the mouse while shown
//    "pauses": false,      the game stands still while it is shown
//    "seconds": 3,         a splash screen shows at least this long, however soon the game
//                          has loaded (0: only while it loads)
//    "music": true,        a modal screen plays the game's menu music (midgard/game_settings.h)
//                          while it shows; false keeps it off
//    "background": [0, 0, 0, 0.6],     over the whole screen (r, g, b, a: 0 to 1)
//    "image": "ui:...",    a picture over the whole screen (from the GUI section)
//    "elements": [...]}    drawn in order, each after its parent
//
// An element:
//
//   {"id": "play", "kind": "button", "parent": "",   a panel's id, or "" for the screen
//    "anchor": "center",   where on its parent it hangs: top_left, top, top_right, left,
//                          center, right, bottom_left, bottom, bottom_right, or fill
//    "x": 0, "y": 0,       dp from the anchor (right and down are positive); fill: the margin
//    "w": 240, "h": 56,    dp (fill: the parent's size less the margins)
//    "text": "New Game",   text, button and check
//    "image": "ui:library/gui/kenney/button_blue.png",   any element: a picture (from the
//                          Asset Library's GUI section) stretched over it; a button with one
//                          has no fill or border of its own unless its style gives them
//    "images": {...},      pictures for its states (each falls back as said):
//                            button  hover, pressed (else hover), disabled (else "image": its
//                                    normal picture)
//                            check, option   unchecked, checked (else unchecked): its box
//                            slider  track (the bar along it), pointer (the handle)
//    "look": "",           with an interface design (midgard/ui_design.h: the Menu Designer's,
//                          baked into the package): the design's element this one is drawn as,
//                          "" for the design's own for its kind, "none" to keep Midgard's plain
//                          look; an element with its own "image" is never drawn from the design.
//                          Buttons so far; the other kinds follow
//    "enabled": true,      false: it can't be used (greyed, or its disabled picture) until a
//                          script enables it (midgard.ui.set_enabled)
//    "group": "difficulty",        an option: choosing one unchooses the others in its group
//    "style": {"font_size": 20, "color": [r, g, b, a], "background": [..], "border": [..],
//              "border_width": 2, "radius": 6, "align": "center", "bold": false,
//              "italic": false, "font": "OpenDyslexic" or "ui:library/fonts/roboto"},
//    "action": {"do": "close"}     a button: none, close (this screen), open (another:
//                                  "screen": id), quit (the game), respawn (the player back
//                                  where it arrived, its stats refilled), or event (scripts)
//    "binds": "volume:music",      a slider: a bus's volume (master, music, effects, voice,
//                                  ambience, interface), the player's setting
//    "binds": "video:vsync",       a check: VSync (the player's setting: ticked, the picture
//                                  waits for the display's refresh)
//    "binds": "key:jump",          a button: the key for an action; clicked, the next key
//                                  pressed becomes it (the player's setting)
//    "min": 0, "max": 1, "step": 0.1, "value": 0.5}    a slider; a check's "value" is true/false
//    "editable": true,             a field the player can type in (else read-only, until the
//                                  game makes it editable)
//    "scroll": true,               a panel: what it holds scrolls when it doesn't fit (a plain
//    panel:
//                                  it is never drawn from an interface design)
//    "lines": 4,                   a field's lines: more than 1 is a text box for a few
//                                  sentences (a world's description)
//
// The worlds' and characters' screens (milestone 6.2) are made of these, bound to what they
// show (the game fills them, and does their buttons' actions):
//    a list:   worlds:list (the player's worlds), characters:list, world:shapes (the home
//              world's shapes New World offers), world:difficulties (the game's levels)
//    a field:  world:name, world:description, world:seed, character:name (always editable)
//    a slider: world:size (from the least to the most size New World allows)
//    a text:   world:size (that size, in metres or km), worlds:said, world:said,
//              characters:said (what happened: "Deleted."), characters:current (who plays)
//    buttons:  play_world, rename_world, delete_world (pressed twice: it asks first),
//              create_world (made and played), choose_character, create_character,
//              rename_character, delete_character (pressed twice)
//
// Kinds: panel (a box that holds others), text, button, slider, check (a box to tick with its
// text), option (one choice of a group, with its text), image (a picture alone: a logo), field
// (a text box, read-only until made editable: a portal's name), list (rows of buttons the game
// fills: a portal menu's destinations).
// Action "rename": a portal menu's Rename button (it becomes Save while the name is edited).
// Lengths are in dp, so a screen is the same size to the eye on every display, inside the safe area
// (clear of a phone's notch). Scripts show and hide screens and hear their buttons
// (midgard.ui.show, on_click); the runtime draws them with RmlUi (screen_rml).
#pragma once

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace midgard {

struct Design;  // midgard/ui_design.h

class ScreenError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

using Rgba = std::array<double, 4>;

struct ScreenStyle {
    std::optional<double> font_size;  // dp
    std::optional<Rgba> color, background, border;
    std::optional<double> border_width, radius;  // dp
    std::string align;                           // "", left, center, right
    bool bold = false, italic = false;
    // The font: "" (Inconsolata, the default), "Inconsolata", "OpenDyslexic" (Midgard's own), or
    // a font from the Asset Library's Fonts section: "ui:" and its folder (all its .ttf and
    // .otf files: regular, bold, italic, as it has them).
    std::string font;
    bool operator==(const ScreenStyle&) const = default;
};

// A text's look from JSON ({"font_size", "color", "bold", "italic", "font"}: what a HUD stat's
// label and value take, midgard/stats.h); `who` names it in a ScreenError.
ScreenStyle text_style_from_json(const std::string& json, const std::string& who);
// The CSS for it (font-size, color, font-weight, font-style, font-family), for RmlUi.
std::string text_style_css(const ScreenStyle& style);

struct ScreenElement {
    std::string id, kind, parent;
    std::string anchor = "top_left";
    double x = 0.0, y = 0.0, w = 100.0, h = 40.0;
    std::string text;
    std::string english;  // the text as the designer wrote it, kept when a language replaces `text`
    std::string image;    // a "ui:" content id ("": none)
    std::map<std::string, std::string> images;  // by state (screen_image_states)
    std::string look;  // an interface design's element ("": the kind's own, "none": none)
    bool enabled = true;
    std::string group;  // an option's
    ScreenStyle style;
    std::string action = "none";  // buttons: none, close, open, quit, respawn, event
    std::string binds;            // "volume:<bus>" (a slider), "key:<action>" (a button)
    std::string target;           // open: the screen
    double min = 0.0, max = 1.0, step = 0.0, value = 0.0;  // sliders; checks: value 0 or 1
    bool editable = false;                                 // a field the player can type in
    int lines = 1;        // a field's lines (more than 1: a text box)
    bool scroll = false;  // a panel: its contents scroll up and down
};

// The project-wide default fonts (the Project Page's): used where an element doesn't pick its own.
// Each is "" (Midgard's: Inconsolata), "Inconsolata", "OpenDyslexic" or an Asset Library font
// ("ui:<its folder>").
struct DefaultFonts {
    std::string captions;  // the text on buttons, check boxes and option buttons
    std::string text;      // text elements
    std::string entries;   // text boxes, text areas and lists (the rows)
    std::string values;    // the HUD's stat values (the numbers)
    bool operator==(const DefaultFonts&) const = default;
};
// The default for an element of this kind (screen_kinds); "" for none.
std::string default_font_for(const DefaultFonts& fonts, const std::string& kind);
// Whether this is a font the format knows (see DefaultFonts).
bool is_font_name(const std::string& font);

struct ScreenDef {
    std::string id, name;
    std::string role;             // "", splash, title, pause, settings, game_over
    std::string stat = "health";  // game_over: the stat that, run out, shows it
    bool modal = true, pauses = false, music = true;
    std::optional<Rgba> background;
    std::string image;     // over the whole screen
    double seconds = 0.0;  // a splash screen: it shows at least this long (0 to 60)
    std::vector<ScreenElement> elements;
    // The interface design the package carries (the game attaches it to every screen it loads);
    // elements are drawn from it where it has a picture for them.
    std::shared_ptr<const Design> design;
    // The default fonts (the game attaches them to every screen it loads, from its settings); an
    // element's own font comes first. A screen's JSON may carry them as "default_fonts" (the
    // Menu editor's preview does).
    DefaultFonts fonts;

    const ScreenElement* find(const std::string& element) const;
};

// The names the format knows.
const std::vector<std::string>& screen_kinds();  // panel, text, button, slider, check, option,
                                                 // image, field, list
// The pictures a kind has for its states (besides its "image"): a button's hover, pressed and
// disabled; a check's and an option's unchecked and checked; a slider's track and pointer.
const std::vector<std::string>& screen_image_states(const std::string& kind);
const std::vector<std::string>& screen_anchors();  // top_left ... bottom_right, fill
const std::vector<std::string>& screen_actions();  // none, close, open, quit, respawn, event
const std::vector<std::string>& screen_roles();    // "", splash, title, pause, settings,
                                                   // game_over
const std::vector<std::string>& screen_buses();    // master, music, effects, voice, ambience,
                                                   // interface
// What an element of this kind can be bound to on the worlds' and characters' screens.
const std::vector<std::string>& screen_world_binds(const std::string& kind);

// A screen from its table row. Throws ScreenError naming the screen and what's wrong: an
// unknown kind or anchor, an element without an id or with one used twice, a parent that isn't
// a panel before it, a number that isn't one.
ScreenDef screen_from_json(const std::string& id, const std::string& name, const std::string& json);

// The screen as an RmlUi document: each element a <div> (a panel or text), <button> or <input>
// with id "el-<id>", placed by its anchor. Its look comes from midgard://base.rcss and its own
// style.
std::string screen_rml(const ScreenDef& screen);

// The pictures a screen shows ("ui:" content ids, each once, then the design's "design:<id>/<file>"
// ones its elements use), and the name each goes by in the UI (Ui::set_image;
// midgard://image/NAME).
std::vector<std::string> screen_images(const ScreenDef& screen);
std::string screen_image_name(const std::string& content);
// The Asset Library fonts a screen's text uses (their "ui:" folders, each once), and the family
// name each is loaded under in the UI (Ui::add_font).
std::vector<std::string> screen_fonts(const ScreenDef& screen);
std::string screen_font_family(const std::string& font);

// Midgard's own portal menu (a "portal" screen: the game shows it at a portal unless the game
// has one of its own): a title, the portal's name with Rename, a line it says things on
// (binds "portal:said"), the other portals, and Close.
const ScreenDef& default_portal_screen();
// Its JSON, as the Menu editor's Portal menu template starts.
const char* default_portal_screen_json();

// The HUD's stat bars drawn from an interface design's progress bar (its default one): style
// rules for the HUD's ".track" and ".fill" (the track stretched along its length, the fill
// inside it stretched to the stat's share), and the pictures they use (design content ids, as
// screen_images gives). Both are empty if the design has no progress bar.
std::string hud_bar_rules(const Design& design);
std::vector<std::string> hud_bar_images(const Design& design);

// Text as RML shows it (<, >, & and quotes escaped).
std::string rml_escape(const std::string& text);

}  // namespace midgard
