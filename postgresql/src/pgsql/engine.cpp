#include "engine.h"

#include <libpq-fe.h>
#include <libpq/libpq-fs.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

#include "../core/file_io.h"
#include "../core/utf.h"

namespace pgsql {

struct Connection {
    std::mutex mutex;  // serializes every libpq call on `conn`
    PGconn* conn = nullptr;
    std::string lastError;  // plug-in level diagnostic of the last failed operation
    ~Connection() {
        if (conn) PQfinish(conn);
    }
};

struct Result {
    PGresult* res = nullptr;  // immutable after creation; safe for concurrent reads
    int32_t connId = 0;
    ~Result() {
        if (res) PQclear(res);
    }
};

size_t BulkColumn::size() const {
    switch (kind) {
        case ColumnKind::Integer: return integers.size();
        case ColumnKind::Longint: return longints.size();
        case ColumnKind::Real: return reals.size();
        case ColumnKind::Date: return dates.size();
        case ColumnKind::Text: return texts.size();
        case ColumnKind::Boolean: return booleans.size();
    }
    return 0;
}

namespace {

const char* nz(const char* s) { return s ? s : ""; }

bool unspecified(const std::string& s) {
    // The reference guide's example passes " " for unused parameters.
    for (char c : s) {
        if (c != ' ' && c != '\t') return false;
    }
    return true;
}

void discardNotice(void*, const char*) {}

const char* statusName(ExecStatusType st) {
    switch (st) {
        // The eight names documented by the reference guide, pinned here.
        case PGRES_EMPTY_QUERY: return "PGRES_EMPTY_QUERY";
        case PGRES_COMMAND_OK: return "PGRES_COMMAND_OK";
        case PGRES_TUPLES_OK: return "PGRES_TUPLES_OK";
        case PGRES_COPY_OUT: return "PGRES_COPY_OUT";
        case PGRES_COPY_IN: return "PGRES_COPY_IN";
        case PGRES_BAD_RESPONSE: return "PGRES_BAD_RESPONSE";
        case PGRES_NONFATAL_ERROR: return "PGRES_NONFATAL_ERROR";
        case PGRES_FATAL_ERROR: return "PGRES_FATAL_ERROR";
        default: {
            // Statuses added by newer libpq keep libpq's own name; anything
            // libpq does not know is reported as unknown, never as success.
            const char* name = PQresStatus(st);
            if (name && std::strncmp(name, "PGRES_", 6) == 0) return name;
            return "PGRES_UNKNOWN_STATUS";
        }
    }
}

bool ensureUtf8(PGconn* c) {
    if (std::strcmp(pg_encoding_to_char(PQclientEncoding(c)), "UTF8") == 0) return true;
    if (PQsetClientEncoding(c, "UTF8") != 0) return false;
    return std::strcmp(pg_encoding_to_char(PQclientEncoding(c)), "UTF8") == 0;
}

// Transaction handling for Large Object descriptors (lo_open .. lo_close),
// which are only valid inside a transaction block. If the caller already has
// a transaction open, it is used and never committed by the plug-in. If the
// connection is idle, the plug-in opens its own block and commits it on
// success or rolls it back on failure, so no unrelated work is committed.
class LobTransaction {
public:
    explicit LobTransaction(PGconn* c) : c_(c) {}
    ~LobTransaction() {
        if (own_ && !done_) exec("ROLLBACK");
    }
    ErrorCode begin(std::string& err) {
        switch (PQtransactionStatus(c_)) {
            case PQTRANS_IDLE: {
                PGresult* r = PQexec(c_, "BEGIN");
                const bool ok = r && PQresultStatus(r) == PGRES_COMMAND_OK;
                if (!ok) err = PQerrorMessage(c_);
                if (r) PQclear(r);
                if (!ok) return kQueryFailure;
                own_ = true;
                return kOK;
            }
            case PQTRANS_INTRANS:
                return kOK;
            case PQTRANS_INERROR:
                err = "current transaction is aborted; roll it back before Large Object access";
                return kLargeObject;
            default:
                err = PQerrorMessage(c_);
                return kConnectionFailure;
        }
    }
    ErrorCode commit(std::string& err) {
        if (!own_) return kOK;
        done_ = true;
        PGresult* r = PQexec(c_, "COMMIT");
        // COMMIT of a failed block reports PGRES_COMMAND_OK with tag ROLLBACK.
        const bool ok = r && PQresultStatus(r) == PGRES_COMMAND_OK &&
                        std::strcmp(nz(PQcmdStatus(r)), "COMMIT") == 0;
        if (!ok) err = PQerrorMessage(c_);
        if (r) PQclear(r);
        return ok ? kOK : kQueryFailure;
    }

private:
    void exec(const char* sql) {
        PGresult* r = PQexec(c_, sql);
        if (r) PQclear(r);
    }
    PGconn* c_;
    bool own_ = false;
    bool done_ = false;
};

// The legacy API reports PGRES_COPY_OUT / PGRES_COPY_IN but has no command
// to stream COPY data. Leaving libpq in COPY state would make every later
// command on the connection fail, so the plug-in ends the COPY: outgoing
// data is read and discarded, incoming COPY is cancelled with an error. The
// result returned to 4D keeps its COPY status. See COMPATIBILITY.md.
void finishCopy(PGconn* c, ExecStatusType st) {
    if (st == PGRES_COPY_OUT) {
        char* buf = nullptr;
        while (PQgetCopyData(c, &buf, 0) > 0) {
            PQfreemem(buf);
            buf = nullptr;
        }
    } else if (st == PGRES_COPY_IN) {
        PQputCopyEnd(c, "COPY FROM STDIN is not supported by 4D for PostgreSQL");
    } else {
        return;
    }
    while (PGresult* r = PQgetResult(c)) PQclear(r);
}

std::string connError(PGconn* c, const char* fallback) {
    std::string m = nz(PQerrorMessage(c));
    return m.empty() ? std::string(fallback) : m;
}

}  // namespace

Engine::Engine() = default;

Engine::~Engine() { closeAll(); }

Engine& Engine::instance() {
    static Engine engine;
    return engine;
}

std::shared_ptr<Connection> Engine::lockable(int32_t connId) const {
    return connections_.get(connId);
}

// ------------------------------------------------------------ connection

int32_t Engine::connect(const ConnectParams& p, int64_t contextId) {
    std::vector<const char*> keys, values;
    auto add = [&](const char* k, const std::string& v) {
        if (unspecified(v)) return;
        keys.push_back(k);
        values.push_back(v.c_str());
    };
    // Bound the connect wait unless the environment chooses a value. It is
    // placed before dbname so a conninfo string in `database` can override it.
    static const std::string kDefaultTimeout = "30";
    if (!std::getenv("PGCONNECT_TIMEOUT")) add("connect_timeout", kDefaultTimeout);
    // Like PQsetdbLogin: dbname may itself be a conninfo string or URI;
    // explicit, non-empty parameters that follow it take precedence.
    add("dbname", p.database);
    add("host", p.host);
    add("port", p.port);
    add("options", p.options);
    add("user", p.user);
    add("password", p.password);
    // tty is obsolete in libpq and ignored, as libpq itself has done since 7.4.
    static const std::string kUtf8 = "UTF8";
    static const std::string kAppName = "4D for PostgreSQL";
    add("client_encoding", kUtf8);
    add("fallback_application_name", kAppName);
    keys.push_back(nullptr);
    values.push_back(nullptr);

    auto fail = [&](const std::string& message) {
        std::lock_guard<std::mutex> lock(contextMutex_);
        connectErrors_[contextId] = message;
        return 0;
    };

    PGconn* c = PQconnectdbParams(keys.data(), values.data(), 1);
    if (!c) return fail("out of memory while allocating the connection");
    if (PQstatus(c) != CONNECTION_OK) {
        const std::string message = connError(c, "connection failed");
        PQfinish(c);
        return fail(message);
    }
    if (!ensureUtf8(c)) {
        PQfinish(c);
        return fail("the server does not accept UTF8 as client encoding");
    }
    PQsetNoticeProcessor(c, discardNotice, nullptr);

    auto entry = std::make_shared<Connection>();
    entry->conn = c;
    const int32_t id = connections_.add(entry);
    if (id == 0) return fail("too many open connections");
    {
        std::lock_guard<std::mutex> lock(contextMutex_);
        connectErrors_.erase(contextId);
    }
    return id;
}

void Engine::invalidateResultsOf(int32_t connId) {
    results_.removeIf([connId](const Result& r) { return r.connId == connId; });
}

void Engine::close(int32_t connId) {
    auto e = connections_.remove(connId);
    if (!e) return;
    invalidateResultsOf(connId);
    std::lock_guard<std::mutex> lock(e->mutex);
    if (e->conn) {
        PQfinish(e->conn);
        e->conn = nullptr;
    }
}

void Engine::reset(int32_t connId) {
    auto e = lockable(connId);
    if (!e) return;
    invalidateResultsOf(connId);
    std::lock_guard<std::mutex> lock(e->mutex);
    if (!e->conn) return;
    e->lastError.clear();
    PQreset(e->conn);
    if (PQstatus(e->conn) != CONNECTION_OK) {
        e->lastError = connError(e->conn, "reset failed");
        return;
    }
    if (!ensureUtf8(e->conn)) e->lastError = "the server does not accept UTF8 as client encoding";
}

namespace {
template <class F>
ErrorCode withConnection(const std::shared_ptr<Connection>& e, F f) {
    if (!e) return kInvalidConnection;
    std::lock_guard<std::mutex> lock(e->mutex);
    if (!e->conn) return kInvalidConnection;
    return f(*e);
}
}  // namespace

ErrorCode Engine::getDbName(int32_t id, std::string& out) {
    out.clear();
    return withConnection(lockable(id), [&](Connection& c) { out = nz(PQdb(c.conn)); return kOK; });
}

ErrorCode Engine::getUserName(int32_t id, std::string& out) {
    out.clear();
    return withConnection(lockable(id), [&](Connection& c) { out = nz(PQuser(c.conn)); return kOK; });
}

ErrorCode Engine::getPassword(int32_t id, std::string& out) {
    out.clear();
    return withConnection(lockable(id), [&](Connection& c) {
#if defined(PGSQL_EXPOSE_PASSWORD) && PGSQL_EXPOSE_PASSWORD
        out = nz(PQpass(c.conn));
        return kOK;
#else
        (void)c;
        return kUnsupported;  // see SECURITY.md and COMPATIBILITY.md
#endif
    });
}

ErrorCode Engine::getHostname(int32_t id, std::string& out) {
    out.clear();
    return withConnection(lockable(id), [&](Connection& c) { out = nz(PQhost(c.conn)); return kOK; });
}

ErrorCode Engine::getPortNum(int32_t id, int32_t& out) {
    out = 0;
    return withConnection(lockable(id), [&](Connection& c) {
        const char* port = nz(PQport(c.conn));
        int64_t v = 0;
        if (*port == '\0') {
            out = 5432;  // libpq's compiled-in default (DEF_PGPORT)
            return kOK;
        }
        const ErrorCode e = parseInt64(port, std::strlen(port), v);
        if (e != kOK) return kConversion;
        if (v < 0 || v > 65535) return kOverflow;
        out = static_cast<int32_t>(v);
        return kOK;
    });
}

ErrorCode Engine::getOptions(int32_t id, std::string& out) {
    out.clear();
    return withConnection(lockable(id), [&](Connection& c) { out = nz(PQoptions(c.conn)); return kOK; });
}

int32_t Engine::getConnStatus(int32_t id) {
    int32_t status = CONNECTION_BAD;
    withConnection(lockable(id), [&](Connection& c) {
        status = static_cast<int32_t>(PQstatus(c.conn));
        return kOK;
    });
    return status;
}

std::string Engine::getLastConnError(int32_t connId, int64_t contextId) {
    if (connId == 0) {
        std::lock_guard<std::mutex> lock(contextMutex_);
        auto it = connectErrors_.find(contextId);
        return it == connectErrors_.end() ? std::string() : it->second;
    }
    std::string out;
    const ErrorCode e = withConnection(lockable(connId), [&](Connection& c) {
        out = c.lastError.empty() ? std::string(nz(PQerrorMessage(c.conn))) : c.lastError;
        return kOK;
    });
    if (e == kInvalidConnection) out = "invalid connection ID";
    return out;
}

// ------------------------------------------------------------- execution

int32_t Engine::execute(int32_t connId, const std::string& sql) {
    int32_t id = 0;
    withConnection(lockable(connId), [&](Connection& c) {
        c.lastError.clear();
        if (sql.find('\0') != std::string::npos) {
            c.lastError = "query text contains a NUL character";
            return kInvalidArgument;
        }
        PGresult* r = PQexec(c.conn, sql.c_str());
        if (!r) {
            c.lastError = connError(c.conn, "out of memory");
            return kOutOfMemory;
        }
        finishCopy(c.conn, PQresultStatus(r));
        auto entry = std::make_shared<Result>();
        entry->res = r;
        entry->connId = connId;
        id = results_.add(entry);
        if (id == 0) c.lastError = "too many open results";
        return kOK;
    });
    return id;
}

int32_t Engine::executeBytes(int32_t connId, const unsigned char* data, size_t length) {
    const char* p = reinterpret_cast<const char*>(data);
    size_t n = length;
    if (n >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {  // UTF-8 BOM
        p += 3;
        n -= 3;
    }
    while (n > 0 && p[n - 1] == '\0') --n;  // C-string terminator(s)
    const char* problem = nullptr;
    if (n > 0 && std::memchr(p, '\0', n)) problem = "query BLOB contains an embedded NUL byte";
    else if (!isValidUtf8(p, n)) problem = "query BLOB is not valid UTF-8";
    if (problem) {
        withConnection(lockable(connId), [&](Connection& c) {
            c.lastError = problem;
            return kOK;
        });
        return 0;
    }
    return execute(connId, std::string(p, n));
}

void Engine::closeResult(int32_t resId) { results_.remove(resId); }

namespace {
template <class F>
ErrorCode withResult(const std::shared_ptr<Result>& r, F f) {
    if (!r) return kInvalidResult;
    return f(r->res);
}
ErrorCode checkField(const PGresult* r, int32_t field) {
    return (field >= 0 && field < PQnfields(r)) ? kOK : kInvalidField;
}
ErrorCode checkCell(const PGresult* r, int32_t row, int32_t field) {
    if (row < 0 || row >= PQntuples(r)) return kInvalidRow;
    return checkField(r, field);
}
}  // namespace

ErrorCode Engine::getAffectedRows(int32_t resId, int32_t& out) {
    out = 0;
    return withResult(results_.get(resId), [&](PGresult* r) {
        const char* t = nz(PQcmdTuples(r));
        if (*t == '\0') return kOK;  // not applicable to this command
        int64_t v = 0;
        const ErrorCode e = parseInt64(t, std::strlen(t), v);
        if (e != kOK) return e;
        if (v > std::numeric_limits<int32_t>::max()) return kOverflow;
        out = static_cast<int32_t>(v);
        return kOK;
    });
}

ErrorCode Engine::getLastCmdStatus(int32_t resId, std::string& out) {
    out.clear();
    return withResult(results_.get(resId), [&](PGresult* r) { out = nz(PQcmdStatus(r)); return kOK; });
}

ErrorCode Engine::getResultStatus(int32_t resId, std::string& out) {
    out.clear();
    return withResult(results_.get(resId),
                      [&](PGresult* r) { out = statusName(PQresultStatus(r)); return kOK; });
}

ErrorCode Engine::getResultErrorMessage(int32_t resId, std::string& out) {
    out.clear();
    return withResult(results_.get(resId),
                      [&](PGresult* r) { out = nz(PQresultErrorMessage(r)); return kOK; });
}

// -------------------------------------------------------------- metadata

ErrorCode Engine::getFieldCount(int32_t resId, int32_t& out) {
    out = 0;
    return withResult(results_.get(resId), [&](PGresult* r) { out = PQnfields(r); return kOK; });
}

ErrorCode Engine::getFieldName(int32_t resId, int32_t field, std::string& out) {
    out.clear();
    return withResult(results_.get(resId), [&](PGresult* r) {
        const ErrorCode e = checkField(r, field);
        if (e == kOK) out = nz(PQfname(r, field));
        return e;
    });
}

ErrorCode Engine::getRowCount(int32_t resId, int32_t& out) {
    out = 0;
    return withResult(results_.get(resId), [&](PGresult* r) { out = PQntuples(r); return kOK; });
}

ErrorCode Engine::getFieldIndex(int32_t resId, const std::string& name, int32_t& out) {
    out = -1;
    return withResult(results_.get(resId), [&](PGresult* r) {
        if (name.find('\0') != std::string::npos) return kInvalidArgument;
        out = PQfnumber(r, name.c_str());
        return out >= 0 ? kOK : kInvalidField;
    });
}

ErrorCode Engine::getFieldType(int32_t resId, int32_t field, int32_t& out) {
    out = 0;
    return withResult(results_.get(resId), [&](PGresult* r) {
        const ErrorCode e = checkField(r, field);
        if (e == kOK) out = oidToLongint(PQftype(r, field));
        return e;
    });
}

ErrorCode Engine::getFieldMod(int32_t resId, int32_t field, int32_t& out) {
    out = 0;
    return withResult(results_.get(resId), [&](PGresult* r) {
        const ErrorCode e = checkField(r, field);
        if (e == kOK) out = PQfmod(r, field);
        return e;
    });
}

ErrorCode Engine::getFieldSize(int32_t resId, int32_t field, int32_t& out) {
    out = 0;
    return withResult(results_.get(resId), [&](PGresult* r) {
        const ErrorCode e = checkField(r, field);
        if (e == kOK) out = PQfsize(r, field);
        return e;
    });
}

ErrorCode Engine::isBinaryTuples(int32_t resId, int32_t& out) {
    out = 0;
    return withResult(results_.get(resId), [&](PGresult* r) {
        out = PQbinaryTuples(r) ? 1 : 0;
        return kOK;
    });
}

ErrorCode Engine::isFieldDataNull(int32_t resId, int32_t row, int32_t field, int32_t& out) {
    out = 0;
    return withResult(results_.get(resId), [&](PGresult* r) {
        const ErrorCode e = checkCell(r, row, field);
        if (e == kOK) out = PQgetisnull(r, row, field) ? 1 : 0;
        return e;
    });
}

ErrorCode Engine::getFieldLength(int32_t resId, int32_t row, int32_t field, int32_t& out) {
    out = 0;
    return withResult(results_.get(resId), [&](PGresult* r) {
        const ErrorCode e = checkCell(r, row, field);
        if (e == kOK) out = PQgetlength(r, row, field);
        return e;
    });
}

// ---------------------------------------------------------------- values

ErrorCode Engine::cell(int32_t resId, int32_t row, int32_t field, std::shared_ptr<Result>& res,
                       Cell& out, bool& isNull) const {
    isNull = false;
    res = results_.get(resId);
    if (!res) return kInvalidResult;
    const PGresult* r = res->res;
    const ErrorCode e = checkCell(r, row, field);
    if (e != kOK) return e;
    isNull = PQgetisnull(r, row, field) != 0;
    out.data = PQgetvalue(r, row, field);
    out.length = static_cast<size_t>(PQgetlength(r, row, field));
    out.format = PQfformat(r, field);
    out.typeOid = PQftype(r, field);
    return kOK;
}

#define PGSQL_CELL_OR_RETURN()                                  \
    std::shared_ptr<Result> holder;                             \
    Cell c;                                                     \
    bool isNull = false;                                        \
    {                                                           \
        const ErrorCode ce = cell(resId, row, field, holder, c, isNull); \
        if (ce != kOK) return ce;                               \
        if (isNull) return kNullValue;                          \
    }

ErrorCode Engine::getTextValue(int32_t resId, int32_t row, int32_t field, std::string& out) {
    out.clear();
    PGSQL_CELL_OR_RETURN();
    return toText(c, out);
}

ErrorCode Engine::getIntegerValue(int32_t resId, int32_t row, int32_t field, int16_t& out) {
    out = 0;
    PGSQL_CELL_OR_RETURN();
    return toInt16(c, out);
}

ErrorCode Engine::getLongintValue(int32_t resId, int32_t row, int32_t field, int32_t& out) {
    out = 0;
    PGSQL_CELL_OR_RETURN();
    return toInt32(c, out);
}

ErrorCode Engine::getRealValue(int32_t resId, int32_t row, int32_t field, double& out) {
    out = 0.0;
    PGSQL_CELL_OR_RETURN();
    return toReal(c, out);
}

ErrorCode Engine::getDateValue(int32_t resId, int32_t row, int32_t field, Date4D& out) {
    out = Date4D{};
    PGSQL_CELL_OR_RETURN();
    return toDate(c, out);
}

ErrorCode Engine::getTimeValue(int32_t resId, int32_t row, int32_t field, Time4D& out) {
    out = Time4D{};
    PGSQL_CELL_OR_RETURN();
    return toTime(c, out);
}

ErrorCode Engine::getBooleanValue(int32_t resId, int32_t row, int32_t field, int32_t& out) {
    out = 0;
    PGSQL_CELL_OR_RETURN();
    bool b = false;
    const ErrorCode e = toBoolean(c, b);
    if (e == kOK) out = b ? 1 : 0;
    return e;
}

ErrorCode Engine::getOidValue(int32_t resId, int32_t field, int32_t row, int32_t& out) {
    out = 0;
    PGSQL_CELL_OR_RETURN();
    uint32_t v = 0;
    const ErrorCode e = toOid(c, v);
    if (e == kOK) out = oidToLongint(v);
    return e;
}

ErrorCode Engine::getByteaValue(int32_t resId, int32_t field, int32_t row,
                                std::vector<unsigned char>& out) {
    out.clear();
    PGSQL_CELL_OR_RETURN();
    if (c.format == 1) {  // binary format: the bytes are the value
        out.assign(c.data, c.data + c.length);
        return kOK;
    }
    size_t n = 0;
    unsigned char* raw = PQunescapeBytea(reinterpret_cast<const unsigned char*>(c.data), &n);
    if (!raw) return kBytea;
    out.assign(raw, raw + n);
    PQfreemem(raw);
    return kOK;
}

#undef PGSQL_CELL_OR_RETURN

// Always the hex format ("\x" + two lowercase hex digits per byte), the
// form PQescapeByteaConn produces for PostgreSQL 9.0+ servers. PQescapeBytea
// (no connection) is not used: its output depends on libpq's process-wide
// standard_conforming_strings state, i.e. on whichever connection was opened
// last, so the same BLOB could escape differently from call to call.
ErrorCode Engine::escapeBytea(const unsigned char* data, size_t length,
                              std::vector<unsigned char>& out) {
    out.clear();
    static const char kDigits[] = "0123456789abcdef";
    if (length > (std::numeric_limits<size_t>::max() - 2) / 2) return kOverflow;
    out.reserve(2 + 2 * length);
    out.push_back('\\');
    out.push_back('x');
    for (size_t i = 0; i < length; ++i) {
        out.push_back(static_cast<unsigned char>(kDigits[data[i] >> 4]));
        out.push_back(static_cast<unsigned char>(kDigits[data[i] & 0x0F]));
    }
    return kOK;
}

ErrorCode Engine::unescapeBytea(const unsigned char* data, size_t length,
                                std::vector<unsigned char>& out) {
    out.clear();
    std::vector<unsigned char> input(data, data + length);
    while (!input.empty() && input.back() == 0) input.pop_back();  // tolerate a C terminator
    if (!input.empty() && std::memchr(input.data(), 0, input.size())) return kBytea;
    input.push_back(0);
    size_t n = 0;
    unsigned char* raw = PQunescapeBytea(input.data(), &n);
    if (!raw) return kBytea;
    out.assign(raw, raw + n);
    PQfreemem(raw);
    return kOK;
}

// --------------------------------------------------------- large objects

int32_t Engine::createLob(int32_t connId, int32_t mode) {
    int32_t result = 0;
    withConnection(lockable(connId), [&](Connection& c) {
        c.lastError.clear();
        int m;
        switch (mode) {
            case kLobReadWrite: m = INV_READ | INV_WRITE; break;
            case kLobReadOnly: m = INV_READ; break;
            case kLobWriteOnly: m = INV_WRITE; break;
            default:
                c.lastError = "invalid Large Object mode (expected 0, 1 or 2)";
                return kInvalidArgument;
        }
        const Oid o = lo_creat(c.conn, m);
        if (o == InvalidOid) {
            c.lastError = connError(c.conn, "lo_creat failed");
            return kLargeObject;
        }
        result = oidToLongint(o);
        return kOK;
    });
    return result;
}

ErrorCode Engine::importLob(int32_t connId, const std::string& path, int32_t& oidOut) {
    oidOut = 0;
    return withConnection(lockable(connId), [&](Connection& c) {
        c.lastError.clear();
        if (PQstatus(c.conn) != CONNECTION_OK) {
            c.lastError = connError(c.conn, "connection is not open");
            return kConnectionFailure;
        }
        File file;
        if (!file.open(path, "rb", c.lastError)) return path.empty() ? kInvalidArgument : kFileIO;
        LobTransaction txn(c.conn);
        ErrorCode e = txn.begin(c.lastError);
        if (e != kOK) return e;
        const Oid o = lo_create(c.conn, InvalidOid);
        if (o == InvalidOid) {
            c.lastError = connError(c.conn, "lo_create failed");
            return kLargeObject;
        }
        const int fd = lo_open(c.conn, o, INV_WRITE);
        if (fd < 0) {
            c.lastError = connError(c.conn, "lo_open failed");
            return kLargeObject;
        }
        std::vector<char> buffer(chunk_);
        for (;;) {
            bool readError = false;
            const size_t n = file.read(buffer.data(), buffer.size(), readError);
            if (readError) {
                c.lastError = "error while reading the file";
                return kFileIO;
            }
            if (n == 0) break;
            size_t off = 0;
            while (off < n) {
                const int w = lo_write(c.conn, fd, buffer.data() + off, n - off);
                if (w <= 0) {
                    c.lastError = connError(c.conn, "lo_write failed");
                    return kLargeObject;
                }
                off += static_cast<size_t>(w);
            }
        }
        if (lo_close(c.conn, fd) < 0) {
            c.lastError = connError(c.conn, "lo_close failed");
            return kLargeObject;
        }
        e = txn.commit(c.lastError);
        if (e != kOK) return e;
        oidOut = oidToLongint(o);
        return kOK;
    });
}

ErrorCode Engine::exportLob(int32_t connId, const std::string& path, int32_t oid) {
    return withConnection(lockable(connId), [&](Connection& c) {
        c.lastError.clear();
        if (path.empty()) {
            c.lastError = "invalid file path";
            return kInvalidArgument;
        }
        if (PQstatus(c.conn) != CONNECTION_OK) {
            c.lastError = connError(c.conn, "connection is not open");
            return kConnectionFailure;
        }
        LobTransaction txn(c.conn);
        ErrorCode e = txn.begin(c.lastError);
        if (e != kOK) return e;
        const int fd = lo_open(c.conn, longintToOid(oid), INV_READ);
        if (fd < 0) {
            c.lastError = connError(c.conn, "lo_open failed");
            return kLargeObject;
        }
        File file;  // opened only once the object is known to exist
        if (!file.open(path, "wb", c.lastError)) return kFileIO;
        auto abandon = [&](ErrorCode code) {
            file.close();
            removeFile(path);
            return code;
        };
        std::vector<char> buffer(chunk_);
        for (;;) {
            const int n = lo_read(c.conn, fd, buffer.data(), buffer.size());
            if (n < 0) {
                c.lastError = connError(c.conn, "lo_read failed");
                return abandon(kLargeObject);
            }
            if (n == 0) break;
            if (!file.write(buffer.data(), static_cast<size_t>(n))) {
                c.lastError = "error while writing the file";
                return abandon(kFileIO);
            }
        }
        if (!file.close()) {
            c.lastError = "error while closing the file";
            removeFile(path);
            return kFileIO;
        }
        if (lo_close(c.conn, fd) < 0) {
            c.lastError = connError(c.conn, "lo_close failed");
            return kLargeObject;
        }
        return txn.commit(c.lastError);
    });
}

ErrorCode Engine::getLobData(int32_t connId, int32_t oid, std::vector<unsigned char>& out) {
    out.clear();
    return withConnection(lockable(connId), [&](Connection& c) {
        c.lastError.clear();
        if (PQstatus(c.conn) != CONNECTION_OK) {
            c.lastError = connError(c.conn, "connection is not open");
            return kConnectionFailure;
        }
        LobTransaction txn(c.conn);
        ErrorCode e = txn.begin(c.lastError);
        if (e != kOK) return e;
        const int fd = lo_open(c.conn, longintToOid(oid), INV_READ);
        if (fd < 0) {
            c.lastError = connError(c.conn, "lo_open failed");
            return kLargeObject;
        }
        const pg_int64 size = lo_lseek64(c.conn, fd, 0, SEEK_END);
        if (size < 0 || lo_lseek64(c.conn, fd, 0, SEEK_SET) != 0) {
            c.lastError = connError(c.conn, "lo_lseek64 failed");
            return kLargeObject;
        }
        if (size > std::numeric_limits<int32_t>::max()) {
            c.lastError = "Large Object is larger than a 4D BLOB can hold (2 GB)";
            return kOverflow;
        }
        std::vector<unsigned char> data(static_cast<size_t>(size));
        size_t total = 0;
        while (total < data.size()) {
            const size_t want = std::min(chunk_, data.size() - total);
            const int n = lo_read(c.conn, fd, reinterpret_cast<char*>(data.data()) + total, want);
            if (n <= 0) {
                c.lastError = connError(c.conn, "lo_read failed");
                return kLargeObject;
            }
            total += static_cast<size_t>(n);
        }
        if (lo_close(c.conn, fd) < 0) {
            c.lastError = connError(c.conn, "lo_close failed");
            return kLargeObject;
        }
        e = txn.commit(c.lastError);
        if (e != kOK) return e;
        out.swap(data);
        return kOK;
    });
}

ErrorCode Engine::setLobData(int32_t connId, int32_t oid, const unsigned char* data, size_t length) {
    return withConnection(lockable(connId), [&](Connection& c) {
        c.lastError.clear();
        if (PQstatus(c.conn) != CONNECTION_OK) {
            c.lastError = connError(c.conn, "connection is not open");
            return kConnectionFailure;
        }
        LobTransaction txn(c.conn);
        ErrorCode e = txn.begin(c.lastError);
        if (e != kOK) return e;
        const int fd = lo_open(c.conn, longintToOid(oid), INV_WRITE);
        if (fd < 0) {
            c.lastError = connError(c.conn, "lo_open failed");
            return kLargeObject;
        }
        // The BLOB replaces the whole content of the object.
        if (lo_truncate64(c.conn, fd, 0) < 0) {
            c.lastError = connError(c.conn, "lo_truncate64 failed");
            return kLargeObject;
        }
        size_t off = 0;
        while (off < length) {
            const size_t want = std::min(chunk_, length - off);
            const int w = lo_write(c.conn, fd, reinterpret_cast<const char*>(data) + off, want);
            if (w <= 0) {
                c.lastError = connError(c.conn, "lo_write failed");
                return kLargeObject;
            }
            off += static_cast<size_t>(w);
        }
        if (lo_close(c.conn, fd) < 0) {
            c.lastError = connError(c.conn, "lo_close failed");
            return kLargeObject;
        }
        return txn.commit(c.lastError);
    });
}

ErrorCode Engine::removeLob(int32_t connId, int32_t oid) {
    return withConnection(lockable(connId), [&](Connection& c) {
        c.lastError.clear();
        if (lo_unlink(c.conn, longintToOid(oid)) < 0) {
            c.lastError = connError(c.conn, "lo_unlink failed");
            return kLargeObject;
        }
        return kOK;
    });
}

// ------------------------------------------------------------------ bulk

ErrorCode Engine::getValues(int32_t resId, int32_t field, ColumnKind kind, int32_t& startRow,
                            int32_t& rowCount, BulkColumn& out) {
    out = BulkColumn{};
    out.kind = kind;
    auto holder = results_.get(resId);
    if (!holder) return kInvalidResult;
    const PGresult* r = holder->res;
    ErrorCode e = checkField(r, field);
    if (e != kOK) return e;
    if (startRow < 0) return kInvalidRow;
    const int32_t total = PQntuples(r);
    if (startRow >= total) {
        rowCount = 0;  // nothing left: an empty, successful transfer
        return kOK;
    }
    const int32_t available = total - startRow;
    const int32_t n = (rowCount <= 0 || rowCount > available) ? available : rowCount;

    Cell c;
    c.format = PQfformat(r, field);
    c.typeOid = PQftype(r, field);
    auto reserve = [&](auto& v) { v.reserve(static_cast<size_t>(n)); };
    switch (kind) {
        case ColumnKind::Integer: reserve(out.integers); break;
        case ColumnKind::Longint: reserve(out.longints); break;
        case ColumnKind::Real: reserve(out.reals); break;
        case ColumnKind::Date: reserve(out.dates); break;
        case ColumnKind::Text: reserve(out.texts); break;
        case ColumnKind::Boolean: reserve(out.booleans); break;
    }
    for (int32_t i = 0; i < n; ++i) {
        const int row = startRow + i;
        // NULL becomes the element type's empty value (documented policy).
        const bool isNull = PQgetisnull(r, row, field) != 0;
        c.data = PQgetvalue(r, row, field);
        c.length = static_cast<size_t>(PQgetlength(r, row, field));
        switch (kind) {
            case ColumnKind::Integer: {
                int16_t v = 0;
                if (!isNull && (e = toInt16(c, v)) != kOK) return e;
                out.integers.push_back(v);
                break;
            }
            case ColumnKind::Longint: {
                int32_t v = 0;
                if (!isNull && (e = toInt32(c, v)) != kOK) return e;
                out.longints.push_back(v);
                break;
            }
            case ColumnKind::Real: {
                double v = 0.0;
                if (!isNull && (e = toReal(c, v)) != kOK) return e;
                out.reals.push_back(v);
                break;
            }
            case ColumnKind::Date: {
                Date4D v;
                if (!isNull && (e = toDate(c, v)) != kOK) return e;
                out.dates.push_back(v);
                break;
            }
            case ColumnKind::Text: {
                std::string v;
                if (!isNull && (e = toText(c, v)) != kOK) return e;
                out.texts.push_back(std::move(v));
                break;
            }
            case ColumnKind::Boolean: {
                bool v = false;
                if (!isNull && (e = toBoolean(c, v)) != kOK) return e;
                out.booleans.push_back(v ? 1 : 0);
                break;
            }
        }
    }
    rowCount = n;
    return kOK;
}

// ------------------------------------------------------------- lifecycle

void Engine::closeAll() {
    results_.clear();
    for (auto& e : connections_.clear()) {
        std::lock_guard<std::mutex> lock(e->mutex);
        if (e->conn) {
            PQfinish(e->conn);
            e->conn = nullptr;
        }
    }
    std::lock_guard<std::mutex> lock(contextMutex_);
    connectErrors_.clear();
}

void Engine::forgetContext(int64_t contextId) {
    std::lock_guard<std::mutex> lock(contextMutex_);
    connectErrors_.erase(contextId);
}

void Engine::setConnectError(int64_t contextId, const std::string& message) {
    std::lock_guard<std::mutex> lock(contextMutex_);
    connectErrors_[contextId] = message;
}

size_t Engine::connectionCount() const { return connections_.size(); }
size_t Engine::resultCount() const { return results_.size(); }

}  // namespace pgsql
