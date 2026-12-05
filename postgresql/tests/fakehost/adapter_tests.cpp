// Adapter tests: the real PluginMain and command handlers, driven through a
// test double of the 4D runtime (fake4d). Offline cases always run; live
// cases need PGSQL_TEST_CONNINFO. See fake4d.h for what this does and does
// not establish.
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "../../postgresql-4dplugin.h"
#include "../../src/core/error_codes.h"
#include "../check.h"
#include "fake4d.h"

using fake4d::Call;

namespace {

std::string readFile(const char* path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

const char* conninfo() { return std::getenv("PGSQL_TEST_CONNINFO"); }

int32_t connect() {
    Call c;
    c.text(" ").text(" ").text(" ").text(" ").text(conninfo()).text("").text("").run("PGSQL_Connect");
    return static_cast<int32_t>(c.resultLong());
}

int32_t execute(int32_t conn, const std::string& sql) {
    Call c;
    c.longint(conn).text(sql).run("PGSQL_Execute");
    return static_cast<int32_t>(c.resultLong());
}

void closeResult(int32_t res) {
    Call c;
    c.longint(res).run("PGSQL_CloseResult");
}

void closeConnection(int32_t conn) {
    Call c;
    c.longint(conn).run("PGSQL_Close");
}

}  // namespace

// ------------------------------------------------------------------ static

TEST(manifest_matches_selector_table) {
    const std::string manifest = readFile(PGSQL_MANIFEST_PATH);
    std::regex syntax("\"syntax\"\\s*:\\s*\"([A-Za-z_]+)\\(([^)]*)\\)(:[A-Z])?\"");
    std::vector<std::string> names, returns;
    for (std::sregex_iterator it(manifest.begin(), manifest.end(), syntax), end; it != end; ++it) {
        names.push_back((*it)[1]);
        returns.push_back((*it)[3]);
    }
    CHECK_EQ(names.size(), pgsql_plugin::kCommandCount);
    for (size_t i = 0; i < names.size() && i < pgsql_plugin::kCommandCount; ++i) {
        CHECK_EQ(names[i], std::string(pgsql_plugin::kCommands[i].name));
        const char* expected = "";
        switch (pgsql_plugin::kCommands[i].returns) {
            case pgsql_plugin::ReturnKind::ErrorCode:
            case pgsql_plugin::ReturnKind::Handle: expected = ":L"; break;
            case pgsql_plugin::ReturnKind::Text: expected = ":T"; break;
            case pgsql_plugin::ReturnKind::None: expected = ""; break;
        }
        CHECK_EQ(returns[i], std::string(expected));
    }
    CHECK(manifest.find("\"threadSafe\": true") == std::string::npos);
}

TEST(constants_match_error_codes) {
    const std::string xlf = readFile(PGSQL_CONSTANTS_PATH);
    std::regex unit("d4:value=\"(-?[0-9]+):L\"[^>]*>\\s*<source>([A-Za-z_]+)</source>");
    int seen = 0;
    for (std::sregex_iterator it(xlf.begin(), xlf.end(), unit), end; it != end; ++it) {
        const int value = std::stoi((*it)[1]);
        const std::string name = (*it)[2];
        if (name.rfind("PGSQL_ERR_", 0) == 0 || name == "PGSQL_OK") {
            CHECK_EQ(name, std::string(pgsql::errorCodeName(value)));
            ++seen;
        }
    }
    CHECK_EQ(seen, 18);  // kOK .. kOutOfMemory
}

// ------------------------------------------------------------------ offline

TEST(invalid_handles_are_reported_not_crashing) {
    Call a;
    a.longint(424242).text("").run("PGSQL_GetDbName");
    CHECK_EQ(a.resultLong(), pgsql::kInvalidConnection);
    CHECK(a.outText(2).empty());
    Call b;
    b.longint(424242).longint(0).longint(0).longint(99).run("PGSQL_GetLongintValue");
    CHECK_EQ(b.resultLong(), pgsql::kInvalidResult);
    CHECK_EQ(b.outLong(4), 0);  // deterministic output
    Call c;
    c.longint(424242).text("SELECT 1").run("PGSQL_Execute");
    CHECK_EQ(c.resultLong(), 0);
    Call d;
    d.longint(0).run("PGSQL_GetConnStatus");
    CHECK_EQ(d.resultLong(), 1);
    Call e;
    e.longint(5).run("PGSQL_CloseResult");  // no-op
    Call f;
    f.longint(5).run("PGSQL_Close");  // no-op
    Call g;
    g.longint(1).longint(0).array(eVK_ArrayLongint, 3).longint(0).longint(0).run("PGSQL_GetValues");
    CHECK_EQ(g.outLong(4), -1);
    CHECK_EQ(g.outLong(5), 0);
    CHECK_EQ(g.arraySize(3), 3);  // untouched on failure
}

TEST(failed_connect_diagnostic_per_process) {
    fake4d::setProcessNumber(7);
    Call c;
    c.text("127.0.0.1").text("1").text(" ").text(" ").text("db").text("u").text("p").run("PGSQL_Connect");
    CHECK_EQ(c.resultLong(), 0);
    Call e;
    e.longint(0).run("PGSQL_GetLastConnError");
    CHECK(!e.resultText().empty());
    fake4d::setProcessNumber(8);
    Call other;
    other.longint(0).run("PGSQL_GetLastConnError");
    CHECK(other.resultText().empty());
    // An unpaired surrogate in a parameter is reported, not sent to libpq.
    Call bad;
    bad.rawText(std::u16string(1, char16_t(0xD800))).text("").text("").text("").text("").text("").text("")
        .run("PGSQL_Connect");
    CHECK_EQ(bad.resultLong(), 0);
    Call why;
    why.longint(0).run("PGSQL_GetLastConnError");
    CHECK(why.resultText().find("UTF-16") != std::string::npos);
    fake4d::setProcessNumber(1);
}

TEST(escape_unescape_bytea_blobs) {
    std::vector<unsigned char> raw = {0x00, 0x01, 0x5C, 0x27, 0x7F, 0x80, 0xFF};
    Call esc;
    esc.blob(raw).blob({}).run("PGSQL_EscapeBytea");
    const std::vector<unsigned char> escaped = esc.outBlob(2);
    CHECK(!escaped.empty());
    CHECK(std::memchr(escaped.data(), 0, escaped.size()) == nullptr);
    const std::string hex = "\\x00015c277f80ff";
    Call un;
    un.blob(std::vector<unsigned char>(hex.begin(), hex.end())).blob({1, 2}).run("PGSQL_UnescapeBytea");
    CHECK(un.outBlob(2) == raw);
    Call empty;
    empty.blob({}).blob({9}).run("PGSQL_UnescapeBytea");
    CHECK(empty.outBlobIsNull(2));  // empty result: null handle, no allocation
}

TEST(register_is_always_valid) {
    Call c;
    c.text("ANY-SERIAL").run("PGSQL_Register");
    CHECK_EQ(c.resultLong(), 0);
}

TEST(unknown_selector_is_ignored) {
    PluginBlock block{};
    PluginMain(0, &block);
    PluginMain(10000, &block);
    PluginMain(-4, &block);  // kCloseProcess
}

// ------------------------------------------------------------------ live

TEST(live_execute_and_typed_values) {
    if (!conninfo()) return;
    const int32_t conn = connect();
    CHECK(conn > 0);
    const int32_t res = execute(conn,
        "SELECT '日本語・漢字・ひらがな・カタカナ・한국어・中文・😀'::text, '2024-02-29'::date, "
        "'23:59:58'::time, 7::int2, 2.5::float8, true, NULL::int, 4000000000::oid");
    CHECK(res > 0);
    Call st;
    st.longint(res).text("").run("PGSQL_GetResultStatus");
    CHECK_EQ(st.outText(2), std::string("PGRES_TUPLES_OK"));
    Call s;
    s.longint(res).longint(0).longint(0).text("").run("PGSQL_GetStringValue");
    CHECK_EQ(s.resultLong(), 0);
    CHECK_EQ(s.outText(4), std::string("日本語・漢字・ひらがな・カタカナ・한국어・中文・😀"));
    Call t;
    t.longint(res).longint(0).longint(0).text("old value").run("PGSQL_GetTextValue");
    CHECK_EQ(t.outText(4), s.outText(4));
    Call len;
    len.longint(res).longint(0).longint(0).longint(0).run("PGSQL_GetFieldLength");
    CHECK_EQ(len.outLong(4), static_cast<int32_t>(s.outText(4).size()));
    Call d;
    d.longint(res).longint(0).longint(1).date().run("PGSQL_GetDateValue");
    CHECK(d.outDate(4).fYear == 2024 && d.outDate(4).fMonth == 2 && d.outDate(4).fDay == 29);
    Call tm;
    tm.longint(res).longint(0).longint(2).longint(0).longint(0).longint(0).run("PGSQL_GetTimeValue");
    CHECK(tm.outLong(4) == 23 && tm.outLong(5) == 59 && tm.outLong(6) == 58);
    Call i;
    i.longint(res).longint(0).longint(3).longint(0).run("PGSQL_GetIntegerValue");
    CHECK_EQ(i.outLong(4), 7);
    Call r;
    r.longint(res).longint(0).longint(4).real(0).run("PGSQL_GetRealValue");
    CHECK(r.outReal(4) == 2.5);
    Call b;
    b.longint(res).longint(0).longint(5).longint(0).run("PGSQL_GetBooleanValue");
    CHECK_EQ(b.outLong(4), 1);
    Call n;
    n.longint(res).longint(0).longint(6).longint(55).run("PGSQL_GetLongintValue");
    CHECK_EQ(n.resultLong(), pgsql::kNullValue);
    CHECK_EQ(n.outLong(4), 0);
    Call o;  // legacy order: field, row
    o.longint(res).longint(7).longint(0).longint(0).run("PGSQL_GetOIDValue");
    CHECK_EQ(o.resultLong(), 0);
    CHECK_EQ(static_cast<uint32_t>(o.outLong(4)), 4000000000u);
    Call ft;
    ft.longint(res).longint(1).longint(0).run("PGSQL_GetFieldType");
    CHECK_EQ(ft.outLong(3), 1082);
    closeResult(res);
    closeConnection(conn);
}

TEST(live_blobs_bytea_lob_and_execute_with_blob) {
    if (!conninfo()) return;
    const size_t handlesBefore = fake4d::liveHandles();
    {
        const int32_t conn = connect();
        const std::string q = "SELECT decode('00ff102030', 'hex'), NULL::bytea, ''::bytea";
        Call ex;
        ex.longint(conn).blob(std::vector<unsigned char>(q.begin(), q.end())).run("PGSQL_ExecuteWithBlob");
        const int32_t res = static_cast<int32_t>(ex.resultLong());
        CHECK(res > 0);
        Call by;
        by.longint(res).longint(0).longint(0).blob({7, 7}).run("PGSQL_GetByteaValue");
        CHECK_EQ(by.resultLong(), 0);
        CHECK((by.outBlob(4) == std::vector<unsigned char>{0x00, 0xFF, 0x10, 0x20, 0x30}));
        Call nb;
        nb.longint(res).longint(1).longint(0).blob({7, 7}).run("PGSQL_GetByteaValue");
        CHECK_EQ(nb.resultLong(), pgsql::kNullValue);
        CHECK(nb.outBlobIsNull(4));
        Call eb;
        eb.longint(res).longint(2).longint(0).blob({7}).run("PGSQL_GetByteaValue");
        CHECK_EQ(eb.resultLong(), 0);
        CHECK(eb.outBlob(4).empty());
        closeResult(res);

        Call create;
        create.longint(conn).longint(0).run("PGSQL_CreateLOB");
        const int32_t oid = static_cast<int32_t>(create.resultLong());
        CHECK(oid != 0);
        std::vector<unsigned char> payload(70000);
        for (size_t k = 0; k < payload.size(); ++k) payload[k] = static_cast<unsigned char>(k * 7);
        Call set;
        set.longint(conn).longint(oid).blob(payload).run("PGSQL_SetLOBData");
        CHECK_EQ(set.resultLong(), 0);
        Call get;
        get.longint(conn).longint(oid).blob({}).run("PGSQL_GetLOBData");
        CHECK_EQ(get.resultLong(), 0);
        CHECK(get.outBlob(3) == payload);
        Call rm;
        rm.longint(conn).longint(oid).run("PGSQL_RemoveLOB");
        CHECK_EQ(rm.resultLong(), 0);
        Call gone;
        gone.longint(conn).longint(oid).blob({1}).run("PGSQL_GetLOBData");
        CHECK_EQ(gone.resultLong(), pgsql::kLargeObject);
        CHECK(gone.outBlobIsNull(3));
        Call why;
        why.longint(conn).run("PGSQL_GetLastConnError");
        CHECK(!why.resultText().empty());
        closeConnection(conn);
    }
    CHECK_EQ(fake4d::liveHandles(), handlesBefore);  // no leaked 4D handles
}

TEST(live_get_values_every_array_type) {
    if (!conninfo()) return;
    const int32_t conn = connect();
    const int32_t res = execute(conn,
        "SELECT g::int2 AS i, (g * 70000)::int4 AS l, g / 2.0 AS r, DATE '2023-12-31' + g AS d, "
        "'値' || g AS t, g % 2 = 1 AS b FROM generate_series(1, 5) g "
        "UNION ALL SELECT NULL, NULL, NULL, NULL, NULL, NULL");
    struct K {
        int field;
        PA_VariableKind kind;
    } kinds[] = {{0, eVK_ArrayInteger}, {1, eVK_ArrayLongint}, {2, eVK_ArrayReal},
                 {3, eVK_ArrayDate},    {4, eVK_ArrayUnicode}, {5, eVK_ArrayBoolean}};
    for (const K& k : kinds) {
        Call c;
        c.longint(res).longint(k.field).array(k.kind, 2).longint(1).longint(0).run("PGSQL_GetValues");
        CHECK_EQ(c.outLong(4), 1);  // actual start row
        CHECK_EQ(c.outLong(5), 5);  // rows 1..5 (zero-based), the last is NULL
        CHECK_EQ(c.arraySize(3), 5);
        switch (k.kind) {
            case eVK_ArrayInteger: CHECK_EQ(c.arrayLong(3, 1), 2); CHECK_EQ(c.arrayLong(3, 5), 0); break;
            case eVK_ArrayLongint: CHECK_EQ(c.arrayLong(3, 4), 350000); break;
            case eVK_ArrayReal: CHECK(c.arrayReal(3, 1) == 1.0); break;
            case eVK_ArrayDate:
                CHECK(c.arrayDate(3, 1).fYear == 2024 && c.arrayDate(3, 1).fDay == 2);
                CHECK(c.arrayDate(3, 5).fYear == 0);
                break;
            case eVK_ArrayUnicode:
                CHECK_EQ(c.arrayText(3, 1), std::string("値2"));
                CHECK(c.arrayText(3, 5).empty());
                CHECK(c.arrayText(3, 0).empty());  // element 0 untouched
                break;
            case eVK_ArrayBoolean: CHECK_EQ(c.arrayLong(3, 1), 0); CHECK_EQ(c.arrayLong(3, 2), 1); break;
            default: break;
        }
    }
    Call page;
    page.longint(res).longint(4).array(eVK_ArrayUnicode, 0).longint(0).longint(2).run("PGSQL_GetValues");
    CHECK_EQ(page.outLong(5), 2);
    CHECK_EQ(page.arrayText(3, 2), std::string("値2"));
    Call past;
    past.longint(res).longint(0).array(eVK_ArrayLongint, 4).longint(6).longint(10).run("PGSQL_GetValues");
    CHECK_EQ(past.outLong(4), 6);
    CHECK_EQ(past.outLong(5), 0);
    CHECK_EQ(past.arraySize(3), 0);
    Call wrongType;  // text column into a Longint array: conversion failure
    wrongType.longint(res).longint(4).array(eVK_ArrayLongint, 3).longint(0).longint(0).run("PGSQL_GetValues");
    CHECK_EQ(wrongType.outLong(4), -1);
    CHECK_EQ(wrongType.arraySize(3), 3);
    Call unsupported;  // Time arrays are not part of the documented interface
    unsupported.longint(res).longint(0).array(eVK_ArrayTime, 1).longint(0).longint(0).run("PGSQL_GetValues");
    CHECK_EQ(unsupported.outLong(4), -1);
    closeResult(res);
    closeConnection(conn);
}

int main(int argc, char** argv) {
    if (!conninfo()) std::puts("PGSQL_TEST_CONNINFO not set: live adapter cases are skipped");
    return check::runAll(argc > 1 ? argv[1] : nullptr);
}
