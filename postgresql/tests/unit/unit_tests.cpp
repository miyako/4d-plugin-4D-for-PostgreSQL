// Unit tests: conversion, Unicode and handle registry (no database needed).
#include <cmath>
#include <cstring>
#include <limits>
#include <string>

#include "../../src/core/convert.h"
#include "../../src/core/handle_registry.h"
#include "../../src/core/utf.h"
#include "../check.h"

using namespace pgsql;

namespace {
Cell text(const char* s, uint32_t type = 0) {
    Cell c;
    c.data = s;
    c.length = std::strlen(s);
    c.format = 0;
    c.typeOid = type;
    return c;
}
Cell binary(const std::string& bytes, uint32_t type) {
    static std::string keep[64];
    static int k = 0;
    std::string& slot = keep[k++ % 64];
    slot = bytes;
    Cell c;
    c.data = slot.data();
    c.length = slot.size();
    c.format = 1;
    c.typeOid = type;
    return c;
}
std::string be(uint64_t v, int n) {
    std::string s(static_cast<size_t>(n), '\0');
    for (int i = n - 1; i >= 0; --i) {
        s[static_cast<size_t>(i)] = static_cast<char>(v & 0xFF);
        v >>= 8;
    }
    return s;
}
}  // namespace

// ------------------------------------------------------------------ UTF

TEST(utf8_roundtrip_cjk_emoji_combining) {
    const std::string s = "日本語・漢字・ひらがな・カタカナ・한국어・中文・😀 e\xCC\x81";
    std::u16string u;
    CHECK(utf8ToUtf16(s, u));
    std::string back;
    CHECK(utf16ToUtf8(u.data(), u.size(), back));
    CHECK_EQ(back, s);
    // 😀 is a surrogate pair in UTF-16.
    CHECK(u.find(u'\xD83D') != std::u16string::npos);
}

TEST(utf8_empty) {
    std::u16string u = u"x";
    CHECK(utf8ToUtf16("", 0, u));
    CHECK(u.empty());
    CHECK(isValidUtf8("", 0));
}

TEST(utf8_rejects_malformed) {
    const char* bad[] = {"\xC0\xAF", "\xE0\x80\xAF", "\xED\xA0\x80", "\xF4\x90\x80\x80",
                         "\xF8\x88\x80\x80\x80", "\x80", "abc\xE3\x81", "\xFF"};
    for (const char* b : bad) {
        std::u16string u;
        CHECK(!isValidUtf8(b, std::strlen(b)));
        CHECK(!utf8ToUtf16(b, std::strlen(b), u));
        CHECK(u.empty());
    }
}

TEST(utf8_lossy_replaces) {
    const std::u16string u = utf8ToUtf16Lossy(std::string("a\xFF" "b"));
    CHECK(u == std::u16string(u"a�b"));
}

TEST(utf16_rejects_unpaired_surrogates) {
    const char16_t lone_hi[] = {u'a', 0xD800};
    const char16_t lone_lo[] = {0xDC00, u'a'};
    std::string out;
    CHECK(!utf16ToUtf8(lone_hi, 2, out));
    CHECK(!utf16ToUtf8(lone_lo, 2, out));
}

TEST(utf_exhaustive_bmp_and_supplementary_roundtrip) {
    for (uint32_t cp = 1; cp <= 0x10FFFF; cp += (cp < 0x3000 ? 1 : 97)) {
        if (cp >= 0xD800 && cp <= 0xDFFF) continue;
        std::u16string u;
        if (cp < 0x10000) {
            u.push_back(static_cast<char16_t>(cp));
        } else {
            u.push_back(static_cast<char16_t>(0xD800 + ((cp - 0x10000) >> 10)));
            u.push_back(static_cast<char16_t>(0xDC00 + ((cp - 0x10000) & 0x3FF)));
        }
        std::string s;
        CHECK(utf16ToUtf8(u.data(), u.size(), s));
        std::u16string back;
        CHECK(utf8ToUtf16(s, back));
        if (back != u) {
            CHECK(false);
            break;
        }
    }
}

// ------------------------------------------------------------------ numbers

