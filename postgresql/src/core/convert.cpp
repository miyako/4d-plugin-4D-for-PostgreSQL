#include "convert.h"

#include <cmath>
#include <cstring>
#include <limits>
#include <locale>
#include <sstream>

#include "utf.h"

namespace pgsql {

namespace {

bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

void trim(const char*& s, size_t& len) {
    while (len > 0 && isSpace(*s)) {
        ++s;
        --len;
    }
    while (len > 0 && isSpace(s[len - 1])) --len;
}

bool equalsNoCase(const char* s, size_t len, const char* lit) {
    const size_t n = std::strlen(lit);
    if (n != len) return false;
    for (size_t i = 0; i < n; ++i) {
        char a = s[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (a != lit[i]) return false;
    }
    return true;
}

uint64_t readBE(const char* p, size_t n) {
    uint64_t v = 0;
    for (size_t i = 0; i < n; ++i) v = (v << 8) | static_cast<unsigned char>(p[i]);
    return v;
}

int64_t floorDiv(int64_t a, int64_t b) {
    int64_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) --q;
    return q;
}

constexpr int64_t kPgEpochDaysFrom1970 = 10957;  // 2000-01-01
constexpr int64_t kMicrosPerDay = 86400LL * 1000000LL;
constexpr int64_t k4DMinYear = 1;
constexpr int64_t k4DMaxYear = 9999;

ErrorCode dateFromDays(int64_t daysSince2000, Date4D& out) {
    int64_t y, m, d;
    civilFromDays(daysSince2000 + kPgEpochDaysFrom1970, y, m, d);
    if (y < k4DMinYear || y > k4DMaxYear) return kOverflow;
    out.year = static_cast<int16_t>(y);
    out.month = static_cast<int16_t>(m);
    out.day = static_cast<int16_t>(d);
    return kOK;
}

void timeFromMicros(int64_t micros, Time4D& out) {
    // Whole seconds; fractional seconds are truncated (legacy getter has none).
    int64_t secs = micros / 1000000;
    out.hour = static_cast<int32_t>(secs / 3600);
    out.minute = static_cast<int32_t>((secs / 60) % 60);
    out.second = static_cast<int32_t>(secs % 60);
}

bool isTextLike(uint32_t t) {
    switch (t) {
        case oid::kText: case oid::kVarchar: case oid::kBpchar: case oid::kName:
        case oid::kChar: case oid::kJson: case oid::kXml: case oid::kUnknown:
            return true;
        default:
            return false;
    }
}

// Binary integer decoding for int2/int4/int8/oid.
ErrorCode binaryInteger(const Cell& c, int64_t& out) {
    switch (c.typeOid) {
        case oid::kInt2:
            if (c.length != 2) return kConversion;
            out = static_cast<int16_t>(readBE(c.data, 2));
            return kOK;
        case oid::kInt4:
            if (c.length != 4) return kConversion;
            out = static_cast<int32_t>(readBE(c.data, 4));
            return kOK;
        case oid::kInt8:
            if (c.length != 8) return kConversion;
            out = static_cast<int64_t>(readBE(c.data, 8));
            return kOK;
        case oid::kOid:
            if (c.length != 4) return kConversion;
            out = static_cast<int64_t>(readBE(c.data, 4));
            return kOK;
        default:
            return kConversion;
    }
}

}  // namespace

// ---------------------------------------------------------------- calendar

bool isValidCalendarDate(int64_t y, int64_t m, int64_t d) {
    if (m < 1 || m > 12 || d < 1) return false;
    static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int64_t dim = kDays[m - 1];
    const bool leap = (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
    if (m == 2 && leap) dim = 29;
    return d <= dim;
}

// Howard Hinnant's civil_from_days.
void civilFromDays(int64_t z, int64_t& y, int64_t& m, int64_t& d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = yoe + era * 400;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) ++y;
}

// ---------------------------------------------------------------- parsers

ErrorCode parseInt64(const char* s, size_t len, int64_t& out) {
    out = 0;
    trim(s, len);
    if (len == 0) return kConversion;
    size_t i = 0;
    bool neg = false;
    if (s[0] == '+' || s[0] == '-') {
        neg = (s[0] == '-');
        i = 1;
    }
    if (i >= len) return kConversion;
    // Accumulate as a negative number so INT64_MIN is representable.
    int64_t acc = 0;
    bool overflow = false;
    for (; i < len; ++i) {
        if (!isDigit(s[i])) return kConversion;
        const int digit = s[i] - '0';
        if (!overflow) {
            if (acc < (std::numeric_limits<int64_t>::min() + digit) / 10) overflow = true;
            else acc = acc * 10 - digit;
        }
    }
    if (overflow) return kOverflow;
    if (!neg) {
        if (acc == std::numeric_limits<int64_t>::min()) return kOverflow;
        acc = -acc;
    }
    out = acc;
    return kOK;
}

ErrorCode parseUInt32(const char* s, size_t len, uint32_t& out) {
    out = 0;
    int64_t v;
    const ErrorCode e = parseInt64(s, len, v);
    if (e != kOK) return e;
    if (v < 0 || v > static_cast<int64_t>(std::numeric_limits<uint32_t>::max())) return kOverflow;
    out = static_cast<uint32_t>(v);
    return kOK;
}

ErrorCode parseReal(const char* s, size_t len, double& out) {
    out = 0.0;
    trim(s, len);
    if (len == 0) return kConversion;
    // PostgreSQL's special spellings (float4/float8/numeric output).
    if (equalsNoCase(s, len, "nan")) {
        out = std::numeric_limits<double>::quiet_NaN();
        return kOK;
    }
    if (equalsNoCase(s, len, "infinity") || equalsNoCase(s, len, "+infinity") ||
        equalsNoCase(s, len, "inf") || equalsNoCase(s, len, "+inf")) {
        out = std::numeric_limits<double>::infinity();
        return kOK;
    }
    if (equalsNoCase(s, len, "-infinity") || equalsNoCase(s, len, "-inf")) {
        out = -std::numeric_limits<double>::infinity();
        return kOK;
    }
    // Validate the grammar ourselves: [+-] (d+[.d*] | .d+) ([eE][+-]d+)?
    size_t i = 0;
    if (s[i] == '+' || s[i] == '-') ++i;
    size_t intDigits = 0, fracDigits = 0;
    while (i < len && isDigit(s[i])) { ++i; ++intDigits; }
    if (i < len && s[i] == '.') {
        ++i;
        while (i < len && isDigit(s[i])) { ++i; ++fracDigits; }
    }
    if (intDigits + fracDigits == 0) return kConversion;
    if (i < len && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < len && (s[i] == '+' || s[i] == '-')) ++i;
        size_t expDigits = 0;
        while (i < len && isDigit(s[i])) { ++i; ++expDigits; }
        if (expDigits == 0) return kConversion;
    }
    if (i != len) return kConversion;
    // Locale-independent conversion (never the process locale).
    std::istringstream in(std::string(s, len));
    in.imbue(std::locale::classic());
    double v = 0.0;
    in >> v;
    if (in.fail() || !std::isfinite(v)) return kOverflow;  // grammar was valid: range error
    if (v == 0.0) {
        // Underflow: a non-zero mantissa that rounded to zero.
        for (size_t k = 0; k < len && s[k] != 'e' && s[k] != 'E'; ++k) {
            if (s[k] >= '1' && s[k] <= '9') return kOverflow;
        }
    }
    out = v;
    return kOK;
}

