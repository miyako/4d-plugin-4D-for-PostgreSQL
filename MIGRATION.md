# Migrating from the original 4D for PostgreSQL

## Installation

1. Quit 4D.
2. **Remove the original plug-in** (`4D for PostgreSQL.bundle` or its
   Windows folder) from every `Plugins` folder the application uses: the
   database's own `Plugins` folder and the 4D application's. The replacement
   registers the same plug-in name and command names, so the two cannot be
   loaded together.
3. Copy `postgresql.bundle` into the database's `Plugins` folder. The same
   bundle contains the macOS (arm64 + x86_64) and Windows x64 binaries.
4. Start 4D. The commands appear in the *PostgreSQL* theme.

Requirements: 4D v21.1 or later; PostgreSQL servers supported by libpq 18
(PostgreSQL 9.3 and later can be reached; current releases are tested).

## Code changes

Most code runs unchanged. Review these points (details in
[COMPATIBILITY.md](COMPATIBILITY.md)):

| Area | What to check |
|---|---|
| Registration | `PGSQL_Register` always returns 0. There is no demo mode and old serial numbers are neither needed nor validated. Calls can stay or be removed. |
| `PGSQL_GetPassword` | Returns `PGSQL_ERR_UNSUPPORTED` and an empty string. Keep the password in your own (protected) storage if you need it again. |
| Integer variables | Indexes and outputs are Longints. Integer variables still work (they are 32-bit in v21). |
| Error codes | Failures are negative `PGSQL_ERR_*` constants. Code that only tests `#0` keeps working. |
| `PGSQL_Execute` with failing SQL | Now returns a result ID whose status is `PGRES_FATAL_ERROR`. Check `PGSQL_GetResultStatus` and close the result. Code that tested `$res=0` for SQL errors must check the status instead. |
| Results after `PGSQL_ResetConn`/`PGSQL_Close` | Result IDs of that connection become invalid. Read results before resetting. |
| Text encoding | Everything is Unicode. Remove any manual Mac Roman/Latin-1 conversion; the server must be able to send UTF8 (every PostgreSQL encoding converts, except `SQL_ASCII` databases holding non-UTF-8 bytes, which now fail with `PGSQL_ERR_UNICODE`). |
| `tty` parameter | Ignored. |
| Connect timeout | 30 seconds by default (set `connect_timeout` in a connection string in the *database* parameter to change it). |
| `PGSQL_EscapeBytea` | Output is the hex format `\x…`. Put it in a standard `'…'` literal (not `E'…'`). Servers older than 9.0 cannot read it. |
| Large Objects | Each command commits its own transaction when none is open, and stays inside yours when you opened one. |
| NULL | Typed getters return `PGSQL_ERR_NULL_VALUE` for NULL. Test it, or use `PGSQL_IsFieldDataNull`. |
| TLS | Pass a connection string as *database*, e.g. `"dbname=app sslmode=verify-full sslrootcert=/path/root.crt"`. See [SECURITY.md](SECURITY.md). |

## Preemptive processes

As with the original, commands are not thread-safe for 4D: call them from
cooperative processes (or a worker running cooperatively).
