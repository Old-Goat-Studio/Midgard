// SPDX-License-Identifier: Apache-2.0
// Which characters a font can draw (milestone 6.4 step 6).
#include <doctest/doctest.h>

#include <fstream>
#include <iterator>
#include <vector>

#include "midgard/font_glyphs.h"
#include "midgard/ui/fonts.h"

using namespace midgard;

TEST_CASE("font glyphs: UTF-8 is decoded and encoded") {
    CHECK(font_glyphs::decode("a\xC3\xA9\xE6\x97\xA5\xF0\x9F\x98\x80") ==
          std::u32string{U'a', U'\u00E9', U'\u65E5', U'\U0001F600'});
    CHECK(font_glyphs::decode("a\xFF"
                              "b") == std::u32string{U'a', U'b'});  // (a bad byte is skipped)
    CHECK(font_glyphs::decode("\xE6\x97").empty());                 // (cut short)
    for (const char32_t c : {U'a', U'\u00E9', U'\u65E5', U'\U0001F600'})
        CHECK(font_glyphs::decode(font_glyphs::encode(c)) == std::u32string{c});
}

TEST_CASE(
    "font glyphs: the built-in fonts cover Latin and not CJK; an unreadable font covers nothing") {
    const auto font = ui::fonts::inconsolata();
    CHECK(font_glyphs::covers(font, U'A'));
    CHECK(font_glyphs::covers(font, U'\u00E9'));   // é
    CHECK(font_glyphs::covers(font, U'\u0161'));   // š (pseudo-localisation draws these)
    CHECK(font_glyphs::covers(font, U'\u00F1'));   // ñ
    CHECK(!font_glyphs::covers(font, U'\u65E5'));  // 日
    CHECK(!font_glyphs::covers(font, U'\u0E01'));  // ก
    CHECK(font_glyphs::missing(font, "Caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC \xE6\x97\xA5\n") ==
          "\xE6\x97\xA5\xE6\x9C\xAC");  // (each once, in order; spaces and newlines need none)
    CHECK(font_glyphs::missing(font, "plain text").empty());
    const std::vector<std::uint8_t> junk = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13};
    CHECK(!font_glyphs::covers(junk, U'A'));
    CHECK(!font_glyphs::covers({}, U'A'));
    // The pseudo language is drawable in the default font.
    for (const char* s :
         {"[\xC5\xA0\xC3\xA0v\xC3\xA9 ~~]", "\xC3\x85\xC3\x89\xC3\x8E\xC3\x96\xC3\x9B"})
        CHECK(font_glyphs::missing(font, s).empty());
}