ErrorCode parseBoolean(const char* s, size_t len, bool& out) {
    out = false;
    trim(s, len);
    static const char* const kTrue[] = {"t", "true", "y", "yes", "on", "1"};
    static const char* const kFalse[] = {"f", "false", "n", "no", "off", "0"};
    for (const char* t : kTrue) {
        if (equalsNoCase(s, len, t)) {
            out = true;
            return kOK;
        }
    }
    for (const char* f : kFalse) {
        if (equalsNoCase(s, len, f)) return kOK;
    }
    return kConversion;
}

// ISO date at the start of a date/timestamp/timestamptz text value:
// YYYY-MM-DD, optionally followed by ' ' or 'T' and a time part.
// A trailing " BC" (any era before year 1) cannot be represented in 4D.
ErrorCode parseIsoDate(const char* s, size_t len, Date4D& out) {
    out = Date4D{};
    trim(s, len);
    if (equalsNoCase(s, len, "infinity") || equalsNoCase(s, len, "-infinity")) return kOverflow;
    size_t i = 0;
    int64_t y = 0, m = 0, d = 0;
    size_t n = 0;
    while (i < len && isDigit(s[i]) && n < 7) { y = y * 10 + (s[i] - '0'); ++i; ++n; }
    if (n < 4 || i >= len || s[i] != '-') return kConversion;
    ++i;
    n = 0;
    while (i < len && isDigit(s[i]) && n < 2) { m = m * 10 + (s[i] - '0'); ++i; ++n; }
    if (n != 2 || i >= len || s[i] != '-') return kConversion;
    ++i;
    n = 0;
    while (i < len && isDigit(s[i]) && n < 2) { d = d * 10 + (s[i] - '0'); ++i; ++n; }
    if (n != 2) return kConversion;
    if (i < len && s[i] != ' ' && s[i] != 'T') return kConversion;
    if (len >= 3 && (equalsNoCase(s + len - 3, 3, " bc"))) return kOverflow;
    if (!isValidCalendarDate(y, m, d)) return kConversion;
    if (y < k4DMinYear || y > k4DMaxYear) return kOverflow;
    out.year = static_cast<int16_t>(y);
    out.month = static_cast<int16_t>(m);
    out.day = static_cast<int16_t>(d);
    return kOK;
}

