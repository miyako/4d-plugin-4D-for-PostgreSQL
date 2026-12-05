// 4D command adapter: reads 4D parameters, calls the compatibility facade
// (src/pgsql/engine.*), writes 4D outputs. No libpq types appear here.
//
// Conventions for every command (see COMPATIBILITY.md):
//  * Integer parameters of the 2006 guide are declared Longint (&L).
//  * On failure, outputs are set to the empty value of their type and the
//    function result carries the error code.
//  * No C++ exception crosses PluginMain.

#include "postgresql-4dplugin.h"

#include <exception>
#include <new>
#include <string>
#include <vector>

#include "src/core/error_codes.h"
#include "src/pgsql/engine.h"
#include "src/plugin/fourd_io.h"

using pgsql::ErrorCode;

namespace {

pgsql::Engine& engine() { return pgsql::Engine::instance(); }

int64_t context() { return static_cast<int64_t>(PA_GetCurrentProcessNumber()); }

PA_long32 L(PA_PluginParameters p, short i) { return PA_GetLongParameter(p, i); }

// Writes a text output and folds a Unicode failure into the error code.
ErrorCode textOut(PA_PluginParameters p, short i, const std::string& s, ErrorCode e) {
    const ErrorCode t = fourd::setText(p, i, e == pgsql::kOK ? s : std::string());
    return (e == pgsql::kOK && t != pgsql::kOK) ? t : e;
}

ErrorCode blobOut(PA_PluginParameters p, short i, const std::vector<unsigned char>& v, ErrorCode e) {
    if (e != pgsql::kOK) {
        fourd::setBlob(p, i, nullptr, 0);
        return e;
    }
    return fourd::setBlob(p, i, v);
}

// ---------------------------------------------------------------- connection

void PGSQL_Connect(PA_PluginParameters p) {
    pgsql::ConnectParams cp;
    std::string* fields[] = {&cp.host, &cp.port, &cp.options, &cp.tty,
                             &cp.database, &cp.user, &cp.password};
    for (short i = 0; i < 7; ++i) {
        if (!fourd::getText(p, static_cast<short>(i + 1), *fields[i])) {
            // Reported through PGSQL_GetLastConnError(0) like any failed connect.
            engine().setConnectError(context(), "connection parameter is not valid UTF-16");
            PA_ReturnLong(p, 0);
            return;
        }
    }
    PA_ReturnLong(p, engine().connect(cp, context()));
}

void PGSQL_Close(PA_PluginParameters p) { engine().close(L(p, 1)); }

void PGSQL_ResetConn(PA_PluginParameters p) { engine().reset(L(p, 1)); }

template <ErrorCode (pgsql::Engine::*Getter)(int32_t, std::string&)>
void connText(PA_PluginParameters p) {
    std::string v;
    const ErrorCode e = (engine().*Getter)(L(p, 1), v);
    PA_ReturnLong(p, textOut(p, 2, v, e));
}

void PGSQL_GetDbName(PA_PluginParameters p) { connText<&pgsql::Engine::getDbName>(p); }
void PGSQL_GetUserName(PA_PluginParameters p) { connText<&pgsql::Engine::getUserName>(p); }
void PGSQL_GetPassword(PA_PluginParameters p) { connText<&pgsql::Engine::getPassword>(p); }
void PGSQL_GetHostname(PA_PluginParameters p) { connText<&pgsql::Engine::getHostname>(p); }
void PGSQL_GetOptions(PA_PluginParameters p) { connText<&pgsql::Engine::getOptions>(p); }

void PGSQL_GetPortNum(PA_PluginParameters p) {
    int32_t v = 0;
    const ErrorCode e = engine().getPortNum(L(p, 1), v);
    PA_SetLongParameter(p, 2, v);
    PA_ReturnLong(p, e);
}

void PGSQL_GetConnStatus(PA_PluginParameters p) { PA_ReturnLong(p, engine().getConnStatus(L(p, 1))); }

void PGSQL_GetLastConnError(PA_PluginParameters p) {
    fourd::returnText(p, engine().getLastConnError(L(p, 1), context()), /*lossy*/ true);
}

// ---------------------------------------------------------------- execution

void PGSQL_Execute(PA_PluginParameters p) {
    std::string sql;
    const int32_t conn = L(p, 1);
    if (!fourd::getText(p, 2, sql)) {
        PA_ReturnLong(p, 0);  // unpaired surrogate in the query text
        return;
    }
    PA_ReturnLong(p, engine().execute(conn, sql));
}

void PGSQL_ExecuteWithBlob(PA_PluginParameters p) {
    std::vector<unsigned char> bytes;
    fourd::getBlob(p, 2, bytes);
    PA_ReturnLong(p, engine().executeBytes(L(p, 1), bytes.data(), bytes.size()));
}

void PGSQL_CloseResult(PA_PluginParameters p) { engine().closeResult(L(p, 1)); }

void PGSQL_GetAffectedRows(PA_PluginParameters p) {
    int32_t v = 0;
    const ErrorCode e = engine().getAffectedRows(L(p, 1), v);
    PA_SetLongParameter(p, 2, v);
    PA_ReturnLong(p, e);
}

void PGSQL_GetLastCmdStatus(PA_PluginParameters p) { connText<&pgsql::Engine::getLastCmdStatus>(p); }
void PGSQL_GetResultStatus(PA_PluginParameters p) { connText<&pgsql::Engine::getResultStatus>(p); }

void PGSQL_GetResultErrorMess(PA_PluginParameters p) {
    std::string v;
    const ErrorCode e = engine().getResultErrorMessage(L(p, 1), v);
    fourd::setText(p, 2, v, /*lossy*/ true);
    PA_ReturnLong(p, e);
}

// ---------------------------------------------------------------- metadata

template <ErrorCode (pgsql::Engine::*Getter)(int32_t, int32_t&)>
void resultLong(PA_PluginParameters p) {
    int32_t v = 0;
    const ErrorCode e = (engine().*Getter)(L(p, 1), v);
    PA_SetLongParameter(p, 2, v);
    PA_ReturnLong(p, e);
}

template <ErrorCode (pgsql::Engine::*Getter)(int32_t, int32_t, int32_t&)>
void fieldLong(PA_PluginParameters p) {
    int32_t v = 0;
    const ErrorCode e = (engine().*Getter)(L(p, 1), L(p, 2), v);
    PA_SetLongParameter(p, 3, v);
    PA_ReturnLong(p, e);
}

template <ErrorCode (pgsql::Engine::*Getter)(int32_t, int32_t, int32_t, int32_t&)>
void cellLong(PA_PluginParameters p) {
    int32_t v = 0;
    const ErrorCode e = (engine().*Getter)(L(p, 1), L(p, 2), L(p, 3), v);
    PA_SetLongParameter(p, 4, v);
    PA_ReturnLong(p, e);
}

void PGSQL_GetFieldCount(PA_PluginParameters p) { resultLong<&pgsql::Engine::getFieldCount>(p); }
void PGSQL_GetRowCount(PA_PluginParameters p) { resultLong<&pgsql::Engine::getRowCount>(p); }
void PGSQL_IsBinaryTuples(PA_PluginParameters p) { resultLong<&pgsql::Engine::isBinaryTuples>(p); }

void PGSQL_GetFieldName(PA_PluginParameters p) {
    std::string v;
    const ErrorCode e = engine().getFieldName(L(p, 1), L(p, 2), v);
    PA_ReturnLong(p, textOut(p, 3, v, e));
}

void PGSQL_GetFieldIndex(PA_PluginParameters p) {
    std::string name;
    int32_t v = -1;
    ErrorCode e = pgsql::kUnicode;
    const int32_t res = L(p, 1);
    if (fourd::getText(p, 2, name)) e = engine().getFieldIndex(res, name, v);
    PA_SetLongParameter(p, 3, v);
    PA_ReturnLong(p, e);
}

void PGSQL_GetFieldType(PA_PluginParameters p) { fieldLong<&pgsql::Engine::getFieldType>(p); }
void PGSQL_GetFieldMod(PA_PluginParameters p) { fieldLong<&pgsql::Engine::getFieldMod>(p); }
void PGSQL_GetFieldSize(PA_PluginParameters p) { fieldLong<&pgsql::Engine::getFieldSize>(p); }
void PGSQL_IsFieldDataNull(PA_PluginParameters p) { cellLong<&pgsql::Engine::isFieldDataNull>(p); }
void PGSQL_GetFieldLength(PA_PluginParameters p) { cellLong<&pgsql::Engine::getFieldLength>(p); }

// ---------------------------------------------------------------- values

void cellText(PA_PluginParameters p) {
    std::string v;
    const ErrorCode e = engine().getTextValue(L(p, 1), L(p, 2), L(p, 3), v);
    PA_ReturnLong(p, textOut(p, 4, v, e));
}

void PGSQL_GetStringValue(PA_PluginParameters p) { cellText(p); }
void PGSQL_GetTextValue(PA_PluginParameters p) { cellText(p); }

void PGSQL_GetIntegerValue(PA_PluginParameters p) {
    int16_t v = 0;
    const ErrorCode e = engine().getIntegerValue(L(p, 1), L(p, 2), L(p, 3), v);
    PA_SetLongParameter(p, 4, v);
    PA_ReturnLong(p, e);
}

void PGSQL_GetLongintValue(PA_PluginParameters p) { cellLong<&pgsql::Engine::getLongintValue>(p); }
void PGSQL_GetBooleanValue(PA_PluginParameters p) { cellLong<&pgsql::Engine::getBooleanValue>(p); }

void PGSQL_GetRealValue(PA_PluginParameters p) {
    double v = 0.0;
    const ErrorCode e = engine().getRealValue(L(p, 1), L(p, 2), L(p, 3), v);
    PA_SetDoubleParameter(p, 4, v);
    PA_ReturnLong(p, e);
}

void PGSQL_GetDateValue(PA_PluginParameters p) {
    pgsql::Date4D d;
    const ErrorCode e = engine().getDateValue(L(p, 1), L(p, 2), L(p, 3), d);
    PA_SetDateParameter(p, 4, d.day, d.month, d.year);
    PA_ReturnLong(p, e);
}

void PGSQL_GetTimeValue(PA_PluginParameters p) {
    pgsql::Time4D t;
    const ErrorCode e = engine().getTimeValue(L(p, 1), L(p, 2), L(p, 3), t);
    PA_SetLongParameter(p, 4, t.hour);
    PA_SetLongParameter(p, 5, t.minute);
    PA_SetLongParameter(p, 6, t.second);
    PA_ReturnLong(p, e);
}

void PGSQL_GetOIDValue(PA_PluginParameters p) {
    int32_t v = 0;  // legacy order: resID; fieldIndex; rowIndex
    const ErrorCode e = engine().getOidValue(L(p, 1), L(p, 2), L(p, 3), v);
    PA_SetLongParameter(p, 4, v);
    PA_ReturnLong(p, e);
}

void PGSQL_GetByteaValue(PA_PluginParameters p) {
    std::vector<unsigned char> v;  // legacy order: resID; fieldIndex; rowIndex
    const ErrorCode e = engine().getByteaValue(L(p, 1), L(p, 2), L(p, 3), v);
    PA_ReturnLong(p, blobOut(p, 4, v, e));
}

void PGSQL_EscapeBytea(PA_PluginParameters p) {
    std::vector<unsigned char> in, out;
    fourd::getBlob(p, 1, in);
    const ErrorCode e = pgsql::Engine::escapeBytea(in.data(), in.size(), out);
    blobOut(p, 2, out, e);
}

void PGSQL_UnescapeBytea(PA_PluginParameters p) {
    std::vector<unsigned char> in, out;
    fourd::getBlob(p, 1, in);
    const ErrorCode e = pgsql::Engine::unescapeBytea(in.data(), in.size(), out);
    blobOut(p, 2, out, e);
}

// ---------------------------------------------------------------- large objects

void PGSQL_CreateLOB(PA_PluginParameters p) { PA_ReturnLong(p, engine().createLob(L(p, 1), L(p, 2))); }

void PGSQL_ImportLOB(PA_PluginParameters p) {
    std::string path;
    int32_t oid = 0;
    ErrorCode e = pgsql::kUnicode;
    const int32_t conn = L(p, 1);
    if (fourd::getText(p, 2, path)) e = engine().importLob(conn, path, oid);
    PA_SetLongParameter(p, 3, oid);
    PA_ReturnLong(p, e);
}

void PGSQL_ExportLOB(PA_PluginParameters p) {
    std::string path;
    ErrorCode e = pgsql::kUnicode;
    const int32_t conn = L(p, 1);
    if (fourd::getText(p, 2, path)) e = engine().exportLob(conn, path, L(p, 3));
    PA_ReturnLong(p, e);
}

void PGSQL_GetLOBData(PA_PluginParameters p) {
    std::vector<unsigned char> v;
    const ErrorCode e = engine().getLobData(L(p, 1), L(p, 2), v);
    PA_ReturnLong(p, blobOut(p, 3, v, e));
}

void PGSQL_SetLOBData(PA_PluginParameters p) {
    std::vector<unsigned char> v;
    fourd::getBlob(p, 3, v);
    PA_ReturnLong(p, engine().setLobData(L(p, 1), L(p, 2), v.data(), v.size()));
}

void PGSQL_RemoveLOB(PA_PluginParameters p) { PA_ReturnLong(p, engine().removeLob(L(p, 1), L(p, 2))); }

// ---------------------------------------------------------------- bulk

// PGSQL_GetValues(resID; fieldIndex; array; startRow; rowCount)
// Success: the array holds exactly the transferred rows (elements 1..n),
// startRow is the first row transferred, rowCount the number transferred.
// Failure: the array is left untouched, startRow is set to -1 and rowCount
// to 0. A startRow at or past the end is not an error (rowCount = 0).
void PGSQL_GetValues(PA_PluginParameters p) {
    const int32_t res = L(p, 1);
    const int32_t field = L(p, 2);
    PA_Variable arr = PA_GetVariableParameter(p, 3);
    int32_t start = L(p, 4);
    int32_t count = L(p, 5);

    auto fail = [&]() {
        PA_SetLongParameter(p, 4, -1);
        PA_SetLongParameter(p, 5, 0);
    };

    pgsql::ColumnKind kind;
    switch (PA_GetVariableKind(arr)) {
        case eVK_ArrayInteger: kind = pgsql::ColumnKind::Integer; break;
        case eVK_ArrayLongint: kind = pgsql::ColumnKind::Longint; break;
        case eVK_ArrayReal: kind = pgsql::ColumnKind::Real; break;
        case eVK_ArrayDate: kind = pgsql::ColumnKind::Date; break;
        case eVK_ArrayUnicode: kind = pgsql::ColumnKind::Text; break;
        case eVK_ArrayBoolean: kind = pgsql::ColumnKind::Boolean; break;
        default: fail(); return;
    }

    pgsql::BulkColumn col;
    if (engine().getValues(res, field, kind, start, count, col) != pgsql::kOK) {
        fail();
        return;
    }
    // Convert text before touching the array, so a failure leaves it intact.
    std::vector<std::u16string> texts;
    if (kind == pgsql::ColumnKind::Text) {
        texts.resize(col.texts.size());
        for (size_t i = 0; i < texts.size(); ++i) {
            if (!fourd::toUnichars(col.texts[i], texts[i], false)) {
                fail();
                return;
            }
        }
    }
    const PA_long32 n = static_cast<PA_long32>(col.size());
    PA_ResizeArray(&arr, n);
    if (PA_GetArrayNbElements(arr) != n) {
        PA_SetVariableParameter(p, 3, arr, 0);
        fail();
        return;
    }
    for (PA_long32 i = 0; i < n; ++i) {
        const PA_long32 el = i + 1;  // element 0 is never written
        switch (kind) {
            case pgsql::ColumnKind::Integer: PA_SetIntegerInArray(arr, el, col.integers[i]); break;
            case pgsql::ColumnKind::Longint: PA_SetLongintInArray(arr, el, col.longints[i]); break;
            case pgsql::ColumnKind::Real: PA_SetRealInArray(arr, el, col.reals[i]); break;
            case pgsql::ColumnKind::Date: {
                const pgsql::Date4D& d = col.dates[i];
                PA_SetDateInArray(arr, el, d.day, d.month, d.year);
                break;
            }
            case pgsql::ColumnKind::Text: {
                PA_Unistring u = PA_CreateUnistring(
                    reinterpret_cast<PA_Unichar*>(const_cast<char16_t*>(texts[i].c_str())));
                PA_SetStringInArray(arr, el, &u);  // the array takes ownership
                break;
            }
            case pgsql::ColumnKind::Boolean: PA_SetBooleanInArray(arr, el, col.booleans[i] ? 1 : 0); break;
        }
    }
    PA_SetVariableParameter(p, 3, arr, 0);
    PA_SetLongParameter(p, 4, start);
    PA_SetLongParameter(p, 5, count);
}

// ---------------------------------------------------------------- registration

// The original serial validation is proprietary and undocumented; it is not
// reproduced. This replacement is not license-locked: always "valid".
void PGSQL_Register(PA_PluginParameters p) { PA_ReturnLong(p, pgsql::kRegisterValid); }

void dispatch(PA_long32 selector, PA_PluginParameters params) {
    using namespace pgsql_plugin;
    if (selector < 1 || static_cast<size_t>(selector) > kCommandCount) return;
    const CommandEntry& cmd = kCommands[selector - 1];
    try {
        cmd.handler(params);
    } catch (const std::bad_alloc&) {
        switch (cmd.returns) {
            case ReturnKind::ErrorCode: PA_ReturnLong(params, pgsql::kOutOfMemory); break;
            case ReturnKind::Handle: PA_ReturnLong(params, 0); break;
            case ReturnKind::Text: fourd::returnText(params, std::string(), true); break;
            case ReturnKind::None: break;
        }
    } catch (...) {
        switch (cmd.returns) {
            case ReturnKind::ErrorCode: PA_ReturnLong(params, pgsql::kInternal); break;
            case ReturnKind::Handle: PA_ReturnLong(params, 0); break;
            case ReturnKind::Text: fourd::returnText(params, std::string(), true); break;
            case ReturnKind::None: break;
        }
    }
}

}  // namespace

