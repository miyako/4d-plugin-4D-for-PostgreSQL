#include "utf.h"

#include <cstdint>

namespace pgsql {

namespace {

// Decodes one code point starting at data[i]. On success returns the number
// of bytes consumed (1..4) and stores the code point. On failure returns the
// length of the maximal ill-formed subsequence (>= 1) and stores 0xFFFFFFFF.
size_t decodeOne(const unsigned char* s, size_t len, size_t i, uint32_t& cp) {
    const unsigned char b0 = s[i];
    cp = 0xFFFFFFFFu;
    if (b0 < 0x80) {
        cp = b0;
        return 1;
    }
    size_t need;
    uint32_t value;
    unsigned char lo = 0x80, hi = 0xBF;  // allowed range of the second byte
    if (b0 >= 0xC2 && b0 <= 0xDF) {
        need = 1;
        value = b0 & 0x1F;
    } else if (b0 >= 0xE0 && b0 <= 0xEF) {
        need = 2;
        value = b0 & 0x0F;
        if (b0 == 0xE0) lo = 0xA0;       // no overlongs
        else if (b0 == 0xED) hi = 0x9F;  // no surrogates
    } else if (b0 >= 0xF0 && b0 <= 0xF4) {
        need = 3;
        value = b0 & 0x07;
        if (b0 == 0xF0) lo = 0x90;       // no overlongs
        else if (b0 == 0xF4) hi = 0x8F;  // <= U+10FFFF
    } else {
        return 1;
    }
    size_t consumed = 1;
    for (size_t k = 0; k < need; ++k) {
        if (i + consumed >= len) return consumed;
        const unsigned char b = s[i + consumed];
        const unsigned char l = (k == 0) ? lo : 0x80;
        const unsigned char h = (k == 0) ? hi : 0xBF;
        if (b < l || b > h) return consumed;
        value = (value << 6) | (b & 0x3F);
        ++consumed;
    }
    cp = value;
    return consumed;
}

void appendUtf16(std::u16string& out, uint32_t cp) {
    if (cp < 0x10000) {
        out.push_back(static_cast<char16_t>(cp));
    } else {
        cp -= 0x10000;
        out.push_back(static_cast<char16_t>(0xD800 + (cp >> 10)));
        out.push_back(static_cast<char16_t>(0xDC00 + (cp & 0x3FF)));
    }
}

}  // namespace

bool isValidUtf8(const char* data, size_t len) {
    const auto* s = reinterpret_cast<const unsigned char*>(data);
    size_t i = 0;
    while (i < len) {
        if (s[i] < 0x80) {
            ++i;
            continue;
        }
        uint32_t cp;
        const size_t n = decodeOne(s, len, i, cp);
        if (cp == 0xFFFFFFFFu) return false;
        i += n;
    }
    return true;
}

bool utf8ToUtf16(const char* data, size_t len, std::u16string& out) {
    out.clear();
    out.reserve(len);
    const auto* s = reinterpret_cast<const unsigned char*>(data);
    size_t i = 0;
    while (i < len) {
        uint32_t cp;
        const size_t n = decodeOne(s, len, i, cp);
        if (cp == 0xFFFFFFFFu) {
            out.clear();
            return false;
        }
        appendUtf16(out, cp);
        i += n;
    }
    return true;
}

std::u16string utf8ToUtf16Lossy(const char* data, size_t len) {
    std::u16string out;
    out.reserve(len);
    const auto* s = reinterpret_cast<const unsigned char*>(data);
    size_t i = 0;
    while (i < len) {
        uint32_t cp;
        const size_t n = decodeOne(s, len, i, cp);
        appendUtf16(out, cp == 0xFFFFFFFFu ? 0xFFFDu : cp);
        i += n;
    }
    return out;
}

bool utf16ToUtf8(const char16_t* data, size_t len, std::string& out) {
    out.clear();
    out.reserve(len);
    for (size_t i = 0; i < len; ++i) {
        uint32_t cp = data[i];
        if (cp >= 0xD800 && cp <= 0xDBFF) {
            if (i + 1 >= len) {
                out.clear();
                return false;
            }
            const uint32_t lo = data[i + 1];
            if (lo < 0xDC00 || lo > 0xDFFF) {
                out.clear();
                return false;
            }
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            ++i;
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            out.clear();
            return false;
        }
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return true;
}

}  // namespace pgsql
