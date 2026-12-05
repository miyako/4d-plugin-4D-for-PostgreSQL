// Integration tests of the compatibility facade against a real PostgreSQL.
//
// Set PGSQL_TEST_CONNINFO to a libpq conninfo string (it is passed as the
// legacy `database` argument, which accepts a conninfo string just like
// PQsetdbLogin). Without it, the test exits 77 (skipped).
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "../../src/pgsql/engine.h"
#include "../check.h"

using namespace pgsql;

namespace {

const char* conninfo() { return std::getenv("PGSQL_TEST_CONNINFO"); }

ConnectParams params() {
    ConnectParams p;
    p.host = " ";
    p.port = " ";
    p.options = " ";  // the 2006 guide's example passes a single space
    p.tty = " ";
    p.database = conninfo();
    p.user = "";
    p.password = "";
    return p;
}

struct Fixture {
    Engine e;
    int32_t conn = 0;
    Fixture() {
        conn = e.connect(params(), 1);
        if (!conn) throw std::runtime_error("connect failed: " + e.getLastConnError(0, 1));
    }
    int32_t exec(const std::string& sql) {
        const int32_t r = e.execute(conn, sql);
        if (!r) throw std::runtime_error("execute returned 0: " + e.getLastConnError(conn, 1));
        return r;
    }
    std::string status(int32_t r) {
        std::string s;
        e.getResultStatus(r, s);
        return s;
    }
    void ok(const std::string& sql) {
        const int32_t r = exec(sql);
        const std::string s = status(r);
        if (s != "PGRES_COMMAND_OK" && s != "PGRES_TUPLES_OK") {
            std::string m;
            e.getResultErrorMessage(r, m);
            throw std::runtime_error(sql + ": " + s + " " + m);
        }
        e.closeResult(r);
    }
};

std::string tempPath(const char* name) {
    const char* dir = std::getenv("TMPDIR");
    return std::string(dir ? dir : "/tmp") + "/" + name;
}

}  // namespace

TEST(connect_failure_is_zero_with_diagnostic) {
    Engine e;
    ConnectParams p = params();
    p.port = "1";  // nothing listens here
    p.host = "127.0.0.1";
    CHECK_EQ(e.connect(p, 42), 0);
    const std::string msg = e.getLastConnError(0, 42);
    CHECK(!msg.empty());
    CHECK(e.getLastConnError(0, 43).empty());  // per 4D process
    e.forgetContext(42);
    CHECK(e.getLastConnError(0, 42).empty());
    CHECK_EQ(e.getConnStatus(0), 1);  // CONNECTION_BAD
    CHECK_EQ(e.getLastConnError(12345, 1), std::string("invalid connection ID"));
}

TEST(connection_properties) {
    Fixture f;
    std::string s;
    CHECK_EQ(f.e.getConnStatus(f.conn), 0);  // CONNECTION_OK
    CHECK_EQ(f.e.getDbName(f.conn, s), kOK);
    CHECK(!s.empty());
    CHECK_EQ(f.e.getUserName(f.conn, s), kOK);
    CHECK(!s.empty());
    CHECK_EQ(f.e.getHostname(f.conn, s), kOK);
    CHECK(!s.empty());
    int32_t port = 0;
    CHECK_EQ(f.e.getPortNum(f.conn, port), kOK);
    CHECK(port > 0 && port <= 65535);
    CHECK_EQ(f.e.getOptions(f.conn, s), kOK);
    CHECK_EQ(f.e.getPassword(f.conn, s), kUnsupported);  // not exposed by default
    CHECK(s.empty());
    // Client encoding is UTF8 whatever the server encoding.
    const int32_t r = f.exec("SHOW client_encoding");
    CHECK_EQ(f.e.getTextValue(r, 0, 0, s), kOK);
    CHECK_EQ(s, std::string("UTF8"));
    CHECK_EQ(f.e.getDbName(999999, s), kInvalidConnection);
    CHECK(s.empty());
}

