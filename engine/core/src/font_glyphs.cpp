// SPDX-License-Identifier: Apache-2.0
#include "midgard/font_glyphs.h"

#include <algorithm>
#include <set>

namespace midgard::font_glyphs {

namespace {

using Bytes = std::span<const std::uint8_t>;

bool in_range(Bytes b, size_t at, size_t length) {
    return at <= b.size() && length <= b.size() - at;
}
std::uint32_t u16(Bytes b, size_t at) {
    return in_range(b, at, 2) ? (std::uint32_t(b[at]) << 8) | b[at + 1] : 0u;
}
std::uint32_t u32(Bytes b, size_t at) {
    return in_range(b, at, 4) ? (u16(b, at) << 16) | u16(b, at + 2) : 0u;
}

// The cmap table's offset, or 0.
size_t cmap_table(Bytes b) {
    if (b.size() < 12) return 0;
    const std::uint32_t tag = u32(b, 0);
    if (tag != 0x00010000u && tag != 0x4F54544Fu && tag != 0x74727565u)
        return 0;  // 1.0, OTTO, true
    const std::uint32_t tables = u16(b, 4);
    for (std::uint32_t i = 0; i < tables; ++i) {
        const size_t record = 12 + size_t(i) * 16;
        if (u32(b, record) == 0x636D6170u) return u32(b, record + 8);  // 'cmap'
    }
    return 0;
}

bool in_format4(Bytes b, size_t at, char32_t c) {
    if (c > 0xFFFF) return false;
    const std::uint32_t segs = u16(b, at + 6) / 2;
    const size_t ends = at + 14, starts = ends + segs * 2 + 2, deltas = starts + segs * 2,
                 offsets = deltas + segs * 2;
    for (std::uint32_t i = 0; i < segs; ++i) {
        if (c > u16(b, ends + i * 2)) continue;
        if (c < u16(b, starts + i * 2)) return false;
        const std::uint32_t delta = u16(b, deltas + i * 2), range = u16(b, offsets + i * 2);
        if (range == 0) return ((c + delta) & 0xFFFF) != 0;
        const size_t glyph_at = offsets + i * 2 + range + (c - u16(b, starts + i * 2)) * 2;
        const std::uint32_t glyph = u16(b, glyph_at);
        return glyph != 0 && ((glyph + delta) & 0xFFFF) != 0;
    }
    return false;
}

bool in_groups(Bytes b, size_t at, char32_t c, bool many_to_one) {
    const std::uint32_t groups = u32(b, at + 12);
    for (std::uint32_t i = 0; i < groups && i < 100000; ++i) {
        const size_t g = at + 16 + size_t(i) * 12;
        if (c < u32(b, g)) return false;
        if (c <= u32(b, g + 4))
            return many_to_one ? u32(b, g + 8) != 0 : u32(b, g + 8) + (c - u32(b, g)) != 0;
    }
    return false;
}

}  // namespace

bool covers(Bytes font, char32_t c) {
    const size_t cmap = cmap_table(font);
    if (cmap == 0) return false;
    const std::uint32_t subtables = u16(font, cmap + 2);
    for (std::uint32_t i = 0; i < subtables; ++i) {
        const std::uint32_t platform = u16(font, cmap + 4 + i * 8);
        const std::uint32_t encoding = u16(font, cmap + 6 + i * 8);
        const bool unicode = platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10));
        if (!unicode) continue;
        const size_t at = cmap + u32(font, cmap + 8 + i * 8);
        switch (u16(font, at)) {
            case 4:
                if (in_format4(font, at, c)) return true;
                break;
            case 12:
                if (in_groups(font, at, c, false)) return true;
                break;
            case 13:
                if (in_groups(font, at, c, true)) return true;
                break;
            default:
                break;
        }
    }
    return false;
}

std::u32string decode(const std::string& s) {
    std::u32string out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const int extra = c < 0x80         ? 0
                          : (c >> 5) == 6  ? 1
                          : (c >> 4) == 14 ? 2
                          : (c >> 3) == 30 ? 3
                                           : -1;
        if (extra < 0) {
            ++i;
            continue;
        }
        char32_t cp = extra == 0 ? c : (c & (0x3F >> extra));
        bool ok = true;
        for (int k = 1; k <= extra; ++k) {
            if (i + k >= s.size() || (static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        }
        if (ok) out += cp;
        i += ok ? size_t(extra) + 1 : 1;
    }
    return out;
}

std::string encode(char32_t c) {
    std::string out;
    if (c < 0x80) {
        out += char(c);
    } else if (c < 0x800) {
        out += char(0xC0 | (c >> 6));
        out += char(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        out += char(0xE0 | (c >> 12));
        out += char(0x80 | ((c >> 6) & 0x3F));
        out += char(0x80 | (c & 0x3F));
    } else {
        out += char(0xF0 | (c >> 18));
        out += char(0x80 | ((c >> 12) & 0x3F));
        out += char(0x80 | ((c >> 6) & 0x3F));
        out += char(0x80 | (c & 0x3F));
    }
    return out;
}

std::string missing(Bytes font, const std::string& text) {
    std::string out;
    std::set<char32_t> seen;
    for (const char32_t c : decode(text)) {
        const bool needs_no_glyph = c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0x20 || c == 0xA0 ||
                                    (c >= 0x200B && c <= 0x200F) || c == 0xFEFF ||
                                    (c >= 0x2028 && c <= 0x202E) || (c >= 0xFE00 && c <= 0xFE0F);
        if (needs_no_glyph || !seen.insert(c).second) continue;
        if (!covers(font, c)) out += encode(c);
    }
    return out;
}

}  // namespace midgard::font_glyphs
