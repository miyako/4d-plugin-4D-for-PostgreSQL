# Compatibility

This document records, for every legacy `PGSQL_*` command, the 4D signature this
plug-in registers, its behavior, and where it differs from the 2004
*4D for PostgreSQL* reference guide. It is also the ambiguity register required
by the specification (§11): every point the guide leaves open has a written
decision here, with the test that pins it.

The original plug-in binary was **not** available for this work. Every decision
below is derived from the reference guide, libpq's documented behavior and the
4D Plugin SDK. Where the guide contradicts itself, the decision is marked
**[decision]** and needs product-owner confirmation before a "strictly
isofunctional" claim is made. Nothing here was obtained by reverse engineering.

## Conventions

* All row and field indexes are **zero-based**, as in the guide.
* Every command that returns a Longint error code returns `PGSQL_OK` (0) on
  success and a negative `PGSQL_ERR_*` constant on failure (see
  [Error codes](#error-codes)). Positive values are never error codes.
* On failure, every output parameter is set to its empty value (`""`, `0`,
  `!00-00-00!`, empty BLOB). Outputs are never left half-written.
* Connection, result and Large Object handles are positive Longints. `0` means
  "no handle". Handle values are not reused within a 4D session (they wrap only
  after 2³¹−1 allocations, skipping live IDs).
* Text crosses the 4D boundary as UTF-16 and is converted to/from UTF-8 strictly.
  Invalid UTF-8 from the server or an unpaired surrogate from 4D is an error
  (`PGSQL_ERR_UNICODE`), never a silent substitution. Error *messages*
  (`PGSQL_GetLastConnError`, `PGSQL_GetResultErrorMess`) are the only exception:
  they are decoded leniently (U+FFFD) so a diagnostic is always readable.
* The client encoding is forced to `UTF8` on every connection and after every
  reset. A server that refuses it fails the connection.
* All commands are registered as **not thread-safe** (`threadSafe: false`): they
  run in cooperative processes only. The core is internally synchronized
  (per-connection mutex, registry locks) so that a later switch to preemptive
  mode needs no redesign, but that has not been qualified in a 4D host.

### "Integer" parameters

The guide types many indexes and outputs as 4D **Integer** (16-bit in 2004).
In 4D v21, Integer and Longint variables are the same 32-bit type, and the SDK
accesses both through `PA_GetLongParameter`/`PA_SetLongParameter`. **[decision]**
every legacy Integer parameter is declared as Longint (`&L`). Existing code that
passes Integer variables works unchanged; values that did not fit 16 bits
(field type OIDs, field sizes) are no longer truncated.

## Command matrix

`→` input, `←` output, `↔` both. Types use the manifest tokens: `T` Text,
`L` Longint, `D` Date, `O` BLOB, `Y` array.

### Connection

| Command | Registered signature | Behavior |
|---|---|---|
| `PGSQL_Connect` | `(host:T; port:T; options:T; tty:T; database:T; user:T; password:T) : L` | Returns a connection ID, or 0 on failure. See [Connect](#connect). |
| `PGSQL_Close` | `(connID:L)` | Closes the connection and invalidates all its result IDs. Unknown IDs are ignored. |
| `PGSQL_ResetConn` | `(connID:L)` | `PQreset` with the original parameters. Invalidates all the connection's result IDs. Failure is reported by `PGSQL_GetConnStatus`/`PGSQL_GetLastConnError`. |
| `PGSQL_GetDbName` | `(connID:L; dbName:T←) : L` | `PQdb`. |
| `PGSQL_GetUserName` | `(connID:L; userName:T←) : L` | `PQuser`. |
| `PGSQL_GetPassword` | `(connID:L; password:T←) : L` | **Disabled by default**: returns `PGSQL_ERR_UNSUPPORTED` and `""`. See [GetPassword](#ambiguity-register). |
| `PGSQL_GetHostname` | `(connID:L; hostName:T←) : L` | `PQhost` (a socket directory for Unix-socket connections). |
| `PGSQL_GetPortNum` | `(connID:L; portNum:L←) : L` | `PQport` as a number; an empty port reports libpq's default 5432. |
| `PGSQL_GetOptions` | `(connID:L; options:T←) : L` | `PQoptions`. |
| `PGSQL_GetConnStatus` | `(connID:L) : L` | `PGSQL_CONNECTION_OK` (0) or `PGSQL_CONNECTION_BAD` (1); the value is libpq's `ConnStatusType`. Unknown IDs report `PGSQL_CONNECTION_BAD`. |
| `PGSQL_GetLastConnError` | `(connID:L) : T` | Latest diagnostic for the connection; with `connID` 0, the message of the last failed `PGSQL_Connect` **in the calling 4D process**. Unknown IDs return `"invalid connection ID"`. |

### Execution

| Command | Registered signature | Behavior |
|---|---|---|
| `PGSQL_Execute` | `(connID:L; sqlQuery:T) : L` | `PQexec`. Returns a result ID for every server response, **including SQL errors** (status `PGRES_FATAL_ERROR`, read with `PGSQL_GetResultErrorMess`). Returns 0 only when no result could be produced (unknown connection, connection lost, text with NUL or an unpaired surrogate); the reason is in `PGSQL_GetLastConnError(connID)`. |
| `PGSQL_ExecuteWithBlob` | `(connID:L; blobedQuery:O) : L` | Same as `PGSQL_Execute`, with the SQL as UTF-8 bytes in a BLOB. A UTF-8 BOM and trailing NUL bytes are accepted and removed. Invalid UTF-8 or an embedded NUL returns 0. |
| `PGSQL_CloseResult` | `(resID:L)` | Frees the result. Unknown IDs are ignored. |
| `PGSQL_GetAffectedRows` | `(resID:L; affectedRows:L←) : L` | `PQcmdTuples`; 0 when the command reports no count. More than 2³¹−1 → `PGSQL_ERR_OVERFLOW`. |
| `PGSQL_GetLastCmdStatus` | `(resID:L; lastCmdStatus:T←) : L` | `PQcmdStatus`, e.g. `INSERT 0 1`. |
| `PGSQL_GetResultStatus` | `(resID:L; resultStatus:T←) : L` | Status name; see [Result status names](#result-status-names). |
| `PGSQL_GetResultErrorMess` | `(resID:L; errorMess:T←) : L` | `PQresultErrorMessage` (empty when the result is not an error). |

### Result metadata

| Command | Registered signature | Behavior |
|---|---|---|
| `PGSQL_GetFieldCount` | `(resID:L; fieldCount:L←) : L` | `PQnfields`. |
| `PGSQL_GetFieldName` | `(resID:L; fieldIndex:L; fieldName:T←) : L` | `PQfname`. |
| `PGSQL_GetRowCount` | `(resID:L; rowCount:L←) : L` | `PQntuples`. |
| `PGSQL_GetFieldIndex` | `(resID:L; fieldName:T; fieldIndex:L←) : L` | `PQfnumber` (libpq's quoting/case rules). Not found → `PGSQL_ERR_INVALID_FIELD` and −1. |
| `PGSQL_GetFieldType` | `(resID:L; fieldIndex:L; fieldType:L←) : L` | `PQftype`, the type OID, as a bit-reinterpreted Longint (see [OIDs](#oids)). |
| `PGSQL_GetFieldMod` | `(resID:L; fieldIndex:L; fieldMod:L←) : L` | `PQfmod` (−1 when not applicable). |
| `PGSQL_GetFieldSize` | `(resID:L; fieldIndex:L; fieldSize:L←) : L` | `PQfsize`: negative for variable-length types, as in libpq. |
| `PGSQL_IsBinaryTuples` | `(resID:L; isBinary:L←) : L` | 1 for binary tuples (binary cursors), 0 for text. |
| `PGSQL_IsFieldDataNull` | `(resID:L; rowIndex:L; fieldIndex:L; isNull:L←) : L` | 1 for SQL NULL, 0 otherwise. |
| `PGSQL_GetFieldLength` | `(resID:L; rowIndex:L; fieldIndex:L; fieldLength:L←) : L` | `PQgetlength`: bytes of the wire value, not characters. |

### Typed values

All typed getters take `(resID:L; rowIndex:L; fieldIndex:L; value←) : L`.

| Command | Output | Accepted server values |
|---|---|---|
| `PGSQL_GetStringValue` | Text | Any value, as its text representation. |
| `PGSQL_GetTextValue` | Text | Same as `PGSQL_GetStringValue` (4D has no separate String type any more). |
| `PGSQL_GetIntegerValue` | Longint | Integers in −32768…32767; otherwise `PGSQL_ERR_OVERFLOW`. |
| `PGSQL_GetLongintValue` | Longint | Integers in the 32-bit range; otherwise `PGSQL_ERR_OVERFLOW`. |
| `PGSQL_GetRealValue` | Real | Any decimal or float text, `NaN`, `Infinity`, `-Infinity`. Values beyond double range → `PGSQL_ERR_OVERFLOW`. |
| `PGSQL_GetDateValue` | Date | `YYYY-MM-DD` (the server's `DateStyle` must output ISO, PostgreSQL's default), optionally followed by a time (timestamps). Years 1…9999. `infinity`, BC dates → `PGSQL_ERR_OVERFLOW`. |
| `PGSQL_GetTimeValue` | hour:L←; min:L←; sec:L← | `HH:MM:SS[.frac][zone]`, alone or after a date. Fractions are **truncated**. `24:00:00` is accepted. |
| `PGSQL_GetBooleanValue` | Longint 0/1 | `t`/`f` and the PostgreSQL boolean spellings (`true`, `yes`, `on`, `1`, …). |

Binary-format results (binary cursors) are decoded natively for `int2`, `int4`,
`int8`, `oid`, `float4`, `float8`, `bool`, `date`, `time`, `timetz`, `timestamp`,
`timestamptz` and text-like types; any other binary type returns
`PGSQL_ERR_CONVERSION` (use a text cursor or a cast).

Text that cannot be read as the requested type returns `PGSQL_ERR_CONVERSION`.
There is no locale dependence: parsing always uses the C locale.

### Bytea and OID

| Command | Registered signature | Behavior |
|---|---|---|
| `PGSQL_GetOIDValue` | `(resID:L; fieldIndex:L; rowIndex:L; objectValue:L←) : L` | **Legacy order kept: field before row.** Unsigned OID as a bit-reinterpreted Longint. |
| `PGSQL_GetByteaValue` | `(resID:L; fieldIndex:L; rowIndex:L; byteaValue:O←) : L` | **Legacy order kept: field before row.** Text results are decoded with `PQunescapeBytea` (hex and escape formats); binary results are copied as is. |
| `PGSQL_EscapeBytea` | `(byteaToEscape:O; escapedBytea:O←)` | **[decision]** Hex format: `\x` followed by two lowercase hex digits per byte. No function result. |
| `PGSQL_UnescapeBytea` | `(byteaToUnescape:O; unescapedBytea:O←)` | `PQunescapeBytea`: accepts the hex format and the older escape format. No function result. |

`PGSQL_EscapeBytea` always produces the hex format, which PostgreSQL 9.0 and
later accept, and which `PQescapeByteaConn` produces for those servers. Insert
it in a standard string literal (`'…'`, with `standard_conforming_strings` on,
the default since PostgreSQL 9.1). It contains no quote characters, and
`PGSQL_UnescapeBytea` restores the original bytes exactly. An empty BLOB
escapes to `\x`, the empty bytea literal.

libpq's `PQescapeBytea` is not used. Called without a connection, it formats its
output according to process-wide state left by whichever connection was opened
last (doubled backslashes when there was none). The same BLOB could then escape
differently from one call to the next. This was observed in tool4d during
development. The legacy plug-in, built for pre-9.0 servers, produced the escape
format. Code that wrote the escaped value into an `E'…'` literal or relied on
`standard_conforming_strings=off` must use a standard literal instead.

### Large Objects

| Command | Registered signature | Behavior |
|---|---|---|
| `PGSQL_CreateLOB` | `(connID:L; mode:L) : L` | **[decision]** Returns the new object's OID, or **0 on failure** (0 is `InvalidOid`). `mode` 0/1/2 = `PGSQL_LOB_READ_WRITE`/`READ_ONLY`/`WRITE_ONLY`; other values fail. |
| `PGSQL_ImportLOB` | `(connID:L; filePath:T; objectID:L←) : L` | Creates an object from a local file. |
| `PGSQL_ExportLOB` | `(connID:L; filePath:T; objectID:L) : L` | Writes an object to a local file; the file is removed if the export fails. |
| `PGSQL_GetLOBData` | `(connID:L; objectID:L; lobData:O←) : L` | Reads the whole object. Larger than 2³¹−1 bytes → `PGSQL_ERR_OVERFLOW` (never truncated). |
| `PGSQL_SetLOBData` | `(connID:L; objectID:L; lobData:O) : L` | Replaces the whole content (truncate to 0, then write). |
| `PGSQL_RemoveLOB` | `(connID:L; objectID:L) : L` | `lo_unlink`. |

File paths may be POSIX paths or, on macOS, HFS paths (`Volume:folder:file`) as
returned by 4D's `Get document path`-style commands. Data moves in 256 KiB
chunks with 64-bit offsets; every partial read/write and close is checked.
Import and export run on the **client** machine (libpq's `lo_import`/`lo_export`
semantics, not the server-side SQL functions).

See [Large Object transactions](#large-object-transactions) for the transaction
policy.

### Bulk retrieval

`PGSQL_GetValues(resID:L; fieldIndex:L; columnArray:Y←; startRow:L↔; rowCount:L↔)`
(no function result, as in the guide).

* Supported arrays: Integer, Longint, Real, Date, Text/String, Boolean. (4D v21
  creates Text arrays for `ARRAY STRING`.) Other array types fail.
* `startRow` ≥ 0 is the first row; `rowCount` ≤ 0 means "all remaining rows",
  otherwise the maximum number of rows.
* On success the array is resized to exactly the rows transferred (elements
  1…n; element 0 is untouched), `startRow` is the first row transferred and
  `rowCount` the number transferred. A `startRow` at or past the end is not an
  error: `rowCount` becomes 0 and the array is emptied.
* On failure (unknown result, bad field, negative `startRow`, unsupported array,
  a value that does not convert) the **array is left untouched**, `startRow`
  becomes −1 and `rowCount` 0. All values are converted before the array is
  modified, so a conversion error never leaves a partly filled array.
* SQL NULL becomes the element type's empty value (`0`, `""`, `!00-00-00!`,
  `False`), as 4D arrays cannot hold NULL. Use `PGSQL_IsFieldDataNull` when the
  distinction matters.
* The transfer is one plug-in call: all conversion is native and the array is
  filled through `PA_ResizeArray`/`PA_Set*InArray`.

### Registration

| Command | Registered signature | Behavior |
|---|---|---|
| `PGSQL_Register` | `(serialNum:T) : L` | **[decision, pending product-owner approval]** Always returns 0. There is no demo mode and no serial validation. `PGSQL_REGISTER_INVALID` (10999) is defined for code that tests the legacy value but is never returned. |

## Connect

`PGSQL_Connect` maps its seven parameters onto `PQconnectdbParams` with
`expand_dbname` enabled, which reproduces `PQsetdbLogin` semantics:

| Parameter | libpq keyword | Notes |
|---|---|---|
| host | `host` | |
| port | `port` | |
| options | `options` | |
| tty | — | **Ignored**: libpq has not used `tty` since PostgreSQL 7.4. |
| database | `dbname` | May be a full connection string (`host=… sslmode=verify-full`) or URI (`postgresql://…`); its settings are applied, then overridden by the non-empty separate parameters. |
| user | `user` | |
| password | `password` | |

* Empty (or all-blank) parameters mean "not specified", so libpq's usual
  fallbacks apply: environment variables (`PGHOST`, `PGSSLMODE`, …), the service
  file and the password file.
* `client_encoding=UTF8` is always set, and `fallback_application_name` is
  `4D for PostgreSQL`.
* `connect_timeout` defaults to **30 seconds** unless `PGCONNECT_TIMEOUT` is set
  or the connection string sets it. libpq's own default is to wait indefinitely,
  which would freeze a cooperative 4D process.
* A failed attempt returns 0. Its message is stored for the **calling 4D
  process** and read with `PGSQL_GetLastConnError(0)`, which keeps the guide's
  example working without letting one process read another's diagnostic. The
  message is cleared when the 4D process ends.

## Result status names

The eight names documented by the guide are fixed: `PGRES_EMPTY_QUERY`,
`PGRES_COMMAND_OK`, `PGRES_TUPLES_OK`, `PGRES_COPY_OUT`, `PGRES_COPY_IN`,
`PGRES_BAD_RESPONSE`, `PGRES_NONFATAL_ERROR`, `PGRES_FATAL_ERROR`. Statuses added
by later libpq versions are reported with libpq's own `PQresStatus` name when it
begins with `PGRES_` (e.g. `PGRES_COPY_BOTH`, `PGRES_PIPELINE_SYNC`), otherwise
as `PGRES_UNKNOWN_STATUS`. No unknown status is reported as a success name.

**COPY.** `PGSQL_Execute("COPY … TO STDOUT")` and `"COPY … FROM STDIN"` return a
result whose status is `PGRES_COPY_OUT`/`PGRES_COPY_IN`, as in the guide, but
the plug-in has no command to transfer COPY data. To keep the connection usable,
COPY OUT data is read and discarded and COPY IN is ended immediately (the server
then reports the copy as aborted). Use `COPY … TO/FROM 'file'` on the server,
`INSERT`, or Large Objects for data transfer.

## OIDs

PostgreSQL OIDs are unsigned 32-bit values; 4D Longints are signed. OIDs are
passed **bit-for-bit**: OIDs above 2³¹−1 appear as negative Longints and are
accepted back by the Large Object commands unchanged. Only 0 is "no object".

## Large Object transactions

Large Object descriptors are only valid inside a transaction. **[decision]**

* If the connection is **idle** (no transaction open), each LOB command runs in
  its own transaction: `BEGIN`, the operation, then `COMMIT` on success or
  `ROLLBACK` on failure. A failed `COMMIT` is reported as
  `PGSQL_ERR_LARGE_OBJECT`.
* If the caller has **opened a transaction** (`PGSQL_Execute($c; "BEGIN")`), the
  command runs inside it and never commits or rolls back: the caller's work is
  never committed behind its back.
* If the caller's transaction is **aborted**, the command fails with
  `PGSQL_ERR_LARGE_OBJECT` without touching it.

## NULL

**[decision]** SQL NULL is never confused with an empty value:

* Typed getters return `PGSQL_ERR_NULL_VALUE` with the empty output value.
* `PGSQL_GetStringValue`/`PGSQL_GetTextValue` also return
  `PGSQL_ERR_NULL_VALUE` for NULL, while an empty string returns `PGSQL_OK`.
* `PGSQL_IsFieldDataNull` reports NULL explicitly.
* Arrays from `PGSQL_GetValues` use the empty value (see above).

## Error codes

Defined in the *PGSQL Errors* constant theme. The detailed message is kept in
the connection (`PGSQL_GetLastConnError`) or the result
(`PGSQL_GetResultErrorMess`).

| Constant | Value | Meaning |
|---|---:|---|
| `PGSQL_OK` | 0 | Success. |
| `PGSQL_ERR_INVALID_CONNECTION` | −1 | Unknown or closed connection ID. |
| `PGSQL_ERR_INVALID_RESULT` | −2 | Unknown or freed result ID (including results invalidated by close/reset). |
| `PGSQL_ERR_INVALID_ROW` | −3 | Row index outside the result. |
| `PGSQL_ERR_INVALID_FIELD` | −4 | Field index outside the result, or field name not found. |
| `PGSQL_ERR_INVALID_ARGUMENT` | −5 | Invalid argument or mode, unsupported array type, NUL in text. |
| `PGSQL_ERR_CONNECTION` | −6 | The connection is broken or the server cannot be reached. |
| `PGSQL_ERR_QUERY` | −7 | The server rejected a command the plug-in issued itself (e.g. `BEGIN`). |
| `PGSQL_ERR_CONVERSION` | −8 | The value cannot be read as the requested 4D type. |
| `PGSQL_ERR_NULL_VALUE` | −9 | The value is SQL NULL. |
| `PGSQL_ERR_OVERFLOW` | −10 | The value or size does not fit the 4D type. |
| `PGSQL_ERR_UNICODE` | −11 | Invalid UTF-8 from the server or invalid UTF-16 from 4D. |
| `PGSQL_ERR_BYTEA` | −12 | A bytea value cannot be decoded. |
| `PGSQL_ERR_LARGE_OBJECT` | −13 | A Large Object operation failed (or its transaction could not commit). |
| `PGSQL_ERR_FILE_IO` | −14 | A local file could not be opened, read, written or closed. |
| `PGSQL_ERR_UNSUPPORTED` | −15 | The operation is not available (e.g. `PGSQL_GetPassword`). |
| `PGSQL_ERR_INTERNAL` | −16 | Unexpected internal failure (an exception was caught at the boundary). |
| `PGSQL_ERR_OUT_OF_MEMORY` | −17 | An allocation failed. |
| `PGSQL_REGISTER_INVALID` | 10999 | Legacy registration value; never returned. |

Handle-returning commands (`PGSQL_Connect`, `PGSQL_Execute`,
`PGSQL_ExecuteWithBlob`, `PGSQL_CreateLOB`) return 0 on failure instead of an
error code, as in the guide.

## Ambiguity register

| Item (guide §) | Guide says | Decision | Pinned by |
|---|---|---|---|
| `PGSQL_GetPassword` | Table: input; prose: returns the password. | Output parameter, but **disabled** by default: returns `PGSQL_ERR_UNSUPPORTED` and `""`. Builds with `-DPGSQL_EXPOSE_PASSWORD=ON` return the password libpq holds (see SECURITY.md). Needs product-owner approval. | `engine_tests: connection_properties` |
| `PGSQL_GetPortNum` | Table: Integer; prose: String. | Longint output (empty port → 5432). A port given as a service name cannot be numbered and returns `PGSQL_ERR_CONVERSION`. | `engine_tests: connection_properties` |
| `PGSQL_GetLastConnError` | Result Longint; prose: a message. | Returns Text. `connID` 0 returns the last failed connect of the calling process. | `adapter_tests: failed_connect_diagnostic_per_process`, 4D `test_connect_failure` |
| `PGSQL_CreateLOB` | Result: error code; prose: object ID. | Returns the OID, 0 on failure. | `engine_tests: large_objects` |
| `PGSQL_ImportLOB` | OID output + error code. | As documented. | `engine_tests: large_objects` |
| `PGSQL_ExecuteWithBlob` | Longint "error code" used with result commands. | Returns a result ID (0 on failure), like `PGSQL_Execute`. BLOB is UTF-8. | `adapter_tests: live_blobs_bytea_lob_and_execute_with_blob` |
| `PGSQL_GetOIDValue`/`GetByteaValue` | Field before row. | Order preserved. | `engine_tests: typed_getters`, `binary_cursor_values`, 4D `test_live` |
| `PGSQL_EscapeBytea` format | Unspecified (libpq of 2004: escape format). | Deterministic hex format; see [Bytea and OID](#bytea-and-oid). | `engine_tests: bytea_roundtrip_all_byte_values`, `adapter_tests: escape_unescape_bytea_blobs`, 4D `test_bytea` |
| `PGSQL_GetValues` | No result; two in/out parameters. | No result; failure signalled by `startRow` = −1. | `engine_tests: get_values_all_types_and_paging`, `adapter_tests: live_get_values_every_array_type` |
| NULL conversion | Unspecified. | See [NULL](#null). | `engine_tests: null_is_distinct_from_empty_zero_false` |
| LOB transactions | Unspecified. | See [Large Object transactions](#large-object-transactions). | `engine_tests: large_objects_respect_caller_transaction` |
| Failed-connect diagnostics | Example passes 0. | Per-process message, see [Connect](#connect). | `engine_tests: connect_failure_is_zero_with_diagnostic`, `adapter_tests: failed_connect_diagnostic_per_process` |
| `PGSQL_Register` | Algorithm omitted. | Always 0 (option 3 of §11.1). Needs product-owner approval. | `adapter_tests: register_is_always_valid`, 4D `test_register` |
| Integer parameters | 16-bit Integer. | Longint (`&L`). | `adapter_tests: manifest_matches_selector_table` |

## Known differences from the legacy plug-in

1. Integer parameters are Longints (no 16-bit truncation).
2. `PGSQL_GetPassword` is disabled by default.
3. `PGSQL_Register` accepts everything; there is no demo mode.
4. `tty` is ignored; `connect_timeout` defaults to 30 s.
5. Text is Unicode end to end; the client encoding is always UTF8. Invalid text
   is an error, not mojibake.
6. Result IDs are invalidated by `PGSQL_Close` and `PGSQL_ResetConn`.
7. `PGSQL_Execute` returns a result ID for SQL errors (status
   `PGRES_FATAL_ERROR`); 0 only when no result exists.
8. COPY data cannot be transferred (the legacy guide documented none either);
   the connection stays usable.
9. Dates require ISO output (`DateStyle` ISO, PostgreSQL's default; set
   `options=-c datestyle=ISO` otherwise) and years 1…9999; fractional seconds are truncated.
10. The plug-in's manifest name is `4D for PostgreSQL`, like the original, and
    the command names are identical, so the two cannot be installed together.
11. libpq versions differ by platform: 18.7 (macOS, built from source) and the
    vcpkg port at the pinned baseline (Windows, 18.4).
12. Commands are cooperative-only (`threadSafe: false`).
13. `PGSQL_EscapeBytea` returns the hex format (`\x…`) instead of the escape
    format; use it in standard (`'…'`) literals.
