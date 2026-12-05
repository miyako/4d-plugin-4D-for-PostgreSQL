# 4D for PostgreSQL

A modern, clean-room replacement for the 2006 *4D for PostgreSQL* plug-in. It
keeps the legacy `PGSQL_*` command names, parameter order, zero-based indexes
and result status names, so existing 4D code keeps working, and rebuilds them
on a current, statically linked libpq with OpenSSL and full Unicode.

> **Status: 0.1.0, pre-release.** All 48 commands are implemented and tested
> natively against PostgreSQL. Qualification in 4D on macOS and Windows and a
> few product decisions are still open; see [CHANGELOG.md](CHANGELOG.md).

## Requirements

- 4D v21.1 or later (cooperative processes)
- macOS 11 or later (Apple silicon and Intel), or Windows 10/11 x64
- PostgreSQL server reachable by libpq 18

The plug-in is self-contained: libpq and OpenSSL are linked into the binary.
Nothing else needs to be installed.

## Installation

Download the latest release from the [Releases](../../releases) page.

1. Remove the original *4D for PostgreSQL* plug-in, if present (see
   [MIGRATION.md](MIGRATION.md)).
2. Extract the `.zip` (or mount the notarized macOS `.dmg`) to get
   `postgresql.bundle`.
3. Copy it into your database's **Plugins** folder and restart 4D.

## Example

```4d
var $conn; $res; $err; $start; $count : Integer
var $status; $message : Text

$conn:=PGSQL_Connect("db.example.com"; "5432"; ""; ""; "app"; "app_user"; $password)
If ($conn=0)
	ALERT(PGSQL_GetLastConnError(0))
	return
End if

$res:=PGSQL_Execute($conn; "SELECT id, name FROM customers ORDER BY id")
$err:=PGSQL_GetResultStatus($res; $status)
If ($status="PGRES_TUPLES_OK")
	ARRAY LONGINT($ids; 0)
	ARRAY TEXT($names; 0)
	$start:=0
	$count:=0  // all rows
	PGSQL_GetValues($res; 0; $ids; $start; $count)
	$start:=0
	$count:=0
	PGSQL_GetValues($res; 1; $names; $start; $count)
Else
	$err:=PGSQL_GetResultErrorMess($res; $message)
End if
PGSQL_CloseResult($res)
PGSQL_Close($conn)
```

For TLS, pass a connection string as the database parameter:
`"dbname=app sslmode=verify-full sslrootcert=/path/root.crt"` (see
[SECURITY.md](SECURITY.md)).

## Commands

| Group | Commands |
|---|---|
| Connection | `PGSQL_Connect`, `PGSQL_Close`, `PGSQL_ResetConn`, `PGSQL_GetDbName`, `PGSQL_GetUserName`, `PGSQL_GetPassword`, `PGSQL_GetHostname`, `PGSQL_GetPortNum`, `PGSQL_GetOptions`, `PGSQL_GetConnStatus`, `PGSQL_GetLastConnError` |
| Execution | `PGSQL_Execute`, `PGSQL_ExecuteWithBlob`, `PGSQL_CloseResult`, `PGSQL_GetAffectedRows`, `PGSQL_GetLastCmdStatus`, `PGSQL_GetResultStatus`, `PGSQL_GetResultErrorMess` |
| Metadata | `PGSQL_GetFieldCount`, `PGSQL_GetFieldName`, `PGSQL_GetRowCount`, `PGSQL_GetFieldIndex`, `PGSQL_GetFieldType`, `PGSQL_GetFieldMod`, `PGSQL_GetFieldSize`, `PGSQL_IsBinaryTuples`, `PGSQL_IsFieldDataNull`, `PGSQL_GetFieldLength` |
| Values | `PGSQL_GetStringValue`, `PGSQL_GetIntegerValue`, `PGSQL_GetLongintValue`, `PGSQL_GetRealValue`, `PGSQL_GetDateValue`, `PGSQL_GetTimeValue`, `PGSQL_GetTextValue`, `PGSQL_GetBooleanValue`, `PGSQL_GetOIDValue`, `PGSQL_GetByteaValue` |
| Bytea | `PGSQL_EscapeBytea`, `PGSQL_UnescapeBytea` |
| Large Objects | `PGSQL_CreateLOB`, `PGSQL_ImportLOB`, `PGSQL_ExportLOB`, `PGSQL_GetLOBData`, `PGSQL_SetLOBData`, `PGSQL_RemoveLOB` |
| Bulk | `PGSQL_GetValues` |
| Registration | `PGSQL_Register` |

Every signature, behavior, error code and difference from the legacy guide is in
[COMPATIBILITY.md](COMPATIBILITY.md).

## Constants

| Theme | Constants |
|---|---|
| PGSQL Errors | `PGSQL_OK` (0), `PGSQL_ERR_INVALID_CONNECTION` (−1) … `PGSQL_ERR_OUT_OF_MEMORY` (−17), `PGSQL_REGISTER_INVALID` (10999) |
| PGSQL Connection Status | `PGSQL_CONNECTION_OK` (0), `PGSQL_CONNECTION_BAD` (1) |
| PGSQL Large Object Modes | `PGSQL_LOB_READ_WRITE` (0), `PGSQL_LOB_READ_ONLY` (1), `PGSQL_LOB_WRITE_ONLY` (2) |

## Documentation

| Document | Contents |
|---|---|
| [COMPATIBILITY.md](COMPATIBILITY.md) | Command matrix, error codes, decisions on the guide's ambiguities, known differences |
| [MIGRATION.md](MIGRATION.md) | Replacing the original plug-in |
| [BUILDING.md](BUILDING.md) | Pinned toolchain and dependencies, build commands |
| [TESTING.md](TESTING.md) | Test suites, PostgreSQL setup, tool4d |
| [SECURITY.md](SECURITY.md) | TLS, credentials, SQL injection, file paths |
| [CHANGELOG.md](CHANGELOG.md) | Version history |
| [THIRD-PARTY-NOTICES/](THIRD-PARTY-NOTICES) | libpq (PostgreSQL License) and OpenSSL (Apache-2.0) |

## Repository layout

```
postgresql/                 plug-in source (CMake project)
  postgresql-4dplugin.cpp   4D command handlers and PluginMain
  src/plugin/               4D parameter adapter (text, BLOB)
  src/pgsql/                libpq engine: handles, conversions, LOBs, bulk
  src/core/                 UTF-8/16, value parsing, registries, file I/O
  tests/                    unit, integration and 4D-adapter tests
  postgresql-test/          4D project run by tool4d
  manifest.json             command declarations (order = selectors)
  constants.xlf             constants
4D-Plugin-SDK/              4D Plugin SDK (submodule)
4d-plugin-template/         CI/release pipeline source (submodule)
```

## License

MIT, see [LICENSE](LICENSE). Bundled third-party components are listed in
[THIRD-PARTY-NOTICES/](THIRD-PARTY-NOTICES). This project is not affiliated
with the PostgreSQL Global Development Group.