TEST(statuses_and_command_results) {
    Fixture f;
    int32_t r = f.exec("");
    CHECK_EQ(f.status(r), std::string("PGRES_EMPTY_QUERY"));
    r = f.exec("SELEC 1");
    CHECK_EQ(f.status(r), std::string("PGRES_FATAL_ERROR"));  // nonzero ID for SQL errors
    std::string m;
    CHECK_EQ(f.e.getResultErrorMessage(r, m), kOK);
    CHECK(m.find("syntax error") != std::string::npos);
    CHECK(!f.e.getLastConnError(f.conn, 1).empty());
    f.ok("CREATE TEMP TABLE t_status (id int)");
    r = f.exec("INSERT INTO t_status SELECT generate_series(1, 7)");
    CHECK_EQ(f.status(r), std::string("PGRES_COMMAND_OK"));
    int32_t n = -1;
    CHECK_EQ(f.e.getAffectedRows(r, n), kOK);
    CHECK_EQ(n, 7);
    CHECK_EQ(f.e.getLastCmdStatus(r, m), kOK);
    CHECK_EQ(m, std::string("INSERT 0 7"));
    r = f.exec("SELECT * FROM t_status");
    CHECK_EQ(f.status(r), std::string("PGRES_TUPLES_OK"));
    CHECK_EQ(f.e.getAffectedRows(r, n), kOK);
    CHECK_EQ(n, 7);
    r = f.exec("CREATE TEMP TABLE t_x (a int)");
    CHECK_EQ(f.e.getAffectedRows(r, n), kOK);
    CHECK_EQ(n, 0);  // not applicable
    // Multi-statement: libpq returns the last result.
    r = f.exec("SELECT 1; SELECT 'two'");
    CHECK_EQ(f.e.getTextValue(r, 0, 0, m), kOK);
    CHECK_EQ(m, std::string("two"));
    // Non-fatal notices do not fail the command.
    r = f.exec("DO $$ BEGIN RAISE NOTICE 'hello'; END $$");
    CHECK_EQ(f.status(r), std::string("PGRES_COMMAND_OK"));
}

TEST(copy_status_visible_and_connection_stays_usable) {
    Fixture f;
    int32_t r = f.exec("COPY (SELECT generate_series(1, 1000)) TO STDOUT");
    CHECK_EQ(f.status(r), std::string("PGRES_COPY_OUT"));
    f.ok("CREATE TEMP TABLE t_copy (a int)");
    r = f.exec("COPY t_copy FROM STDIN");
    CHECK_EQ(f.status(r), std::string("PGRES_COPY_IN"));
    r = f.exec("SELECT count(*) FROM t_copy");
    int32_t n = -1;
    CHECK_EQ(f.e.getLongintValue(r, 0, 0, n), kOK);
    CHECK_EQ(n, 0);
}

TEST(metadata) {
    Fixture f;
    const int32_t r = f.exec(
        "SELECT 1::int2 AS a, 'x'::varchar(10) AS \"Mixed Case\", 2.5::numeric(10,2) AS c, "
        "NULL::text AS d, ''::text AS e");
    int32_t v;
    std::string s;
    CHECK_EQ(f.e.getFieldCount(r, v), kOK);
    CHECK_EQ(v, 5);
    CHECK_EQ(f.e.getRowCount(r, v), kOK);
    CHECK_EQ(v, 1);
    CHECK_EQ(f.e.getFieldName(r, 1, s), kOK);
    CHECK_EQ(s, std::string("Mixed Case"));
    CHECK_EQ(f.e.getFieldIndex(r, "\"Mixed Case\"", v), kOK);
    CHECK_EQ(v, 1);
    CHECK_EQ(f.e.getFieldIndex(r, "A", v), kOK);  // unquoted names fold to lower case
    CHECK_EQ(v, 0);
    CHECK_EQ(f.e.getFieldIndex(r, "nope", v), kInvalidField);
    CHECK_EQ(v, -1);
    CHECK_EQ(f.e.getFieldType(r, 0, v), kOK);
    CHECK_EQ(v, 21);  // int2 OID
    CHECK_EQ(f.e.getFieldType(r, 1, v), kOK);
    CHECK_EQ(v, 1043);
    CHECK_EQ(f.e.getFieldMod(r, 1, v), kOK);
    CHECK_EQ(v, 14);  // varchar(10) -> 10 + VARHDRSZ
    CHECK_EQ(f.e.getFieldSize(r, 0, v), kOK);
    CHECK_EQ(v, 2);
    CHECK_EQ(f.e.getFieldSize(r, 1, v), kOK);
    CHECK_EQ(v, -1);  // variable length
    CHECK_EQ(f.e.isBinaryTuples(r, v), kOK);
    CHECK_EQ(v, 0);
    CHECK_EQ(f.e.isFieldDataNull(r, 0, 3, v), kOK);
    CHECK_EQ(v, 1);
    CHECK_EQ(f.e.isFieldDataNull(r, 0, 4, v), kOK);
    CHECK_EQ(v, 0);  // empty string is not NULL
    CHECK_EQ(f.e.getFieldLength(r, 0, 4, v), kOK);
    CHECK_EQ(v, 0);
    // bounds
    CHECK_EQ(f.e.getFieldName(r, 5, s), kInvalidField);
    CHECK_EQ(f.e.getFieldName(r, -1, s), kInvalidField);
    CHECK_EQ(f.e.isFieldDataNull(r, 1, 0, v), kInvalidRow);
    CHECK_EQ(f.e.isFieldDataNull(r, -1, 0, v), kInvalidRow);
    CHECK_EQ(f.e.getFieldCount(0, v), kInvalidResult);
    f.e.closeResult(r);
    CHECK_EQ(f.e.getFieldCount(r, v), kInvalidResult);  // stale after close
    f.e.closeResult(r);                                    // double close is harmless
}

