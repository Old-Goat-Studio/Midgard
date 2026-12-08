// SPDX-License-Identifier: Apache-2.0
// Messages and language packs (milestone 6.4 step 2).
#include <doctest/doctest.h>

#include <fstream>

#include "midgard/language_pack.h"
#include "midgard/messages.h"

using namespace midgard;
namespace lp = midgard::language_pack;

TEST_CASE("messages: placeholders, plural, select and escapes") {
    using messages::format;
    CHECK(format("Hi {name}!", "en", {{"name", "Ana"}}) == "Hi Ana!");
    CHECK(format("{who} and {other}", "en", {{"who", "x"}}) == "x and {other}");  // (left as is)
    const std::string wolves = "{count, plural, =0 {no wolves} one {# wolf} other {# wolves}}";
    CHECK(format(wolves, "en", {{"count", "0"}}) == "no wolves");
    CHECK(format(wolves, "en", {{"count", "1"}}) == "1 wolf");
    CHECK(format(wolves, "en", {{"count", "3"}}) == "3 wolves");
    const std::string who = "{who, select, she {her} he {him} other {them}}";
    CHECK(format(who, "en", {{"who", "she"}}) == "her");
    CHECK(format(who, "en", {{"who", "ze"}}) == "them");
    CHECK(format("a \\{b\\} \\# \\\\", "en", {}) == "a {b} # \\");
    CHECK(format("5 # here", "en", {}) == "5 # here");  // (# means a number only inside plural)
    // Placeholders inside a branch.
    CHECK(format("{n, plural, one {{who} has # coin} other {{who} has # coins}}", "en",
                 {{"n", "2"}, {"who", "Ana"}}) == "Ana has 2 coins");
}

TEST_CASE("messages: a broken message is an error and is returned as written") {
    for (const char* bad : {"{open", "close}", "{n, plural, one {x}}", "{n, plural one {x}}",
                            "{n, shout, other {x}}", "{}"}) {
        CAPTURE(bad);
        CHECK(!messages::check(bad).empty());
        std::string why;
        CHECK(messages::format(bad, "en", {{"n", "1"}}, &why) == bad);
        CHECK(!why.empty());
    }
    CHECK(messages::check("{n, plural, one {# a} other {# b}} and {x}").empty());
    CHECK(messages::placeholders("{n, plural, one {{who} #} other {#}} {x}") ==
          std::map<std::string, int>{{"n", 1}, {"who", 1}, {"x", 1}});
}

TEST_CASE("messages: plural rules for the languages likely to be translated into") {
    const auto cat = [](const char* l, double n) { return messages::plural_category(l, n); };
    CHECK(cat("en", 1) == "one");
    CHECK(cat("en", 2) == "other");
    CHECK(cat("en", 1.5) == "other");
    CHECK(cat("fr", 0) == "one");
    CHECK(cat("fr", 1.5) == "one");
    CHECK(cat("fr", 2) == "other");
    CHECK(cat("pt-BR", 1) == "one");
    CHECK(cat("ja", 1) == "other");
    CHECK(cat("ru", 1) == "one");
    CHECK(cat("ru", 21) == "one");
    CHECK(cat("ru", 11) == "many");
    CHECK(cat("ru", 3) == "few");
    CHECK(cat("ru", 12) == "many");
    CHECK(cat("ru", 5) == "many");
    CHECK(cat("pl", 1) == "one");
    CHECK(cat("pl", 22) == "few");
    CHECK(cat("pl", 5) == "many");
    CHECK(cat("cs", 3) == "few");
    CHECK(cat("cs", 5) == "other");
    CHECK(cat("ar", 0) == "zero");
    CHECK(cat("ar", 2) == "two");
    CHECK(cat("ar", 5) == "few");
    CHECK(cat("ar", 15) == "many");
    CHECK(cat("ar", 100) == "other");
    CHECK(cat("ro", 0) == "few");
    CHECK(cat("sl", 102) == "two");
    CHECK(cat("lt", 21) == "one");
    CHECK(cat("lv", 20) == "zero");
    CHECK(cat("hi", 0) == "one");
    CHECK(cat("xx", 1) == "one");  // (a language not known: as English)
    // Russian in a message.
    const std::string m = "{n, plural, one {# волк} few {# волка} many {# волков} other {# волка}}";
    CHECK(messages::format(m, "ru", {{"n", "21"}}) == "21 волк");
    CHECK(messages::format(m, "ru", {{"n", "3"}}) == "3 волка");
    CHECK(messages::format(m, "ru", {{"n", "11"}}) == "11 волков");
    for (const char* const* l = messages::plural_languages(); *l; ++l)
        CHECK(!messages::plural_category(*l, 1).empty());
}

