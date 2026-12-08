// SPDX-License-Identifier: Apache-2.0
// Player-facing text with keys (milestone 6.4 step 1): the engine's own table, placeholders, and
// a language's strings replacing the designer's text by key.
#include <doctest/doctest.h>

#include <set>

#include "midgard/strings.h"

using namespace midgard;

TEST_CASE(
    "strings: the engine's table has each key once, with a note, and its placeholders named") {
    std::set<std::string> seen;
    for (const strings::Entry& e : strings::engine_table()) {
        CAPTURE(e.key);
        CHECK(std::string(e.key).starts_with("engine."));
        CHECK(seen.insert(e.key).second);
        CHECK(std::string(e.english).size() > 0);
        CHECK(std::string(e.note).size() > 0);
        // (every {placeholder} is closed)
        int open = 0;
        for (const char* p = e.english; *p; ++p) open += *p == '{' ? 1 : *p == '}' ? -1 : 0;
        CHECK(open == 0);
    }
    CHECK(strings::engine_english("engine.saves.saved") == std::string("Saved."));
    CHECK(strings::engine_english("engine.nope") == nullptr);
}

TEST_CASE("strings: placeholders are filled in, and unknown ones are left as they are") {
    CHECK(strings::substitute("Deleted '{name}'.", {{"name", "Astrid"}}) == "Deleted 'Astrid'.");
    CHECK(strings::substitute("{a}{b}{a}", {{"a", "1"}, {"b", "2"}}) == "121");
    CHECK(strings::substitute("{who} and {other}", {{"who", "x"}}) == "x and {other}");
    CHECK(strings::substitute("no braces } or { open", {}) == "no braces } or { open");
    CHECK(strings::substitute("", {{"a", "b"}}).empty());
}