TEST(typed_getters) {
    Fixture f;
    const int32_t r = f.exec(
        "SELECT 32767::int2, 2147483647::int4, 3000000000::int8, 3.25::float8, "
        "'2024-02-29'::date, '13:45:07.9'::time, 'Grüße 日本 😀'::text, true, false, "
        "'2024-02-29 01:02:03+00'::timestamptz, 'NaN'::float8, 0::int4, ''::text, "
        "12.50::numeric, 'abc'::text");
    int16_t i16;
    int32_t i32;
    double d;
    Date4D date;
    Time4D t;
    std::string s;
    CHECK_EQ(f.e.getIntegerValue(r, 0, 0, i16), kOK);
    CHECK_EQ(i16, 32767);
    CHECK_EQ(f.e.getIntegerValue(r, 0, 1, i16), kOverflow);
    CHECK_EQ(f.e.getLongintValue(r, 0, 1, i32), kOK);
    CHECK_EQ(i32, 2147483647);
    CHECK_EQ(f.e.getLongintValue(r, 0, 2, i32), kOverflow);
    CHECK_EQ(i32, 0);
    CHECK_EQ(f.e.getRealValue(r, 0, 2, d), kOK);
    CHECK(d == 3000000000.0);
    CHECK_EQ(f.e.getRealValue(r, 0, 3, d), kOK);
    CHECK(d == 3.25);
    CHECK_EQ(f.e.getDateValue(r, 0, 4, date), kOK);
    CHECK(date.year == 2024 && date.month == 2 && date.day == 29);
    CHECK_EQ(f.e.getTimeValue(r, 0, 5, t), kOK);
    CHECK(t.hour == 13 && t.minute == 45 && t.second == 7);
    CHECK_EQ(f.e.getTextValue(r, 0, 6, s), kOK);
    CHECK_EQ(s, std::string("Grüße 日本 😀"));
    CHECK_EQ(f.e.getBooleanValue(r, 0, 7, i32), kOK);
    CHECK_EQ(i32, 1);
    CHECK_EQ(f.e.getBooleanValue(r, 0, 8, i32), kOK);
    CHECK_EQ(i32, 0);
    CHECK_EQ(f.e.getTimeValue(r, 0, 9, t), kOK);  // in the session TimeZone
    CHECK_EQ(f.e.getRealValue(r, 0, 10, d), kOK);
    CHECK(std::isnan(d));
    CHECK_EQ(f.e.getLongintValue(r, 0, 11, i32), kOK);
    CHECK_EQ(i32, 0);
    CHECK_EQ(f.e.getTextValue(r, 0, 12, s), kOK);
    CHECK(s.empty());
    CHECK_EQ(f.e.getLongintValue(r, 0, 13, i32), kConversion);  // 12.50 is not an integer
    CHECK_EQ(f.e.getRealValue(r, 0, 13, d), kOK);
    CHECK(d == 12.5);
    CHECK_EQ(f.e.getLongintValue(r, 0, 14, i32), kConversion);
    CHECK_EQ(f.e.getDateValue(r, 0, 14, date), kConversion);
    CHECK(date.year == 0);
}

