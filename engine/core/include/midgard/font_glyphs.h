// SPDX-License-Identifier: Apache-2.0
// Which characters a font can draw (milestone 6.4 step 6): reads a TrueType or OpenType file's
// character map (cmap formats 4, 12 and 13, the ones fonts use for Unicode) so a language pack's
// text can be checked against the font it will be drawn in, before a player sees empty boxes.
#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace midgard::font_glyphs {

// True if the font (a .ttf or .otf file's bytes) has a glyph for the code point. False for a
// font that can't be read.
bool covers(std::span<const std::uint8_t> font, char32_t code_point);

// The characters of `utf8` text the font can't draw, each once, in the order they first appear,
// as UTF-8 (spaces, control characters and the zero-width ones need no glyph). Empty: all drawn.
std::string missing(std::span<const std::uint8_t> font, const std::string& utf8);

// The code points of UTF-8 text (an invalid byte is skipped).
std::u32string decode(const std::string& utf8);
std::string encode(char32_t code_point);

}  // namespace midgard::font_glyphs
