// Strict UTF-8 / UTF-16 conversion used at the 4D boundary.
//
// 4D passes and receives text as UTF-16 (PA_Unichar). libpq is configured
// for UTF-8. Data conversions are strict: malformed input is reported, never
// silently replaced. Only diagnostic text (error messages) uses the lossy
// variant, which substitutes U+FFFD.
#pragma once

#include <cstddef>
#include <string>

namespace pgsql {

// True if [data, data+len) is well-formed UTF-8 (no overlongs, no surrogates,
// nothing above U+10FFFF).
bool isValidUtf8(const char* data, size_t len);

// Strict conversions. Return false on malformed input; `out` is then cleared.
bool utf8ToUtf16(const char* data, size_t len, std::u16string& out);
bool utf16ToUtf8(const char16_t* data, size_t len, std::string& out);

// Lossy conversion for diagnostics only: each maximal ill-formed subsequence
// becomes U+FFFD.
std::u16string utf8ToUtf16Lossy(const char* data, size_t len);

inline bool utf8ToUtf16(const std::string& s, std::u16string& out) {
    return utf8ToUtf16(s.data(), s.size(), out);
}
inline std::u16string utf8ToUtf16Lossy(const std::string& s) {
    return utf8ToUtf16Lossy(s.data(), s.size());
}

}  // namespace pgsql