TEST(int_parsing_strict) {
    int64_t v;
    CHECK_EQ(parseInt64("42", 2, v), kOK);
    CHECK_EQ(v, 42);
    CHECK_EQ(parseInt64("  -7 ", 5, v), kOK);
    CHECK_EQ(v, -7);
    CHECK_EQ(parseInt64("+3", 2, v), kOK);
    CHECK_EQ(parseInt64("", 0, v), kConversion);
    CHECK_EQ(parseInt64("-", 1, v), kConversion);
    CHECK_EQ(parseInt64("12x", 3, v), kConversion);
    CHECK_EQ(parseInt64("1.5", 3, v), kConversion);
    CHECK_EQ(parseInt64("1 2", 3, v), kConversion);
    CHECK_EQ(parseInt64("9223372036854775807", 19, v), kOK);
    CHECK_EQ(v, std::numeric_limits<int64_t>::max());
    CHECK_EQ(parseInt64("-9223372036854775808", 20, v), kOK);
    CHECK_EQ(v, std::numeric_limits<int64_t>::min());
    CHECK_EQ(parseInt64("9223372036854775808", 19, v), kOverflow);
    CHECK_EQ(parseInt64("-9223372036854775809", 20, v), kOverflow);
}

TEST(int_ranges_never_wrap) {
    int16_t i16;
    int32_t i32;
    CHECK_EQ(toInt16(text("32767"), i16), kOK);
    CHECK_EQ(i16, 32767);
    CHECK_EQ(toInt16(text("-32768"), i16), kOK);
    CHECK_EQ(toInt16(text("32768"), i16), kOverflow);
    CHECK_EQ(i16, 0);
    CHECK_EQ(toInt32(text("2147483647"), i32), kOK);
    CHECK_EQ(toInt32(text("2147483648"), i32), kOverflow);
    CHECK_EQ(i32, 0);
    CHECK_EQ(toInt32(text("-2147483648"), i32), kOK);
    CHECK_EQ(i32, std::numeric_limits<int32_t>::min());
}

TEST(int_binary) {
    int32_t v;
    CHECK_EQ(toInt32(binary(be(0xFFFE, 2), oid::kInt2), v), kOK);
    CHECK_EQ(v, -2);
    CHECK_EQ(toInt32(binary(be(123456, 4), oid::kInt4), v), kOK);
    CHECK_EQ(v, 123456);
    CHECK_EQ(toInt32(binary(be(1ULL << 40, 8), oid::kInt8), v), kOverflow);
    CHECK_EQ(toInt32(binary("abc", oid::kText), v), kConversion);
    CHECK_EQ(toInt32(binary(be(1, 3), oid::kInt4), v), kConversion);
}

TEST(real_parsing_locale_independent) {
    double d;
    CHECK_EQ(parseReal("3.25", 4, d), kOK);
    CHECK(d == 3.25);
    CHECK_EQ(parseReal("-1e3", 4, d), kOK);
    CHECK(d == -1000.0);
    CHECK_EQ(parseReal(".5", 2, d), kOK);
    CHECK(d == 0.5);
    CHECK_EQ(parseReal("3,25", 4, d), kConversion);  // no locale decimal comma
    CHECK_EQ(parseReal("1e", 2, d), kConversion);
    CHECK_EQ(parseReal("abc", 3, d), kConversion);
    CHECK_EQ(parseReal("1e400", 5, d), kOverflow);
    CHECK_EQ(parseReal("1e-400", 6, d), kOverflow);
    CHECK_EQ(parseReal("0e-400", 6, d), kOK);
    CHECK_EQ(parseReal("NaN", 3, d), kOK);
    CHECK(std::isnan(d));
    CHECK_EQ(parseReal("Infinity", 8, d), kOK);
    CHECK(std::isinf(d) && d > 0);
    CHECK_EQ(parseReal("-Infinity", 9, d), kOK);
    CHECK(std::isinf(d) && d < 0);
    CHECK_EQ(parseReal("12345678901234567890.5", 22, d), kOK);
}

