// SPDX-License-Identifier: Apache-2.0
#include "midgard/language_pack.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>

#include "midgard/messages.h"

namespace midgard::language_pack {

namespace fs = std::filesystem;

namespace {

std::string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw PackError("can't read " + path.filename().string());
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);  // (a BOM)
    return text;
}

// The text inside a PO string literal's quotes, escapes undone.
std::string po_string(const std::string& line, size_t from) {
    const size_t open = line.find('"', from);
    const size_t close = line.rfind('"');
    if (open == std::string::npos || close <= open) throw PackError("a PO string has no quotes");
    std::string out;
    for (size_t i = open + 1; i < close; ++i) {
        if (line[i] != '\\' || i + 1 >= close) {
            out += line[i];
            continue;
        }
        switch (line[++i]) {
            case 'n':
                out += '\n';
                break;
            case 't':
                out += '\t';
                break;
            case 'r':
                out += '\r';
                break;
            default:
                out += line[i];
                break;  // \" and \\ as themselves
        }
    }
    return out;
}

}  // namespace

bool is_rtl(const Info& info) {
    if (info.rtl) return true;
    std::string base = info.code.substr(0, info.code.find_first_of("-_"));
    for (char& c : base) c = char(std::tolower(static_cast<unsigned char>(c)));
    for (const char* r : {"ar", "he", "iw", "fa", "ur", "yi", "ps", "sd", "dv", "ku", "ckb"})
        if (base == r) return true;
    return false;
}

Pack parse_po(const std::string& text) {
    Pack pack;
    std::string ctx, id, str, *into = nullptr;
    bool fuzzy = false, have = false;
    const auto flush = [&] {
        if (have && !ctx.empty() && !str.empty()) {
            pack.strings[ctx] = str;
            if (fuzzy) pack.review.insert(ctx);
        }
        ctx.clear();
        id.clear();
        str.clear();
        into = nullptr;
        fuzzy = have = false;
    };
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty()) {
            flush();
            continue;
        }
        if (line.starts_with("#,")) {
            if (line.find("fuzzy") != std::string::npos) fuzzy = true;
        } else if (line[0] == '#') {
            continue;
        } else if (line.starts_with("msgctxt")) {
            if (have && !str.empty()) flush();
            ctx = po_string(line, 7);
            into = &ctx;
            have = true;
        } else if (line.starts_with("msgid")) {
            id = po_string(line, 5);
            into = &id;
            have = true;
        } else if (line.starts_with("msgstr")) {
            str = po_string(line, 6);
            into = &str;
        } else if (line[0] == '"' && into) {
            *into += po_string(line, 0);
        } else {
            throw PackError("a PO line can't be read: " + line.substr(0, 40));
        }
    }
    flush();
    return pack;
}

Pack parse_csv(const std::string& text) {
    // RFC 4180 rows: commas, quotes doubled inside quoted fields, newlines allowed in quotes.
    std::vector<std::vector<std::string>> rows(1);
    std::string field;
    bool quoted = false, any = false;
    const auto end_field = [&] {
        rows.back().push_back(field);
        field.clear();
        any = false;
    };
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) {
            if (c == '"' && i + 1 < text.size() && text[i + 1] == '"') {
                field += '"';
                ++i;
            } else if (c == '"') {
                quoted = false;
            } else {
                field += c;
            }
        } else if (c == '"' && field.empty()) {
            quoted = any = true;
        } else if (c == ',') {
            end_field();
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
            end_field();
            rows.emplace_back();
        } else {
            field += c;
            any = true;
        }
    }
    if (quoted) throw PackError("a quote in the CSV is never closed");
    if (any || !field.empty() || !rows.back().empty()) end_field();
    if (rows.back().empty()) rows.pop_back();
    if (rows.empty()) return {};
    const auto& head = rows[0];
    const auto column = [&](std::initializer_list<const char*> names) -> int {
        for (const char* n : names)
            for (size_t c = 0; c < head.size(); ++c)
                if (head[c] == n) return int(c);
        return -1;
    };
    const int key = column({"key"});
    const int tr = column({"translation", "text"});
    if (key < 0 || tr < 0) throw PackError("the CSV needs 'key' and 'translation' columns");
    Pack pack;
    const int review = column({"review", "needs_review"});
    for (size_t r = 1; r < rows.size(); ++r) {
        const auto& row = rows[r];
        if (row.size() <= size_t(std::max(key, tr)) || row[key].empty() || row[tr].empty())
            continue;
        pack.strings[row[key]] = row[tr];
        if (review >= 0 && size_t(review) < row.size() &&
            (row[review] == "1" || row[review] == "yes" || row[review] == "true"))
            pack.review.insert(row[key]);
    }
    return pack;
}