TEST_CASE("language packs: PO and CSV are read, with the needs-review marks") {
    const lp::Pack po = lp::parse_po(
        "# a comment\nmsgid \"\"\nmsgstr \"Content-Type: text/plain; charset=UTF-8\\n\"\n\n"
        "msgctxt \"engine.saves.saved\"\nmsgid \"Saved.\"\nmsgstr \"Sauvegard\\u00e9.\"\n\n"
        "#, fuzzy\nmsgctxt \"engine.saves.quicksaved\"\nmsgid \"Quicksaved.\"\n"
        "msgstr \"\"\n\"Sauvegarde \"\n\"rapide.\"\n\n"
        "msgctxt \"engine.portal.title\"\nmsgid \"Portal\"\nmsgstr \"\"\n");
    CHECK(po.strings.size() == 2);
    CHECK(po.strings.at("engine.saves.quicksaved") == "Sauvegarde rapide.");
    CHECK(po.review == std::set<std::string>{"engine.saves.quicksaved"});
    const lp::Pack csv = lp::parse_csv(
        "key,english,translation,note\r\n"
        "engine.saves.saved,Saved.,Sauvegardé.,\r\n"
        "a.b,\"Hello, \"\"you\"\"\",\"Bonjour,\n\"\"toi\"\"\",a note\r\n"
        "empty,x,,\r\n");
    CHECK(csv.strings.size() == 2);
    CHECK(csv.strings.at("a.b") == "Bonjour,\n\"toi\"");
    CHECK_THROWS_AS(lp::parse_csv("a,b\n1,2\n"), lp::PackError);
    CHECK_THROWS_AS(lp::parse_csv("key,translation\n\"open,x\n"), lp::PackError);
}

TEST_CASE("language packs: a folder loads, and the check says what's missing, unused or broken") {
    const auto dir = std::filesystem::temp_directory_path() / "midgard_lp_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "languages" / "fr");
    std::filesystem::create_directories(dir / "languages" / "empty");
    {
        std::ofstream(dir / "languages" / "fr" / "pack.json")
            << R"({"code": "fr", "name": "Français", "font": "f.ttf"})";
        std::ofstream(dir / "languages" / "fr" / "strings.csv")
            << "key,translation\nk.one,Un\nk.count,\"{n, plural, one {# loup} other {# loups}}\"\n"
               "k.bad,{oops\nk.extra,{name} ici\nk.gone,Parti\n";
        std::ofstream(dir / "languages" / "empty" / "pack.json") << R"({"code": "xx"})";
    }
    std::vector<std::string> problems;
    const auto found = lp::find({dir / "languages"}, &problems);
    REQUIRE(found.size() == 1);
    CHECK(found[0].code == "fr");
    CHECK(found[0].name == "Français");
    CHECK(problems.size() == 1);  // (the folder with no strings)
    lp::Pack pack = lp::load(found[0].folder);
    const std::map<std::string, std::string> english = {{"k.one", "One"},
                                                        {"k.count", "{n} wolves"},
                                                        {"k.bad", "Bad"},
                                                        {"k.extra", "Plain"},
                                                        {"k.todo", "Todo"}};
    const lp::Report r = lp::check(pack, english);
    CHECK(r.missing == std::vector<std::string>{"k.todo"});
    CHECK(r.unused == std::vector<std::string>{"k.gone"});
    CHECK(r.broken.size() == 2);  // k.bad can't be read; k.extra uses {name}
    CHECK(!pack.strings.contains("k.bad"));
    CHECK(!pack.strings.contains("k.extra"));
    CHECK(pack.strings.contains("k.one"));
    std::filesystem::remove_all(dir);
}

TEST_CASE("messages: pseudo-localisation lengthens and accents, and keeps the message working") {
    using messages::pseudo;
    CHECK(pseudo("Save") == "[Šàvé ~~]");
    CHECK(pseudo("").empty());
    CHECK(pseudo("42") == "42");  // (nothing to stand in for)
    const std::string plain = "Press {use} to open {name}";
    const std::string p = pseudo(plain);
    CHECK(p.find("{use}") != std::string::npos);
    CHECK(p.find("{name}") != std::string::npos);
    CHECK(p.size() > plain.size() * 12 / 10);
    const std::string wolves = "{count, plural, one {# wolf} other {# wolves}} left";
    const std::string pw = pseudo(wolves);
    CHECK(messages::check(pw).empty());
    CHECK(messages::placeholders(pw) == messages::placeholders(wolves));
    CHECK(messages::format(pw, "en", {{"count", "1"}}).starts_with("[1 "));
    CHECK(messages::format(pw, "en", {{"count", "3"}}).find("3 ") != std::string::npos);
    CHECK(pseudo("a \{b\}").find("\{b\}") != std::string::npos);
    // The words in a plural or select are changed, its keys are not.
    CHECK(pseudo("{w, select, she {her} other {them}}").find("other {") != std::string::npos);
}

TEST_CASE("language packs: the translator's kit is written as PO and CSV, and reads back") {
    const std::vector<lp::Row> rows = {{"a.one", "Hello \"you\"\nbye", "A note"},
                                       {"a.two", "Two, three", ""},
                                       {"a.three", "Three", "x"}};
    const std::map<std::string, std::string> done = {{"a.one", "Bonjour \"toi\"\nsalut"},
                                                     {"a.two", "Deux, trois"}};
    const lp::Pack po = lp::parse_po(lp::po_text("fr", rows, done));
    CHECK(po.strings == done);
    const std::string kit = lp::po_text("fr", rows, {});
    CHECK(kit.find("#. A note") != std::string::npos);
    CHECK(kit.find("\"Language: fr\\n\"") != std::string::npos);
    CHECK(lp::parse_po(kit).strings.empty());  // (untranslated: nothing yet)
    const lp::Pack csv = lp::parse_csv(lp::csv_text(rows, done));
    CHECK(csv.strings == done);
}