TEST(null_is_distinct_from_empty_zero_false) {
    Fixture f;
    const int32_t r = f.exec(
        "SELECT NULL::int4, NULL::text, NULL::bool, NULL::date, NULL::bytea, "
        "0, '', false, ''::bytea");
    int32_t i32 = 99;
    std::string s = "x";
    double d = 9;
    Date4D date;
    date.year = 9;
    std::vector<unsigned char> b = {1};
    CHECK_EQ(f.e.getLongintValue(r, 0, 0, i32), kNullValue);
    CHECK_EQ(i32, 0);
    CHECK_EQ(f.e.getTextValue(r, 0, 1, s), kNullValue);
    CHECK(s.empty());
    CHECK_EQ(f.e.getBooleanValue(r, 0, 2, i32), kNullValue);
    CHECK_EQ(f.e.getDateValue(r, 0, 3, date), kNullValue);
    CHECK(date.year == 0);
    CHECK_EQ(f.e.getRealValue(r, 0, 0, d), kNullValue);
    CHECK(d == 0);
    CHECK_EQ(f.e.getByteaValue(r, 4, 0, b), kNullValue);
    CHECK(b.empty());
    CHECK_EQ(f.e.getLongintValue(r, 0, 5, i32), kOK);
    CHECK_EQ(f.e.getTextValue(r, 0, 6, s), kOK);
    CHECK_EQ(f.e.getBooleanValue(r, 0, 7, i32), kOK);
    CHECK_EQ(f.e.getByteaValue(r, 8, 0, b), kOK);
    CHECK(b.empty());
}

TEST(unicode_everywhere) {
    Fixture f;
    f.ok("CREATE TEMP TABLE \"表_テスト\" (\"列😀\" text, id int)");
    f.ok("INSERT INTO \"表_テスト\" VALUES ('日本語・漢字・ひらがな・カタカナ・한국어・中文・😀', 1)");
    int32_t r = f.exec("SELECT \"列😀\" FROM \"表_テスト\"");
    std::string s;
    CHECK_EQ(f.e.getFieldName(r, 0, s), kOK);
    CHECK_EQ(s, std::string("列😀"));
    CHECK_EQ(f.e.getTextValue(r, 0, 0, s), kOK);
    CHECK_EQ(s, std::string("日本語・漢字・ひらがな・カタカナ・한국어・中文・😀"));
    int32_t len = 0;
    CHECK_EQ(f.e.getFieldLength(r, 0, 0, len), kOK);
    CHECK_EQ(len, static_cast<int32_t>(s.size()));  // bytes, not characters
    int32_t idx;
    CHECK_EQ(f.e.getFieldIndex(r, "列😀", idx), kOK);
    CHECK_EQ(idx, 0);
    r = f.exec("SELECT * FROM \"存在しない表\"");
    CHECK_EQ(f.e.getResultErrorMessage(r, s), kOK);
    CHECK(s.find("存在しない表") != std::string::npos);
    // Query passed as a BLOB, with a trailing NUL and a BOM.
    std::string q = "\xEF\xBB\xBFSELECT '漢字'";
    std::vector<unsigned char> bytes(q.begin(), q.end());
    bytes.push_back(0);
    r = f.e.executeBytes(f.conn, bytes.data(), bytes.size());
    CHECK(r != 0);
    CHECK_EQ(f.e.getTextValue(r, 0, 0, s), kOK);
    CHECK_EQ(s, std::string("漢字"));
    const unsigned char bad[] = {'S', 'E', 'L', 0xFF};
    CHECK_EQ(f.e.executeBytes(f.conn, bad, sizeof bad), 0);
    CHECK(f.e.getLastConnError(f.conn, 1).find("UTF-8") != std::string::npos);
    const unsigned char nul[] = {'S', 0, 'E'};
    CHECK_EQ(f.e.executeBytes(f.conn, nul, sizeof nul), 0);
    CHECK_EQ(f.e.execute(f.conn, std::string("SELECT 1\0", 9)), 0);
}

