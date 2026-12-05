// Compatibility facade: the semantics of every documented PGSQL_* command,
// implemented on libpq, with no dependency on the 4D SDK.
//
// Text is UTF-8 on both sides of this interface. Indexes are zero-based, as
// in the legacy plug-in. Methods never throw for expected failures; they
// return an ErrorCode (see error_codes.h) and leave outputs in a defined
// state (empty string / zero / empty date) on failure. The 4D adapter maps
// each command 1:1 onto one method here.
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "../core/convert.h"
#include "../core/error_codes.h"
#include "../core/handle_registry.h"

namespace pgsql {

struct ConnectParams {
    std::string host, port, options, tty, database, user, password;
};

// Legacy PGSQL_CreateLOB modes.
enum LobMode : int32_t { kLobReadWrite = 0, kLobReadOnly = 1, kLobWriteOnly = 2 };

// Destination element type of PGSQL_GetValues.
enum class ColumnKind { Integer, Longint, Real, Date, Text, Boolean };

struct BulkColumn {
    ColumnKind kind = ColumnKind::Text;
    std::vector<int16_t> integers;
    std::vector<int32_t> longints;
    std::vector<double> reals;
    std::vector<Date4D> dates;
    std::vector<std::string> texts;  // UTF-8
    std::vector<uint8_t> booleans;
    size_t size() const;
};

struct Connection;
struct Result;

class Engine {
public:
    Engine();
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // Process-wide instance used by the plug-in.
    static Engine& instance();

    // ---- connection --------------------------------------------------
    // Returns a connection ID, or 0 on failure. The failure message is kept
    // per caller context (the 4D process number) for PGSQL_GetLastConnError(0).
    int32_t connect(const ConnectParams& params, int64_t contextId);
    void close(int32_t connId);
    void reset(int32_t connId);
    ErrorCode getDbName(int32_t connId, std::string& out);
    ErrorCode getUserName(int32_t connId, std::string& out);
    ErrorCode getPassword(int32_t connId, std::string& out);
    ErrorCode getHostname(int32_t connId, std::string& out);
    ErrorCode getPortNum(int32_t connId, int32_t& out);
    ErrorCode getOptions(int32_t connId, std::string& out);
    // libpq ConnStatusType value; CONNECTION_BAD (1) for an invalid ID.
    int32_t getConnStatus(int32_t connId);
    std::string getLastConnError(int32_t connId, int64_t contextId);

    // ---- execution ---------------------------------------------------
    // Returns a result ID for any PGresult (including SQL errors), 0 when
    // no result could be created (invalid ID, invalid text, out of memory).
    int32_t execute(int32_t connId, const std::string& sql);
    int32_t executeBytes(int32_t connId, const unsigned char* data, size_t length);
    void closeResult(int32_t resId);
    ErrorCode getAffectedRows(int32_t resId, int32_t& out);
    ErrorCode getLastCmdStatus(int32_t resId, std::string& out);
    ErrorCode getResultStatus(int32_t resId, std::string& out);
    ErrorCode getResultErrorMessage(int32_t resId, std::string& out);

    // ---- metadata ----------------------------------------------------
    ErrorCode getFieldCount(int32_t resId, int32_t& out);
    ErrorCode getFieldName(int32_t resId, int32_t field, std::string& out);
    ErrorCode getRowCount(int32_t resId, int32_t& out);
    ErrorCode getFieldIndex(int32_t resId, const std::string& name, int32_t& out);
    ErrorCode getFieldType(int32_t resId, int32_t field, int32_t& out);
    ErrorCode getFieldMod(int32_t resId, int32_t field, int32_t& out);
    ErrorCode getFieldSize(int32_t resId, int32_t field, int32_t& out);
    ErrorCode isBinaryTuples(int32_t resId, int32_t& out);
    ErrorCode isFieldDataNull(int32_t resId, int32_t row, int32_t field, int32_t& out);
    ErrorCode getFieldLength(int32_t resId, int32_t row, int32_t field, int32_t& out);

    // ---- typed values (row, field) -------------------------------------
    ErrorCode getTextValue(int32_t resId, int32_t row, int32_t field, std::string& out);
    ErrorCode getIntegerValue(int32_t resId, int32_t row, int32_t field, int16_t& out);
    ErrorCode getLongintValue(int32_t resId, int32_t row, int32_t field, int32_t& out);
    ErrorCode getRealValue(int32_t resId, int32_t row, int32_t field, double& out);
    ErrorCode getDateValue(int32_t resId, int32_t row, int32_t field, Date4D& out);
    ErrorCode getTimeValue(int32_t resId, int32_t row, int32_t field, Time4D& out);
    ErrorCode getBooleanValue(int32_t resId, int32_t row, int32_t field, int32_t& out);
    // Legacy argument order: (field, row).
    ErrorCode getOidValue(int32_t resId, int32_t field, int32_t row, int32_t& out);
    ErrorCode getByteaValue(int32_t resId, int32_t field, int32_t row,
                            std::vector<unsigned char>& out);

    static ErrorCode escapeBytea(const unsigned char* data, size_t length,
                                 std::vector<unsigned char>& out);
    static ErrorCode unescapeBytea(const unsigned char* data, size_t length,
                                   std::vector<unsigned char>& out);

    // ---- large objects -------------------------------------------------
    // OIDs cross the 4D boundary as the Longint bit pattern of the unsigned OID.
    int32_t createLob(int32_t connId, int32_t mode);
    ErrorCode importLob(int32_t connId, const std::string& path, int32_t& oidOut);
    ErrorCode exportLob(int32_t connId, const std::string& path, int32_t oid);
    ErrorCode getLobData(int32_t connId, int32_t oid, std::vector<unsigned char>& out);
    ErrorCode setLobData(int32_t connId, int32_t oid, const unsigned char* data, size_t length);
    ErrorCode removeLob(int32_t connId, int32_t oid);

    // ---- bulk ----------------------------------------------------------
    // startRow/rowCount are in/out; see COMPATIBILITY.md for the exact rules.
    ErrorCode getValues(int32_t resId, int32_t field, ColumnKind kind, int32_t& startRow,
                        int32_t& rowCount, BulkColumn& out);

    // ---- lifecycle -----------------------------------------------------
    void closeAll();
    void forgetContext(int64_t contextId);
    void setConnectError(int64_t contextId, const std::string& message);
    size_t connectionCount() const;
    size_t resultCount() const;

    // Test hook: chunk size used for Large Object and file transfer loops.
    void setTransferChunkSize(size_t bytes) { chunk_ = bytes ? bytes : 1; }

private:
    std::shared_ptr<Connection> lockable(int32_t connId) const;
    ErrorCode cell(int32_t resId, int32_t row, int32_t field, std::shared_ptr<Result>& res,
                   Cell& out, bool& isNull) const;
    void invalidateResultsOf(int32_t connId);

    HandleRegistry<Connection> connections_;
    HandleRegistry<Result> results_;
    mutable std::mutex contextMutex_;
    std::unordered_map<int64_t, std::string> connectErrors_;
    size_t chunk_ = 256 * 1024;
};

}  // namespace pgsql
