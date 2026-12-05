// Error codes returned by the PGSQL_* compatibility commands.
//
// The 2006 reference guide only states that 0 means "no error". This
// catalogue is the replacement's documented extension; see COMPATIBILITY.md.
// The values are part of the public interface (they are published as 4D
// constants in constants.xlf) and must never be renumbered.
#pragma once

#include <cstdint>

namespace pgsql {

enum ErrorCode : int32_t {
    kOK = 0,
    kInvalidConnection = -1,  // unknown, closed or zero connection ID
    kInvalidResult = -2,      // unknown or closed result ID
    kInvalidRow = -3,         // row index outside 0..rowCount-1
    kInvalidField = -4,       // field index outside 0..fieldCount-1, or unknown name
    kInvalidArgument = -5,    // unsupported mode, empty path, embedded NUL, wrong array type
    kConnectionFailure = -6,  // the connection is not usable (PQstatus != CONNECTION_OK)
    kQueryFailure = -7,       // a statement issued by the plugin itself failed (BEGIN/COMMIT)
    kConversion = -8,         // value cannot be converted to the requested 4D type
    kNullValue = -9,          // value is SQL NULL; output set to the type's empty value
    kOverflow = -10,          // value outside the range of the requested 4D type
    kUnicode = -11,           // text is not valid UTF-8 / UTF-16
    kBytea = -12,             // bytea escape or unescape failed
    kLargeObject = -13,       // a lo_* operation failed
    kFileIO = -14,            // file open/read/write/close failed
    kUnsupported = -15,       // operation not supported by this build or format
    kInternal = -16,          // unexpected internal error (exception caught at the boundary)
    kOutOfMemory = -17        // allocation failed (native or 4D handle)
};

// PGSQL_Register keeps the documented "valid" value. See COMPATIBILITY.md.
constexpr int32_t kRegisterValid = 0;

const char* errorCodeName(int32_t code);

}  // namespace pgsql