TEST(bytea_roundtrip_all_byte_values) {
    Fixture f;
    std::vector<unsigned char> all;
    for (int i = 0; i < 256; ++i) all.push_back(static_cast<unsigned char>(i));
    for (int i = 255; i >= 0; --i) all.push_back(static_cast<unsigned char>(i));
    std::vector<unsigned char> esc;
    CHECK_EQ(Engine::escapeBytea(all.data(), all.size(), esc), kOK);
    CHECK(!esc.empty());
    CHECK(std::memchr(esc.data(), 0, esc.size()) == nullptr);
    // The escaped form is meant for a SQL string literal, so libpq doubles the
    // quote character; unescaping it directly yields '' for each 0x27 byte.
    std::vector<unsigned char> expected;
    for (unsigned char ch : all) {
        expected.push_back(ch);
        if (ch == '\'') expected.push_back(ch);
    }
    std::vector<unsigned char> back;
    CHECK_EQ(Engine::unescapeBytea(esc.data(), esc.size(), back), kOK);
    CHECK(back == expected);
    // Through the server, using the escaped form in a literal, as legacy code does.
    f.ok("CREATE TEMP TABLE t_b (b bytea)");
    std::string sql = "INSERT INTO t_b VALUES ('" + std::string(esc.begin(), esc.end()) + "')";
    f.ok(sql);
    int32_t r = f.exec("SELECT b, decode('00FF102030', 'hex'), ''::bytea FROM t_b");
    std::vector<unsigned char> got;
    CHECK_EQ(f.e.getByteaValue(r, 0, 0, got), kOK);
    CHECK(got == all);
    CHECK_EQ(f.e.getByteaValue(r, 1, 0, got), kOK);
    CHECK((got == std::vector<unsigned char>{0x00, 0xFF, 0x10, 0x20, 0x30}));
    CHECK_EQ(f.e.getByteaValue(r, 2, 0, got), kOK);
    CHECK(got.empty());
    // Server hex output can be unescaped by the command too.
    std::string hex;
    CHECK_EQ(f.e.getTextValue(r, 0, 1, hex), kOK);
    CHECK_EQ(hex, std::string("\\x00ff102030"));
    CHECK_EQ(Engine::unescapeBytea(reinterpret_cast<const unsigned char*>(hex.data()), hex.size(), got), kOK);
    CHECK((got == std::vector<unsigned char>{0x00, 0xFF, 0x10, 0x20, 0x30}));
    std::vector<unsigned char> empty;
    CHECK_EQ(Engine::escapeBytea(nullptr, 0, esc), kOK);
    CHECK(esc.empty());
    CHECK_EQ(Engine::unescapeBytea(nullptr, 0, empty), kOK);
    CHECK(empty.empty());
}

TEST(binary_cursor_values) {
    Fixture f;
    f.ok("BEGIN");
    f.ok("DECLARE bc BINARY CURSOR FOR SELECT 7::int2, -9::int4, 1234567890123::int8, 2.5::float8, "
         "true, '2024-03-01'::date, '10:11:12'::time, 'ü'::text, '\\x0001ff'::bytea, 99::oid, 1.5::float4");
    const int32_t r = f.exec("FETCH ALL FROM bc");
    int32_t v;
    CHECK_EQ(f.e.isBinaryTuples(r, v), kOK);
    CHECK_EQ(v, 1);
    int16_t i16;
    CHECK_EQ(f.e.getIntegerValue(r, 0, 0, i16), kOK);
    CHECK_EQ(i16, 7);
    CHECK_EQ(f.e.getLongintValue(r, 0, 1, v), kOK);
    CHECK_EQ(v, -9);
    double d;
    CHECK_EQ(f.e.getRealValue(r, 0, 2, d), kOK);
    CHECK(d == 1234567890123.0);
    CHECK_EQ(f.e.getRealValue(r, 0, 3, d), kOK);
    CHECK(d == 2.5);
    CHECK_EQ(f.e.getBooleanValue(r, 0, 4, v), kOK);
    CHECK_EQ(v, 1);
    Date4D date;
    CHECK_EQ(f.e.getDateValue(r, 0, 5, date), kOK);
    CHECK(date.year == 2024 && date.month == 3 && date.day == 1);
    Time4D t;
    CHECK_EQ(f.e.getTimeValue(r, 0, 6, t), kOK);
    CHECK(t.hour == 10 && t.minute == 11 && t.second == 12);
    std::string s;
    CHECK_EQ(f.e.getTextValue(r, 0, 7, s), kOK);
    CHECK_EQ(s, std::string("ü"));
    CHECK_EQ(f.e.getTextValue(r, 0, 0, s), kConversion);  // binary int2 is not text
    std::vector<unsigned char> b;
    CHECK_EQ(f.e.getByteaValue(r, 8, 0, b), kOK);
    CHECK((b == std::vector<unsigned char>{0x00, 0x01, 0xFF}));
    CHECK_EQ(f.e.getOidValue(r, 9, 0, v), kOK);
    CHECK_EQ(v, 99);
    CHECK_EQ(f.e.getRealValue(r, 0, 10, d), kOK);
    CHECK(d == 1.5);
    f.ok("COMMIT");
}