// time / timetz / timestamp / timestamptz text: optional leading ISO date,
// then H[H]:MM[:SS[.fraction]] and an optional zone or era suffix.
ErrorCode parseTimeOfDay(const char* s, size_t len, Time4D& out) {
    out = Time4D{};
    trim(s, len);
    if (equalsNoCase(s, len, "infinity") || equalsNoCase(s, len, "-infinity")) return kOverflow;
    size_t i = 0;
    // Skip a leading date if present.
    {
        size_t k = 0;
        while (k < len && isDigit(s[k])) ++k;
        if (k >= 4 && k < len && s[k] == '-') {
            const char* sp = static_cast<const char*>(std::memchr(s, ' ', len));
            const char* tp = static_cast<const char*>(std::memchr(s, 'T', len));
            const char* sep = sp && tp ? (sp < tp ? sp : tp) : (sp ? sp : tp);
            if (!sep) return kConversion;  // a date without a time
            i = static_cast<size_t>(sep - s) + 1;
        }
    }
    int64_t h = 0, mi = 0, se = 0;
    size_t n = 0;
    while (i < len && isDigit(s[i]) && n < 2) { h = h * 10 + (s[i] - '0'); ++i; ++n; }
    if (n == 0 || i >= len || s[i] != ':') return kConversion;
    ++i;
    n = 0;
    while (i < len && isDigit(s[i]) && n < 2) { mi = mi * 10 + (s[i] - '0'); ++i; ++n; }
    if (n != 2) return kConversion;
    if (i < len && s[i] == ':') {
        ++i;
        n = 0;
        while (i < len && isDigit(s[i]) && n < 2) { se = se * 10 + (s[i] - '0'); ++i; ++n; }
        if (n != 2) return kConversion;
        if (i < len && s[i] == '.') {
            ++i;
            if (i >= len || !isDigit(s[i])) return kConversion;
            while (i < len && isDigit(s[i])) ++i;  // truncated, not rounded
        }
    }
    if (i < len) {
        const char c = s[i];
        if (c != '+' && c != '-' && c != ' ' && c != 'Z' && c != 'z') return kConversion;
    }
    if (h > 24 || mi > 59 || se > 60 || (h == 24 && (mi != 0 || se != 0))) return kConversion;
    out.hour = static_cast<int32_t>(h);
    out.minute = static_cast<int32_t>(mi);
    out.second = static_cast<int32_t>(se);
    return kOK;
}

// ---------------------------------------------------------------- cells

ErrorCode toInt64(const Cell& c, int64_t& out) {
    out = 0;
    if (c.format == 0) return parseInt64(c.data, c.length, out);
    return binaryInteger(c, out);
}

ErrorCode toInt16(const Cell& c, int16_t& out) {
    out = 0;
    int64_t v;
    const ErrorCode e = toInt64(c, v);
    if (e != kOK) return e;
    if (v < std::numeric_limits<int16_t>::min() || v > std::numeric_limits<int16_t>::max())
        return kOverflow;
    out = static_cast<int16_t>(v);
    return kOK;
}

ErrorCode toInt32(const Cell& c, int32_t& out) {
    out = 0;
    int64_t v;
    const ErrorCode e = toInt64(c, v);
    if (e != kOK) return e;
    if (v < std::numeric_limits<int32_t>::min() || v > std::numeric_limits<int32_t>::max())
        return kOverflow;
    out = static_cast<int32_t>(v);
    return kOK;
}

ErrorCode toReal(const Cell& c, double& out) {
    out = 0.0;
    if (c.format == 0) return parseReal(c.data, c.length, out);
    if (c.typeOid == oid::kFloat8) {
        if (c.length != 8) return kConversion;
        const uint64_t bits = readBE(c.data, 8);
        static_assert(sizeof(double) == 8, "IEEE double expected");
        std::memcpy(&out, &bits, 8);
        return kOK;
    }
    if (c.typeOid == oid::kFloat4) {
        if (c.length != 4) return kConversion;
        const uint32_t bits = static_cast<uint32_t>(readBE(c.data, 4));
        float f;
        static_assert(sizeof(float) == 4, "IEEE float expected");
        std::memcpy(&f, &bits, 4);
        out = f;
        return kOK;
    }
    int64_t v;
    const ErrorCode e = binaryInteger(c, v);
    if (e != kOK) return e;
    out = static_cast<double>(v);
    return kOK;
}

