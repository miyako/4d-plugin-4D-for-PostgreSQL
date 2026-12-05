// Central value conversion layer (no libpq, no 4D dependency).
//
// Every typed getter and PGSQL_GetValues use these functions, so the rules
// are defined once. A "cell" is the raw bytes libpq returns for a value plus
// its wire format (0 = text, 1 = binary) and the column type OID.
//
// Policy summary (full table in COMPATIBILITY.md):
//  * Text format is parsed locale-independently and strictly: leading and
//    trailing ASCII spaces are accepted (bpchar padding), anything else that
//    is not part of the number/date/time is a conversion error.
//  * Out-of-range values are reported as kOverflow, never wrapped/truncated.
//  * Binary format is decoded only for the documented set of type OIDs;
//    other binary values are kConversion (never passed through UTF-8 logic).
//  * SQL NULL is handled by callers (they test isNull before converting).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "error_codes.h"

namespace pgsql {

namespace oid {
constexpr uint32_t kBool = 16, kBytea = 17, kChar = 18, kName = 19, kInt8 = 20, kInt2 = 21,
                   kInt4 = 23, kText = 25, kOid = 26, kJson = 114, kXml = 142,
                   kFloat4 = 700, kFloat8 = 701, kUnknown = 705, kBpchar = 1042,
                   kVarchar = 1043, kDate = 1082, kTime = 1083, kTimestamp = 1114,
                   kTimestamptz = 1184, kTimetz = 1266, kNumeric = 1700;
}

struct Cell {
    const char* data = nullptr;  // libpq-owned; valid while the PGresult lives
    size_t length = 0;           // PQgetlength (bytes)
    int format = 0;              // PQfformat: 0 text, 1 binary
    uint32_t typeOid = 0;        // PQftype
};

struct Date4D {
    int16_t day = 0, month = 0, year = 0;  // 0/0/0 is the 4D empty date
};

struct Time4D {
    int32_t hour = 0, minute = 0, second = 0;
};

ErrorCode toInt64(const Cell& c, int64_t& out);
ErrorCode toInt16(const Cell& c, int16_t& out);  // 4D Integer range
ErrorCode toInt32(const Cell& c, int32_t& out);  // 4D Longint range
ErrorCode toReal(const Cell& c, double& out);
ErrorCode toBoolean(const Cell& c, bool& out);
ErrorCode toDate(const Cell& c, Date4D& out);
ErrorCode toTime(const Cell& c, Time4D& out);
// Text/String: text format must be valid UTF-8; binary format only for
// text-like types. Output stays UTF-8 (the 4D adapter converts to UTF-16).
ErrorCode toText(const Cell& c, std::string& out);
// Large Object OID. PostgreSQL OIDs are unsigned 32-bit; the 4D Longint is
// signed, so the value is returned as its two's-complement bit pattern.
ErrorCode toOid(const Cell& c, uint32_t& out);

// Parsing primitives, exposed for unit tests and other modules.
ErrorCode parseInt64(const char* s, size_t len, int64_t& out);
ErrorCode parseUInt32(const char* s, size_t len, uint32_t& out);
ErrorCode parseReal(const char* s, size_t len, double& out);
ErrorCode parseBoolean(const char* s, size_t len, bool& out);
ErrorCode parseIsoDate(const char* s, size_t len, Date4D& out);
ErrorCode parseTimeOfDay(const char* s, size_t len, Time4D& out);

// Signed 32-bit Longint <-> unsigned OID, bit-exact and reversible.
inline int32_t oidToLongint(uint32_t v) { return static_cast<int32_t>(v); }
inline uint32_t longintToOid(int32_t v) { return static_cast<uint32_t>(v); }

// Calendar helpers (proleptic Gregorian).
bool isValidCalendarDate(int64_t year, int64_t month, int64_t day);
void civilFromDays(int64_t daysSince1970, int64_t& y, int64_t& m, int64_t& d);

}  // namespace pgsql