TEST(real_binary) {
    double d;
    uint64_t bits;
    const double pi = 3.141592653589793;
    std::memcpy(&bits, &pi, 8);
    CHECK_EQ(toReal(binary(be(bits, 8), oid::kFloat8), d), kOK);
    CHECK(d == pi);
    float f = 1.5f;
    uint32_t fb;
    std::memcpy(&fb, &f, 4);
    CHECK_EQ(toReal(binary(be(fb, 4), oid::kFloat4), d), kOK);
    CHECK(d == 1.5);
    CHECK_EQ(toReal(binary(be(7, 4), oid::kInt4), d), kOK);
    CHECK(d == 7.0);
    CHECK_EQ(toReal(binary("xx", oid::kNumeric), d), kConversion);
}

TEST(boolean_values) {
    bool b;
    CHECK_EQ(toBoolean(text("t"), b), kOK);
    CHECK(b);
    CHECK_EQ(toBoolean(text("f"), b), kOK);
    CHECK(!b);
    CHECK_EQ(toBoolean(text("TRUE"), b), kOK);
    CHECK(b);
    CHECK_EQ(toBoolean(text("maybe"), b), kConversion);
    CHECK_EQ(toBoolean(binary(std::string(1, '\1'), oid::kBool), b), kOK);
    CHECK(b);
    CHECK_EQ(toBoolean(binary(std::string(1, '\0'), oid::kBool), b), kOK);
    CHECK(!b);
}

TEST(oid_values_are_bit_exact) {
    uint32_t o;
    CHECK_EQ(toOid(text("4294967295"), o), kOK);
    CHECK_EQ(oidToLongint(o), -1);
    CHECK_EQ(longintToOid(-1), 4294967295u);
    CHECK_EQ(toOid(text("4294967296"), o), kOverflow);
    CHECK_EQ(toOid(text("-1"), o), kOverflow);
    CHECK_EQ(toOid(binary(be(3000000000u, 4), oid::kOid), o), kOK);
    CHECK_EQ(o, 3000000000u);
    CHECK_EQ(longintToOid(oidToLongint(3000000000u)), 3000000000u);
}

// ------------------------------------------------------------------ dates

TEST(dates_text) {
    Date4D d;
    CHECK_EQ(toDate(text("2024-02-29"), d), kOK);
    CHECK(d.year == 2024 && d.month == 2 && d.day == 29);
    CHECK_EQ(toDate(text("2023-02-29"), d), kConversion);
    CHECK(d.year == 0 && d.month == 0 && d.day == 0);
    CHECK_EQ(toDate(text("2024-12-31 23:59:59.999+09"), d), kOK);
    CHECK(d.year == 2024 && d.month == 12 && d.day == 31);
    CHECK_EQ(toDate(text("2024-01-02T03:04:05"), d), kOK);
    CHECK_EQ(toDate(text("0044-03-15 BC"), d), kOverflow);
    CHECK_EQ(toDate(text("infinity"), d), kOverflow);
    CHECK_EQ(toDate(text("-infinity"), d), kOverflow);
    CHECK_EQ(toDate(text("12/31/2024"), d), kConversion);  // non-ISO DateStyle
    CHECK_EQ(toDate(text("10000-01-01"), d), kOverflow);
    CHECK_EQ(toDate(text("0001-01-01"), d), kOK);
}

TEST(dates_binary) {
    Date4D d;
    CHECK_EQ(toDate(binary(be(0, 4), oid::kDate), d), kOK);  // 2000-01-01
    CHECK(d.year == 2000 && d.month == 1 && d.day == 1);
    CHECK_EQ(toDate(binary(be(static_cast<uint32_t>(-1), 4), oid::kDate), d), kOK);
    CHECK(d.year == 1999 && d.month == 12 && d.day == 31);
    CHECK_EQ(toDate(binary(be(0x7FFFFFFF, 4), oid::kDate), d), kOverflow);  // infinity
    const int64_t us = (366LL * 86400 + 3600) * 1000000;  // 2001-01-01 01:00
    CHECK_EQ(toDate(binary(be(static_cast<uint64_t>(us), 8), oid::kTimestamp), d), kOK);
    CHECK(d.year == 2001 && d.month == 1 && d.day == 1);
    const int64_t neg = -1;  // 1999-12-31 23:59:59.999999
    CHECK_EQ(toDate(binary(be(static_cast<uint64_t>(neg), 8), oid::kTimestamptz), d), kOK);
    CHECK(d.year == 1999 && d.month == 12 && d.day == 31);
}