ErrorCode toBoolean(const Cell& c, bool& out) {
    out = false;
    if (c.format == 0) return parseBoolean(c.data, c.length, out);
    if (c.typeOid != oid::kBool || c.length != 1) return kConversion;
    out = c.data[0] != 0;
    return kOK;
}

ErrorCode toDate(const Cell& c, Date4D& out) {
    out = Date4D{};
    if (c.format == 0) return parseIsoDate(c.data, c.length, out);
    if (c.typeOid == oid::kDate) {
        if (c.length != 4) return kConversion;
        const int32_t days = static_cast<int32_t>(readBE(c.data, 4));
        if (days == std::numeric_limits<int32_t>::max() || days == std::numeric_limits<int32_t>::min())
            return kOverflow;  // +/-infinity
        return dateFromDays(days, out);
    }
    if (c.typeOid == oid::kTimestamp || c.typeOid == oid::kTimestamptz) {
        // Binary timestamptz is UTC; binary timestamp is as stored.
        if (c.length != 8) return kConversion;
        const int64_t us = static_cast<int64_t>(readBE(c.data, 8));
        if (us == std::numeric_limits<int64_t>::max() || us == std::numeric_limits<int64_t>::min())
            return kOverflow;
        return dateFromDays(floorDiv(us, kMicrosPerDay), out);
    }
    return kConversion;
}

ErrorCode toTime(const Cell& c, Time4D& out) {
    out = Time4D{};
    if (c.format == 0) return parseTimeOfDay(c.data, c.length, out);
    int64_t us;
    if (c.typeOid == oid::kTime) {
        if (c.length != 8) return kConversion;
        us = static_cast<int64_t>(readBE(c.data, 8));
    } else if (c.typeOid == oid::kTimetz) {
        if (c.length != 12) return kConversion;
        us = static_cast<int64_t>(readBE(c.data, 8));  // local time of day; zone ignored
    } else if (c.typeOid == oid::kTimestamp || c.typeOid == oid::kTimestamptz) {
        if (c.length != 8) return kConversion;
        us = static_cast<int64_t>(readBE(c.data, 8));
        if (us == std::numeric_limits<int64_t>::max() || us == std::numeric_limits<int64_t>::min())
            return kOverflow;
        us -= floorDiv(us, kMicrosPerDay) * kMicrosPerDay;
    } else {
        return kConversion;
    }
    if (us < 0 || us > kMicrosPerDay) return kConversion;
    timeFromMicros(us, out);
    return kOK;
}

ErrorCode toText(const Cell& c, std::string& out) {
    out.clear();
    if (c.format != 0 && !isTextLike(c.typeOid)) return kConversion;
    if (!isValidUtf8(c.data, c.length)) return kUnicode;
    out.assign(c.data, c.length);
    return kOK;
}

ErrorCode toOid(const Cell& c, uint32_t& out) {
    out = 0;
    if (c.format == 0) return parseUInt32(c.data, c.length, out);
    int64_t v;
    const ErrorCode e = binaryInteger(c, v);
    if (e != kOK) return e;
    if (v < 0 || v > static_cast<int64_t>(std::numeric_limits<uint32_t>::max())) return kOverflow;
    out = static_cast<uint32_t>(v);
    return kOK;
}

const char* errorCodeName(int32_t code) {
    switch (code) {
        case kOK: return "PGSQL_OK";
        case kInvalidConnection: return "PGSQL_ERR_INVALID_CONNECTION";
        case kInvalidResult: return "PGSQL_ERR_INVALID_RESULT";
        case kInvalidRow: return "PGSQL_ERR_INVALID_ROW";
        case kInvalidField: return "PGSQL_ERR_INVALID_FIELD";
        case kInvalidArgument: return "PGSQL_ERR_INVALID_ARGUMENT";
        case kConnectionFailure: return "PGSQL_ERR_CONNECTION";
        case kQueryFailure: return "PGSQL_ERR_QUERY";
        case kConversion: return "PGSQL_ERR_CONVERSION";
        case kNullValue: return "PGSQL_ERR_NULL_VALUE";
        case kOverflow: return "PGSQL_ERR_OVERFLOW";
        case kUnicode: return "PGSQL_ERR_UNICODE";
        case kBytea: return "PGSQL_ERR_BYTEA";
        case kLargeObject: return "PGSQL_ERR_LARGE_OBJECT";
        case kFileIO: return "PGSQL_ERR_FILE_IO";
        case kUnsupported: return "PGSQL_ERR_UNSUPPORTED";
        case kInternal: return "PGSQL_ERR_INTERNAL";
        case kOutOfMemory: return "PGSQL_ERR_OUT_OF_MEMORY";
        default: return "PGSQL_ERR_UNKNOWN";
    }
}

}  // namespace pgsql