TEST(large_objects) {
    Fixture f;
    f.e.setTransferChunkSize(7);  // exercise partial-chunk loops
    const int32_t oid = f.e.createLob(f.conn, kLobReadWrite);
    CHECK(oid != 0);
    CHECK_EQ(f.e.createLob(f.conn, 9), 0);  // invalid mode
    std::vector<unsigned char> data;
    for (int i = 0; i < 1000; ++i) data.push_back(static_cast<unsigned char>((i * 37) & 0xFF));
    CHECK_EQ(f.e.setLobData(f.conn, oid, data.data(), data.size()), kOK);
    std::vector<unsigned char> back;
    CHECK_EQ(f.e.getLobData(f.conn, oid, back), kOK);
    CHECK(back == data);
    // SetLOBData replaces the whole content (shorter write truncates).
    const unsigned char small[] = {1, 2, 3};
    CHECK_EQ(f.e.setLobData(f.conn, oid, small, 3), kOK);
    CHECK_EQ(f.e.getLobData(f.conn, oid, back), kOK);
    CHECK((back == std::vector<unsigned char>{1, 2, 3}));
    CHECK_EQ(f.e.setLobData(f.conn, oid, nullptr, 0), kOK);
    CHECK_EQ(f.e.getLobData(f.conn, oid, back), kOK);
    CHECK(back.empty());
    // Export / import through files with a non-ASCII name.
    CHECK_EQ(f.e.setLobData(f.conn, oid, data.data(), data.size()), kOK);
    const std::string out = tempPath("pgsql_lob_出力.bin");
    CHECK_EQ(f.e.exportLob(f.conn, out, oid), kOK);
    std::ifstream in(out, std::ios::binary);
    std::vector<unsigned char> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(file == data);
    int32_t imported = 0;
    CHECK_EQ(f.e.importLob(f.conn, out, imported), kOK);
    CHECK(imported != 0 && imported != oid);
    CHECK_EQ(f.e.getLobData(f.conn, imported, back), kOK);
    CHECK(back == data);
    std::remove(out.c_str());
    // Errors
    const int32_t importedOid = imported;
    CHECK_EQ(f.e.importLob(f.conn, tempPath("does-not-exist.bin"), imported), kFileIO);
    CHECK_EQ(imported, 0);
    CHECK_EQ(f.e.importLob(f.conn, "", imported), kInvalidArgument);
    CHECK_EQ(f.e.removeLob(f.conn, oid), kOK);
    CHECK_EQ(f.e.removeLob(f.conn, importedOid), kOK);
    CHECK_EQ(f.e.getLobData(f.conn, oid, back), kLargeObject);
    CHECK(!f.e.getLastConnError(f.conn, 1).empty());
    const std::string never = tempPath("pgsql_lob_never.bin");
    CHECK_EQ(f.e.exportLob(f.conn, never, oid), kLargeObject);
    CHECK(!std::ifstream(never).good());  // no file created for a missing object
    CHECK_EQ(f.e.removeLob(f.conn, oid), kLargeObject);
    CHECK_EQ(f.e.getLobData(999999, oid, back), kInvalidConnection);
    // The plug-in's implicit transaction left the connection idle.
    int32_t r = f.exec("SELECT 1");
    CHECK_EQ(f.status(r), std::string("PGRES_TUPLES_OK"));
}