namespace pgsql_plugin {

#define PGSQL_CMD(name, kind) {#name, name, ReturnKind::kind}

// Order == manifest.json order == selector - 1. Never reorder after release.
const CommandEntry kCommands[] = {
    PGSQL_CMD(PGSQL_Connect, Handle),
    PGSQL_CMD(PGSQL_Close, None),
    PGSQL_CMD(PGSQL_ResetConn, None),
    PGSQL_CMD(PGSQL_GetDbName, ErrorCode),
    PGSQL_CMD(PGSQL_GetUserName, ErrorCode),
    PGSQL_CMD(PGSQL_GetPassword, ErrorCode),
    PGSQL_CMD(PGSQL_GetHostname, ErrorCode),
    PGSQL_CMD(PGSQL_GetPortNum, ErrorCode),
    PGSQL_CMD(PGSQL_GetOptions, ErrorCode),
    PGSQL_CMD(PGSQL_GetConnStatus, ErrorCode),
    PGSQL_CMD(PGSQL_GetLastConnError, Text),
    PGSQL_CMD(PGSQL_Execute, Handle),
    PGSQL_CMD(PGSQL_ExecuteWithBlob, Handle),
    PGSQL_CMD(PGSQL_CloseResult, None),
    PGSQL_CMD(PGSQL_GetAffectedRows, ErrorCode),
    PGSQL_CMD(PGSQL_GetLastCmdStatus, ErrorCode),
    PGSQL_CMD(PGSQL_GetResultStatus, ErrorCode),
    PGSQL_CMD(PGSQL_GetResultErrorMess, ErrorCode),
    PGSQL_CMD(PGSQL_GetFieldCount, ErrorCode),
    PGSQL_CMD(PGSQL_GetFieldName, ErrorCode),
    PGSQL_CMD(PGSQL_GetRowCount, ErrorCode),
    PGSQL_CMD(PGSQL_GetFieldIndex, ErrorCode),
    PGSQL_CMD(PGSQL_GetFieldType, ErrorCode),
    PGSQL_CMD(PGSQL_GetFieldMod, ErrorCode),
    PGSQL_CMD(PGSQL_GetFieldSize, ErrorCode),
    PGSQL_CMD(PGSQL_IsBinaryTuples, ErrorCode),
    PGSQL_CMD(PGSQL_IsFieldDataNull, ErrorCode),
    PGSQL_CMD(PGSQL_GetFieldLength, ErrorCode),
    PGSQL_CMD(PGSQL_GetStringValue, ErrorCode),
    PGSQL_CMD(PGSQL_GetIntegerValue, ErrorCode),
    PGSQL_CMD(PGSQL_GetLongintValue, ErrorCode),
    PGSQL_CMD(PGSQL_GetRealValue, ErrorCode),
    PGSQL_CMD(PGSQL_GetDateValue, ErrorCode),
    PGSQL_CMD(PGSQL_GetTimeValue, ErrorCode),
    PGSQL_CMD(PGSQL_GetTextValue, ErrorCode),
    PGSQL_CMD(PGSQL_GetBooleanValue, ErrorCode),
    PGSQL_CMD(PGSQL_GetOIDValue, ErrorCode),
    PGSQL_CMD(PGSQL_GetByteaValue, ErrorCode),
    PGSQL_CMD(PGSQL_EscapeBytea, None),
    PGSQL_CMD(PGSQL_UnescapeBytea, None),
    PGSQL_CMD(PGSQL_CreateLOB, Handle),
    PGSQL_CMD(PGSQL_ImportLOB, ErrorCode),
    PGSQL_CMD(PGSQL_ExportLOB, ErrorCode),
    PGSQL_CMD(PGSQL_GetLOBData, ErrorCode),
    PGSQL_CMD(PGSQL_SetLOBData, ErrorCode),
    PGSQL_CMD(PGSQL_RemoveLOB, ErrorCode),
    PGSQL_CMD(PGSQL_GetValues, None),
    PGSQL_CMD(PGSQL_Register, ErrorCode),
};

#undef PGSQL_CMD

const size_t kCommandCount = sizeof(kCommands) / sizeof(kCommands[0]);

}  // namespace pgsql_plugin

void PluginMain(PA_long32 selector, PA_PluginParameters params) {
    if (selector > 0) {
        dispatch(selector, params);
        return;
    }
    try {
        if (selector == kDeinitPlugin || selector == kServerDeinitPlugin) {
            pgsql::Engine::instance().closeAll();
        } else if (selector == kCloseProcess) {
            pgsql::Engine::instance().forgetContext(context());
        }
    } catch (...) {
        // Never let an exception reach 4D.
    }
}
