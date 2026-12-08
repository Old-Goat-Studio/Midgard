// SPDX-License-Identifier: Apache-2.0
// Language packs (milestone 6.4 step 2). A pack is a folder:
//
//   languages/<code>/pack.json    {"code": "fr", "name": "Français", "font": "font.ttf",
//                                  "rtl": false}
//                    strings.po   gettext PO: msgctxt is the key, msgid the English, msgstr the
//                                 translation ("#, fuzzy" marks one that needs review)
//                    strings.csv  (or this instead: key,english,translation,note, a header row)
//
// Packs are looked for in the game's own languages/ folder and in the player's (profile). A
// translation is a message (midgard/messages.h): the game uses it in place of the English for its
// key; a key the pack lacks, or whose message is broken, shows the English.
#pragma once

#include <filesystem>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace midgard::language_pack {

class PackError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct Info {
    std::string code, name;
    std::string font;  // a font file in the pack's folder ("": the game's own)
    bool rtl = false;  // written right to left (not supported yet: said when it loads)
    std::filesystem::path folder;
};

// Written right to left: the pack says so ("rtl": true), or its language is one that is (Arabic,
// Hebrew, Persian, Urdu, Yiddish, Pashto, Sindhi, Dhivehi, Kurdish). The game doesn't lay these
// out yet and refuses such a pack.
bool is_rtl(const Info& info);

struct Pack {
    Info info;
    std::map<std::string, std::string> strings;  // key -> message (empty translations left out)
    std::set<std::string> review;                // keys marked "needs review" (fuzzy)
};

// What a pack lacks or gets wrong, against the English table (key -> English).
struct Report {
    std::vector<std::string> missing;  // keys the game has that the pack hasn't
    std::vector<std::string> unused;   // keys the pack has that the game doesn't
    std::vector<std::string> broken;   // "key: why", messages that can't be read, or that use other
                                       // {placeholders} than the English (those are dropped)
    bool ok() const { return missing.empty() && unused.empty() && broken.empty(); }
};

// The text of a PO or CSV file as {key: translation} (and the fuzzy keys). Throws PackError.
Pack parse_po(const std::string& text);
Pack parse_csv(const std::string& text);

// A pack from its folder. Throws PackError if there is no pack.json, no code, or no strings.
Pack load(const std::filesystem::path& folder);
// The packs found in the folders' subfolders (each with a pack.json); the first folder to have a
// code wins. One that can't be read is left out and said in `problems` when given.
std::vector<Info> find(const std::vector<std::filesystem::path>& folders,
                       std::vector<std::string>* problems = nullptr);

// A text a translator is given: its key, its English, a note on where it is shown.
struct Row {
    std::string key, english, note;
};
// Every row with its translation (an empty one where there is none): a gettext PO file (the key
// as msgctxt; the note as a #. comment) or a CSV (key, english, translation, note), the kit a
// translator works from. `translations` is key -> text, from a pack or empty.
std::string po_text(const std::string& code, const std::vector<Row>& rows,
                    const std::map<std::string, std::string>& translations);
std::string csv_text(const std::vector<Row>& rows,
                     const std::map<std::string, std::string>& translations);

// Compares a pack with the English table; drops its broken messages from `pack.strings`.
Report check(Pack& pack, const std::map<std::string, std::string>& english);

}  // namespace midgard::language_pack
