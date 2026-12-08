// SPDX-License-Identifier: Apache-2.0
#include "midgard/messages.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace midgard::messages {

namespace {

std::string base_language(const std::string& code) {
    std::string out;
    for (const char c : code) {
        if (c == '-' || c == '_') break;
        out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

bool in(double v, double lo, double hi) {
    return v >= lo && v <= hi;
}

}  // namespace

const char* const* plural_languages() {
    static const char* const list[] = {
        "en", "de", "nl", "sv", "da", "nb", "no", "it", "es", "el", "fi", "hu", "et",   "bg",
        "ca", "tr", "fr", "pt", "ru", "uk", "pl", "cs", "sk", "ar", "hi", "bn", "ro",   "sl",
        "lt", "lv", "hr", "sr", "bs", "ja", "zh", "ko", "vi", "th", "id", "ms", nullptr};
    return list;
}

std::string plural_category(const std::string& language, double n) {
    const std::string lang = base_language(language);
    n = std::fabs(n);
    const bool whole = n == std::floor(n);
    const double i = std::floor(n);
    const double m10 = std::fmod(i, 10.0), m100 = std::fmod(i, 100.0);
    for (const char* none : {"ja", "zh", "ko", "vi", "th", "id", "ms"})
        if (lang == none) return "other";
    if (lang == "fr" || lang == "pt") return in(n, 0, 2) && n < 2 ? "one" : "other";
    if (lang == "hi" || lang == "bn") return n >= 0 && n <= 1 ? "one" : "other";
    if (lang == "ru" || lang == "uk") {
        if (!whole) return "other";
        if (m10 == 1 && m100 != 11) return "one";
        if (in(m10, 2, 4) && !in(m100, 12, 14)) return "few";
        return "many";
    }
    if (lang == "hr" || lang == "sr" || lang == "bs") {
        if (!whole) return "other";
        if (m10 == 1 && m100 != 11) return "one";
        if (in(m10, 2, 4) && !in(m100, 12, 14)) return "few";
        return "other";
    }
    if (lang == "pl") {
        if (!whole) return "other";
        if (n == 1) return "one";
        if (in(m10, 2, 4) && !in(m100, 12, 14)) return "few";
        return "many";
    }
    if (lang == "cs" || lang == "sk") {
        if (!whole) return "many";
        if (n == 1) return "one";
        if (in(n, 2, 4)) return "few";
        return "other";
    }
    if (lang == "ar") {
        if (!whole) return "other";
        if (n == 0) return "zero";
        if (n == 1) return "one";
        if (n == 2) return "two";
        if (in(m100, 3, 10)) return "few";
        if (in(m100, 11, 99)) return "many";
        return "other";
    }
    if (lang == "ro") {
        if (n == 1 && whole) return "one";
        if (!whole || n == 0 || in(m100, 2, 19)) return "few";
        return "other";
    }
    if (lang == "sl") {
        if (!whole) return "few";
        if (m100 == 1) return "one";
        if (m100 == 2) return "two";
        if (in(m100, 3, 4)) return "few";
        return "other";
    }
    if (lang == "lt") {
        if (!whole) return "many";
        if (m10 == 1 && !in(m100, 11, 19)) return "one";
        if (in(m10, 2, 9) && !in(m100, 11, 19)) return "few";
        return "other";
    }
    if (lang == "lv") {
        if (whole && (m10 == 0 || in(m100, 11, 19))) return "zero";
        if (whole && m10 == 1 && m100 != 11) return "one";
        return "other";
    }
    return n == 1 && whole ? "one" : "other";  // English and the many like it
}

namespace {

struct Parser {
    const std::string& s;
    const std::string& language;
    const Args& args;
    size_t at = 0;
    bool counting = false;  // only reading: no output (check, placeholders)
    std::map<std::string, int>* names = nullptr;

    [[noreturn]] void fail(const std::string& why) const {
        throw std::runtime_error(why + " (at character " + std::to_string(at + 1) + ")");
    }
    void skip_space() {
        while (at < s.size() && std::isspace(static_cast<unsigned char>(s[at]))) ++at;
    }
    std::string word(const char* stops) {
        skip_space();
        std::string out;
        while (at < s.size() && !std::strchr(stops, s[at]) &&
               !std::isspace(static_cast<unsigned char>(s[at])))
            out += s[at++];
        return out;
    }

    // Text up to a closing brace (when `nested`) or the end; `number` is what # reads as.
    std::string text(bool nested, const std::string* number) {
        std::string out;
        while (at < s.size()) {
            const char c = s[at];
            if (c == '\\' && at + 1 < s.size() && std::strchr("{}#\\", s[at + 1])) {
                out += s[at + 1];
                at += 2;
            } else if (c == '{') {
                out += placeholder();
            } else if (c == '}') {
                if (!nested) fail("a } with no { before it");
                return out;
            } else if (c == '#' && number) {
                out += *number;
                ++at;
            } else {
                out += c;
                ++at;
            }
        }
        if (nested) fail("a { is never closed");
        return out;
    }

    std::string placeholder() {
        const size_t start = at++;  // the {
        const std::string name = word(",}");
        if (name.empty()) fail("a { with no name");
        if (names) ++(*names)[name];
        skip_space();
        if (at < s.size() && s[at] == '}') {
            ++at;
            const auto it = args.find(name);
            return it == args.end() ? s.substr(start, at - start) : it->second;
        }
        if (at >= s.size() || s[at] != ',') fail("{" + name + " is not closed");
        ++at;
        const std::string kind = word(",}");
        skip_space();
        if (kind != "plural" && kind != "select") fail("'" + kind + "' is not plural or select");
        if (at >= s.size() || s[at] != ',') fail("{" + name + ", " + kind + " needs its choices");
        ++at;
        const auto it = args.find(name);
        const std::string value = it == args.end() ? std::string() : it->second;
        double number = 0.0;
        if (kind == "plural" && it != args.end()) {
            char* end = nullptr;
            number = std::strtod(value.c_str(), &end);
            if (end == value.c_str()) fail("{" + name + "} isn't a number");
        }
        std::string numtext = value;
        std::string chosen, other;
        bool have_other = false, have_chosen = false;
        const std::string category =
            kind == "plural" ? plural_category(language, number) : std::string();
        for (;;) {
            const std::string key = word("{}");
            if (key.empty()) break;
            skip_space();
            if (at >= s.size() || s[at] != '{') fail("'" + key + "' has no {text}");
            ++at;
            const std::string body = text(true, kind == "plural" ? &numtext : nullptr);
            ++at;  // the }
            if (key == "other") {
                other = body;
                have_other = true;
            }
            const bool exact = kind == "plural" && key.size() > 1 && key[0] == '=' &&
                               std::atof(key.c_str() + 1) == number;
            const bool match =
                kind == "plural" ? (key == category && !have_chosen) || exact : key == value;
            if (match && (exact || !have_chosen)) {
                chosen = body;
                have_chosen = true;
            }
        }
        skip_space();
        if (at >= s.size() || s[at] != '}') fail("{" + name + ", " + kind + " is not closed");
        ++at;
        if (!have_other) fail("{" + name + ", " + kind + " has no 'other' choice");
        if (it == args.end()) return s.substr(start, at - start);  // (no value: left as written)
        return have_chosen ? chosen : other;
    }
};

}  // namespace

std::string check(const std::string& message) {
    const Args none;
    const std::string language = "en";
    Parser p{message, language, none};
    try {
        p.text(false, nullptr);
    } catch (const std::runtime_error& e) {
        return e.what();
    }
    return {};
}

std::map<std::string, int> placeholders(const std::string& message) {
    std::map<std::string, int> out;
    const Args none;
    const std::string language = "en";
    Parser p{message, language, none};
    p.names = &out;
    try {
        p.text(false, nullptr);
    } catch (const std::runtime_error&) {
    }
    return out;
}

namespace {

struct Pseudo {
    const std::string& s;
    size_t at = 0;
    int letters = 0;

    static const char* accent(char c) {
        switch (c) {
            case 'a':
                return "\xC3\xA0";  // à
            case 'e':
                return "\xC3\xA9";  // é
            case 'i':
                return "\xC3\xAF";  // ï
            case 'o':
                return "\xC3\xB4";  // ô
            case 'u':
                return "\xC3\xBB";  // û
            case 'c':
                return "\xC3\xA7";  // ç
            case 'n':
                return "\xC3\xB1";  // ñ
            case 's':
                return "\xC5\xA1";  // š
            case 'y':
                return "\xC3\xBD";  // ý
            case 'z':
                return "\xC5\xBE";  // ž
            case 'A':
                return "\xC3\x85";  // Å
            case 'E':
                return "\xC3\x89";  // É
            case 'I':
                return "\xC3\x8E";  // Î
            case 'O':
                return "\xC3\x96";  // Ö
            case 'U':
                return "\xC3\x9B";  // Û
            case 'S':
                return "\xC5\xA0";  // Š
            case 'C':
                return "\xC3\x87";  // Ç
            case 'N':
                return "\xC3\x91";  // Ñ
            default:
                return nullptr;
        }
    }

    // Text up to a } (when nested) or the end. A placeholder's head is copied as it is; the text
    // in a plural's or select's choices is changed like any other.
    std::string text(bool nested) {
        std::string out;
        while (at < s.size()) {
            const char c = s[at];
            if (c == '\\' && at + 1 < s.size()) {
                out += s.substr(at, 2);
                at += 2;
            } else if (c == '{') {
                size_t head = at;
                while (head < s.size() && s[head] != '}' && s[head] != ',') ++head;
                if (head >= s.size() || s[head] == '}') {  // {name}
                    out += s.substr(at, (head < s.size() ? head + 1 : head) - at);
                    at = head < s.size() ? head + 1 : head;
                    continue;
                }
                // {name, kind, key {text} key {text}}
                size_t second = s.find(',', head + 1);
                if (second == std::string::npos) {
                    out += s.substr(at);
                    at = s.size();
                    break;
                }
                out += s.substr(at, second + 1 - at);
                at = second + 1;
                while (at < s.size() && s[at] != '}') {
                    const size_t open = s.find('{', at);
                    const size_t close = s.find('}', at);
                    if (open == std::string::npos || (close != std::string::npos && close < open)) {
                        out += s.substr(
                            at, close == std::string::npos ? std::string::npos : close - at);
                        at = close == std::string::npos ? s.size() : close;
                        break;
                    }
                    out += s.substr(at, open + 1 - at);  // the key and its {
                    at = open + 1;
                    out += text(true);
                    if (at < s.size()) out += s[at++];  // the }
                }
                if (at < s.size()) out += s[at++];  // the placeholder's }
            } else if (c == '}') {
                if (nested) return out;
                out += c;
                ++at;
            } else {
                if (const char* a = accent(c)) {
                    out += a;
                } else {
                    out += c;
                }
                if (std::isalpha(static_cast<unsigned char>(c))) ++letters;
                ++at;
            }
        }
        return out;
    }
};

}  // namespace

std::string pseudo(const std::string& message) {
    if (message.empty()) return message;
    Pseudo p{message};
    std::string out = p.text(false);
    if (p.letters == 0) return out;  // (a number, a symbol: nothing to stand in for)
    const int extra = std::max(1, (p.letters * 2 + 4) / 5);  // about 40 %
    return "[" + out + " " + std::string(static_cast<size_t>(extra), '~') + "]";
}

std::string format(const std::string& message, const std::string& language, const Args& args,
                   std::string* error) {
    if (message.find_first_of("{}\\") == std::string::npos) {
        if (error) error->clear();
        return message;
    }
    Parser p{message, language, args};
    try {
        std::string out = p.text(false, nullptr);
        if (error) error->clear();
        return out;
    } catch (const std::runtime_error& e) {
        if (error) *error = e.what();
        return message;
    }
}

}  // namespace midgard::messages
