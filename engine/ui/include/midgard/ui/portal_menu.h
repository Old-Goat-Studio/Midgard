// SPDX-License-Identifier: Apache-2.0
// The portal menu (midgard/scene.h's Portal): shown when the player presses Use at a portal.
// It is a screen (midgard/screen.h): the game's own with the "portal" role, made in the Menu
// editor, or Midgard's (default_portal_screen). Its parts are found by what they are: the first
// field is the portal's name, the first list the other portals (a button each), the button whose
// action is "rename" renames it, those whose action is "close" close the menu, and a text bound
// to "portal:said" says what happened.
//
// Renaming: the name is read-only until Rename is pressed; then the whole name is selected to
// type over and Rename says Save. Save (or Enter) renames; Esc (or a gamepad's B) gives up,
// putting the name back. Esc when not renaming closes the menu.
//
// It only says what the player chose (take()); the runtime asks the game to do it, after the
// UI's events, so nothing closes the menu while it is handling one.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "midgard/screen.h"

namespace Rml {
class ElementDocument;
}

namespace midgard::ui {

class Ui;

class PortalMenu {
public:
    struct Destination {
        std::string id;     // the portal's entity id
        std::string name;   // its name
        std::string place;  // where it is (its world's name; empty: not said)
    };
    // Opens the menu (modal: it takes the input) as `screen` lays it out, for the portal named
    // `name`, listing `destinations`. Throws UiError if its screen can't be read.
    // `save_text` is the Rename button's text while the name is edited.
    PortalMenu(Ui& ui, const ScreenDef& screen, const std::string& name,
               const std::vector<Destination>& destinations, const std::string& save_text = "Save");
    ~PortalMenu();
    PortalMenu(const PortalMenu&) = delete;
    PortalMenu& operator=(const PortalMenu&) = delete;

    // What the player chose since the last take(), if anything.
    struct Choice {
        enum class Kind { Rename, Travel, Close } kind = Kind::Close;
        std::string value;  // the new name, or the destination's id
    };
    std::optional<Choice> take();
    // A line on the menu ("Renamed."; "A name can't be empty.").
    void say(const std::string& text);
    // The name shown, as the game now has it (and renaming over).
    void set_name(const std::string& name);
    // The name is being edited (Rename pressed, not yet saved or given up).
    bool editing() const;
    // Renaming starts (as Rename does), or is given up (the name as it was; as Esc does).
    void start_rename();
    void cancel_rename();
    Rml::ElementDocument* document();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace midgard::ui