Pack load(const fs::path& folder) {
    const fs::path meta = folder / "pack.json";
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(read_file(meta));
    } catch (const nlohmann::json::exception& e) {
        throw PackError(folder.filename().string() + "/pack.json isn't valid: " + e.what());
    }
    Pack pack;
    if (fs::exists(folder / "strings.po"))
        pack = parse_po(read_file(folder / "strings.po"));
    else if (fs::exists(folder / "strings.csv"))
        pack = parse_csv(read_file(folder / "strings.csv"));
    else
        throw PackError(folder.filename().string() + " has no strings.po or strings.csv");
    Info& info = pack.info;
    info.folder = folder;
    info.code = j.value("code", std::string());
    if (info.code.empty()) throw PackError(folder.filename().string() + "/pack.json has no code");
    info.name = j.value("name", info.code);
    info.font = j.value("font", std::string());
    info.rtl = j.value("rtl", false);
    return pack;
}

std::vector<Info> find(const std::vector<fs::path>& folders, std::vector<std::string>* problems) {
    std::vector<Info> out;
    for (const fs::path& root : folders) {
        std::error_code ec;
        std::vector<fs::path> subs;
        for (const auto& e : fs::directory_iterator(root, ec))
            if (e.is_directory(ec) && fs::exists(e.path() / "pack.json", ec))
                subs.push_back(e.path());
        std::sort(subs.begin(), subs.end());
        for (const fs::path& sub : subs) {
            try {
                const Pack pack = load(sub);
                const bool seen = std::any_of(out.begin(), out.end(), [&](const Info& i) {
                    return i.code == pack.info.code;
                });
                if (!seen) out.push_back(pack.info);
            } catch (const std::exception& e) {
                if (problems) problems->push_back(e.what());
            }
        }
    }
    return out;
}

namespace {

std::string po_escape(const std::string& text) {
    std::string out;
    for (const char c : text) {
        if (c == '\\') {
            out += "\\\\";
        } else if (c == '"') {
            out += "\\\"";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\t') {
            out += "\\t";
        } else if (c != '\r') {
            out += c;
        }
    }
    return out;
}

std::string csv_field(const std::string& text) {
    if (text.find_first_of(",\"\r\n") == std::string::npos) return text;
    std::string out = "\"";
    for (const char c : text) out += c == '"' ? std::string("\"\"") : std::string(1, c);
    return out + "\"";
}

}  // namespace

std::string po_text(const std::string& code, const std::vector<Row>& rows,
                    const std::map<std::string, std::string>& translations) {
    std::string out =
        "msgid \"\"\nmsgstr \"\"\n\"Content-Type: text/plain; charset=UTF-8\\n\"\n"
        "\"Language: " +
        code + "\\n\"\n";
    for (const Row& r : rows) {
        out += "\n";
        if (!r.note.empty()) {
            std::string note = r.note;
            std::replace(note.begin(), note.end(), '\n', ' ');
            out += "#. " + note + "\n";
        }
        const auto t = translations.find(r.key);
        out += "msgctxt \"" + po_escape(r.key) + "\"\nmsgid \"" + po_escape(r.english) +
               "\"\nmsgstr \"" + (t == translations.end() ? "" : po_escape(t->second)) + "\"\n";
    }
    return out;
}

std::string csv_text(const std::vector<Row>& rows,
                     const std::map<std::string, std::string>& translations) {
    std::string out = "key,english,translation,note,review\r\n";
    for (const Row& r : rows) {
        const auto t = translations.find(r.key);
        out += csv_field(r.key) + "," + csv_field(r.english) + "," +
               csv_field(t == translations.end() ? "" : t->second) + "," + csv_field(r.note) +
               ",\r\n";
    }
    return out;
}

Report check(Pack& pack, const std::map<std::string, std::string>& english) {
    Report r;
    for (const auto& [key, en] : english)
        if (!pack.strings.contains(key)) r.missing.push_back(key);
    std::vector<std::string> drop;
    for (const auto& [key, message] : pack.strings) {
        const auto en = english.find(key);
        if (en == english.end()) {
            r.unused.push_back(key);
            continue;
        }
        if (const std::string why = messages::check(message); !why.empty()) {
            r.broken.push_back(key + ": " + why);
            drop.push_back(key);
            continue;
        }
        const auto have = messages::placeholders(message),
                   want = messages::placeholders(en->second);
        for (const auto& [name, n] : have)
            if (!want.contains(name)) {
                r.broken.push_back(key + ": uses {" + name + "}, which the English doesn't");
                drop.push_back(key);
                break;
            }
    }
    for (const std::string& key : drop) pack.strings.erase(key);
    return r;
}

}  // namespace midgard::language_pack