TEST(large_objects_respect_caller_transaction) {
    Fixture f;
    f.ok("CREATE TEMP TABLE t_lob_tx (a int)");
    f.ok("BEGIN");
    f.ok("INSERT INTO t_lob_tx VALUES (1)");
    const int32_t oid = f.e.createLob(f.conn, kLobReadWrite);
    const unsigned char d[] = {9, 8, 7};
    CHECK_EQ(f.e.setLobData(f.conn, oid, d, 3), kOK);
    std::vector<unsigned char> back;
    CHECK_EQ(f.e.getLobData(f.conn, oid, back), kOK);
    CHECK_EQ(back.size(), static_cast<size_t>(3));
    f.ok("ROLLBACK");  // the plug-in must not have committed anything
    int32_t r = f.exec("SELECT count(*) FROM t_lob_tx");
    int32_t n = -1;
    CHECK_EQ(f.e.getLongintValue(r, 0, 0, n), kOK);
    CHECK_EQ(n, 0);
    CHECK_EQ(f.e.getLobData(f.conn, oid, back), kLargeObject);  // rolled back with it
    // Aborted caller transaction is reported, not silently committed.
    f.ok("BEGIN");
    f.e.closeResult(f.exec("SELECT 1/0"));
    CHECK_EQ(f.e.getLobData(f.conn, oid, back), kLargeObject);
    f.ok("ROLLBACK");
}

TEST(get_values_all_types_and_paging) {
    Fixture f;
    f.ok("CREATE TEMP TABLE t_v (i int2, l int4, r float8, d date, t text, b bool)");
    f.ok("INSERT INTO t_v SELECT g, g * 100000, g / 4.0, DATE '2024-01-01' + g, 'r' || g || '・行', g % 2 = 0 "
         "FROM generate_series(1, 25) g");
    f.ok("INSERT INTO t_v VALUES (NULL, NULL, NULL, NULL, NULL, NULL)");
    const int32_t r = f.exec("SELECT * FROM t_v ORDER BY i NULLS LAST");
    BulkColumn col;
    int32_t start = 0, count = 10;
    CHECK_EQ(f.e.getValues(r, 0, ColumnKind::Integer, start, count, col), kOK);
    CHECK_EQ(count, 10);
    CHECK_EQ(col.integers[9], 10);
    start = 20;
    count = 0;  // 0 = all remaining
    CHECK_EQ(f.e.getValues(r, 1, ColumnKind::Longint, start, count, col), kOK);
    CHECK_EQ(start, 20);
    CHECK_EQ(count, 6);
    CHECK_EQ(col.longints[0], 2100000);
    CHECK_EQ(col.longints[5], 0);  // NULL -> 0
    start = 0;
    count = 3;
    CHECK_EQ(f.e.getValues(r, 2, ColumnKind::Real, start, count, col), kOK);
    CHECK(col.reals[1] == 0.5);
    CHECK_EQ(f.e.getValues(r, 3, ColumnKind::Date, start, count, col), kOK);
    CHECK(col.dates[0].year == 2024 && col.dates[0].day == 2);
    start = 24;
    count = 100;
    CHECK_EQ(f.e.getValues(r, 4, ColumnKind::Text, start, count, col), kOK);
    CHECK_EQ(count, 2);
    CHECK_EQ(col.texts[0], std::string("r25・行"));
    CHECK(col.texts[1].empty());
    start = 0;
    count = 4;
    CHECK_EQ(f.e.getValues(r, 5, ColumnKind::Boolean, start, count, col), kOK);
    CHECK((col.booleans == std::vector<uint8_t>{0, 1, 0, 1}));
    start = 26;
    count = 5;
    CHECK_EQ(f.e.getValues(r, 0, ColumnKind::Integer, start, count, col), kOK);  // past the end
    CHECK_EQ(count, 0);
    start = -1;
    CHECK_EQ(f.e.getValues(r, 0, ColumnKind::Integer, start, count, col), kInvalidRow);
    start = 0;
    CHECK_EQ(f.e.getValues(r, 9, ColumnKind::Integer, start, count, col), kInvalidField);
    CHECK_EQ(f.e.getValues(r, 4, ColumnKind::Longint, start, count, col), kConversion);
    CHECK_EQ(f.e.getValues(0, 0, ColumnKind::Integer, start, count, col), kInvalidResult);
}