TEST(times) {
    Time4D t;
    CHECK_EQ(toTime(text("13:45:07"), t), kOK);
    CHECK(t.hour == 13 && t.minute == 45 && t.second == 7);
    CHECK_EQ(toTime(text("13:45:07.999999"), t), kOK);  // truncated, not rounded
    CHECK(t.second == 7);
    CHECK_EQ(toTime(text("08:00:00+09"), t), kOK);
    CHECK(t.hour == 8);
    CHECK_EQ(toTime(text("2024-01-02 03:04:05.5-05"), t), kOK);
    CHECK(t.hour == 3 && t.minute == 4 && t.second == 5);
    CHECK_EQ(toTime(text("24:00:00"), t), kOK);
    CHECK_EQ(toTime(text("24:00:01"), t), kConversion);
    CHECK_EQ(toTime(text("1 day 02:00:00"), t), kConversion);  // interval
    CHECK_EQ(toTime(text("2024-01-02"), t), kConversion);
    CHECK_EQ(toTime(text("12:3"), t), kConversion);
    const uint64_t us = (1ULL * 3600 + 2 * 60 + 3) * 1000000 + 999999;
    CHECK_EQ(toTime(binary(be(us, 8), oid::kTime), t), kOK);
    CHECK(t.hour == 1 && t.minute == 2 && t.second == 3);
    CHECK_EQ(toTime(binary(be(us, 8) + be(0, 4), oid::kTimetz), t), kOK);
    CHECK(t.hour == 1);
}

TEST(text_values) {
    std::string s;
    CHECK_EQ(toText(text("héllo"), s), kOK);
    CHECK_EQ(s, std::string("héllo"));
    CHECK_EQ(toText(text("\xFF"), s), kUnicode);
    CHECK(s.empty());
    CHECK_EQ(toText(binary("abc", oid::kText), s), kOK);
    CHECK_EQ(toText(binary("\x01\x02", oid::kInt2), s), kConversion);
}

// ------------------------------------------------------------------ registry

TEST(registry_ids_are_positive_and_not_reused) {
    HandleRegistry<int> r;
    const int32_t a = r.add(std::make_shared<int>(1));
    const int32_t b = r.add(std::make_shared<int>(2));
    CHECK(a == 1 && b == 2);
    CHECK(r.remove(a) != nullptr);
    CHECK(r.get(a) == nullptr);  // stale
    const int32_t c = r.add(std::make_shared<int>(3));
    CHECK(c == 3);  // not immediately recycled
    CHECK(r.get(0) == nullptr);
    CHECK(r.get(-5) == nullptr);
    CHECK(r.remove(a) == nullptr);  // double close is harmless
}

TEST(registry_wraps_and_skips_live_ids) {
    HandleRegistry<int> r(std::numeric_limits<int32_t>::max() - 1);
    const int32_t a = r.add(std::make_shared<int>(1));
    const int32_t b = r.add(std::make_shared<int>(2));
    CHECK_EQ(a, std::numeric_limits<int32_t>::max() - 1);
    CHECK_EQ(b, std::numeric_limits<int32_t>::max());
    const int32_t c = r.add(std::make_shared<int>(3));
    CHECK_EQ(c, 1);  // wrapped past INT32_MAX, never 0 or negative
    CHECK_EQ(r.add(std::make_shared<int>(4)), 2);
}

TEST(registry_remove_if) {
    HandleRegistry<int> r;
    for (int i = 0; i < 10; ++i) r.add(std::make_shared<int>(i));
    auto gone = r.removeIf([](const int& v) { return v % 2 == 0; });
    CHECK_EQ(gone.size(), static_cast<size_t>(5));
    CHECK_EQ(r.size(), static_cast<size_t>(5));
    CHECK_EQ(r.clear().size(), static_cast<size_t>(5));
}

TEST(error_code_names) {
    CHECK_EQ(std::string(errorCodeName(kOK)), std::string("PGSQL_OK"));
    CHECK_EQ(std::string(errorCodeName(kNullValue)), std::string("PGSQL_ERR_NULL_VALUE"));
}

int main(int argc, char** argv) { return check::runAll(argc > 1 ? argv[1] : nullptr); }
