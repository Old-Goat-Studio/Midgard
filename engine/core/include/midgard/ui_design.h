// SPDX-License-Identifier: Apache-2.0
// An interface design from the Menu Designer, as the cook baked it (editor/ui_baker.py): the
// pictures of each element in each state at each UI scale, and where in each picture the element
// sits, where its text goes, the text's colour and how it stretches. The game never runs the
// design's script; it reads this (ui/designs/<design>/bake.json in game.pak) and draws the
// pictures.
//
//   {"format": 1, "design": "walnut", "name": "Walnut", "scales": [1.0, 2.0],
//    "defaults": {"button": "buttons_1", ...},     the element a kind uses unless a screen's
//                                                  element names its own "look"
//    "pictures": [{"element": "buttons_1", "type": "button", "state": "normal",
//                  "scale": 2.0, "file": "buttons_1_normal_220x52_2x.png",
//                  "picture": [513, 177], "element_rect": [36, 36, 440, 104],
//                  "text_rect": [48, 44, 416, 88] or null, "text_colour": [r, g, b, a],
//                  "slice": [l, t, r, b] or null, ...}]}
//
// A slider is baked in layers: a picture each for its "track", "fill" and "thumb" in each state,
// cropped to the box it fills, with a "layer" and a "layer_rect" (that box in the whole picture,
// which "element_rect" is in too).
//
// A picture is bigger than its element (shadows, raised edges): `element_rect` is where the
// element's own box is inside it. Its pixels are the picture's own at `scale` (a UI scale of 2
// draws a picture baked at 2 one to one).
#pragma once

#include <array>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace midgard {

class DesignError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

using IntRect = std::array<int, 4>;  // x, y, w, h (a slice: left, top, right, bottom)

struct DesignPicture {
    std::string element, type, state, file, layer;  // (layer: "" for a whole picture)
    double scale = 1.0;
    int width = 0, height = 0;  // the picture's own size, in pixels
    IntRect element_rect{};
    std::optional<IntRect> text_rect;
    std::array<double, 4> text_colour{1.0, 1.0, 1.0, 1.0};
    std::optional<IntRect> slice;
    std::optional<IntRect> layer_rect;                    // a layer's box in the whole picture
    std::optional<IntRect> content_rect;                  // panels, canvases: the body
    std::optional<std::array<double, 4>> content_colour;  // ... and the colour of text on it
};

struct Design {
    std::string id, name;
    std::vector<double> scales;                   // the UI scales baked, least first
    std::map<std::string, std::string> defaults;  // element type -> element id
    // A chosen list row: the colour of the default button's face and its text colour (none if
    // the design didn't give them).
    std::optional<std::array<double, 3>> select_colour;
    std::optional<std::array<double, 4>> select_text;
    std::vector<DesignPicture> pictures;

    // The picture of an element in a state at a baked scale (nullptr if there is none).
    const DesignPicture* find(const std::string& element, const std::string& state, double scale,
                              const std::string& layer = "") const;
    // The element an element of this type uses: `look` names one ("" is the design's default
    // for the type, "none" is no design's picture at all); "" if the design has none.
    std::string element_for(const std::string& type, const std::string& look) const;
    // The content id of a picture's file in the package.
    std::string content_id(const DesignPicture& picture) const;
};

// A design from its bake.json. Throws DesignError for what it can't use.
Design design_from_json(const std::string& json);

}  // namespace midgard