TEST(reset_invalidates_results_and_keeps_id) {
    Fixture f;
    const int32_t r = f.exec("SELECT 1");
    f.e.reset(f.conn);
    int32_t v;
    CHECK_EQ(f.e.getRowCount(r, v), kInvalidResult);
    CHECK_EQ(f.e.getConnStatus(f.conn), 0);
    const int32_t r2 = f.exec("SELECT 2");
    CHECK_EQ(f.e.getLongintValue(r2, 0, 0, v), kOK);
    CHECK_EQ(v, 2);
}

TEST(close_invalidates_connection_and_results) {
    Engine e;
    const int32_t c = e.connect(params(), 1);
    CHECK(c != 0);
    const int32_t r = e.execute(c, "SELECT 1");
    CHECK(r != 0);
    e.close(c);
    int32_t v;
    CHECK_EQ(e.getRowCount(r, v), kInvalidResult);
    CHECK_EQ(e.execute(c, "SELECT 1"), 0);
    CHECK_EQ(e.getConnStatus(c), 1);
    e.close(c);  // double close is harmless
    CHECK_EQ(e.connectionCount(), static_cast<size_t>(0));
    CHECK_EQ(e.resultCount(), static_cast<size_t>(0));
    const int32_t c2 = e.connect(params(), 1);
    CHECK(c2 != c);  // IDs are not immediately recycled
    e.closeAll();
    CHECK_EQ(e.connectionCount(), static_cast<size_t>(0));
}

TEST(connection_loss_and_recovery) {
    Fixture f;
    Fixture killer;
    int32_t r = f.exec("SELECT pg_backend_pid()");
    int32_t pid;
    CHECK_EQ(f.e.getLongintValue(r, 0, 0, pid), kOK);
    killer.ok("SELECT pg_terminate_backend(" + std::to_string(pid) + ")");
    r = f.e.execute(f.conn, "SELECT 1");
    CHECK(r != 0);
    CHECK_EQ(f.status(r), std::string("PGRES_FATAL_ERROR"));
    CHECK_EQ(f.e.getConnStatus(f.conn), 1);
    std::vector<unsigned char> b;
    CHECK_EQ(f.e.getLobData(f.conn, 1, b), kConnectionFailure);
    f.e.reset(f.conn);
    CHECK_EQ(f.e.getConnStatus(f.conn), 0);
    r = f.exec("SELECT 3");
    CHECK_EQ(f.e.getLongintValue(r, 0, 0, pid), kOK);
    CHECK_EQ(pid, 3);
}

TEST(concurrent_connections) {
    Engine e;
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&, t] {
            const int32_t c = e.connect(params(), 100 + t);
            if (!c) {
                ++failures;
                return;
            }
            for (int i = 0; i < 50; ++i) {
                const int32_t r = e.execute(c, "SELECT " + std::to_string(t * 1000 + i));
                int32_t v = -1;
                if (e.getLongintValue(r, 0, 0, v) != kOK || v != t * 1000 + i) ++failures;
                e.closeResult(r);
            }
            e.close(c);
        });
    }
    // Several threads sharing one connection are serialized by its mutex.
    const int32_t shared = e.connect(params(), 1);
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < 50; ++i) {
                const int32_t r = e.execute(shared, "SELECT 1");
                int32_t v = 0;
                if (e.getLongintValue(r, 0, 0, v) != kOK || v != 1) ++failures;
                e.closeResult(r);
            }
        });
    }
    for (auto& th : threads) th.join();
    CHECK_EQ(failures.load(), 0);
    e.close(shared);
}

int main(int argc, char** argv) {
    if (!conninfo()) {
        std::puts("PGSQL_TEST_CONNINFO not set: skipping integration tests");
        return check::kSkip;
    }
    return check::runAll(argc > 1 ? argv[1] : nullptr);
}
