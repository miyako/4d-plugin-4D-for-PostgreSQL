# Security

## Reporting a vulnerability

Please report vulnerabilities privately through GitHub's
[security advisories](https://github.com/miyako/4d-plugin-4D-for-PostgreSQL/security/advisories/new) for this repository, not in
public issues.

## TLS

The plug-in links libpq with OpenSSL, so every libpq TLS setting is available.
Pass them in a connection string as the *database* parameter of
`PGSQL_Connect`, or through the `PGSSLMODE`/`PGSSLROOTCERT` environment
variables:

```4d
$conn:=PGSQL_Connect(""; ""; ""; ""; \
  "host=db.example.com dbname=app sslmode=verify-full sslrootcert=/path/to/root.crt"; \
  "app_user"; $password)
```

* libpq's default `sslmode` is `prefer`: it encrypts when the server offers TLS
  but **does not verify** the server certificate and falls back to plain text.
  The plug-in does not change that default (doing so would break existing
  deployments), and it never disables verification you ask for.
* For connections over untrusted networks use `sslmode=verify-full` with a
  root certificate. `sslrootcert=system` uses the operating system's store via
  OpenSSL's default paths: on macOS the binary looks in `/etc/ssl` (which
  contains `cert.pem`); on Windows OpenSSL has no access to the system store,
  so give an explicit `sslrootcert` file.
* Client certificates (`sslcert`, `sslkey`) and `sslnegotiation=direct` work as
  documented for libpq 18.

## Credentials

* The plug-in never logs connection parameters, passwords or SQL.
* `PGSQL_GetPassword` is **disabled** in default builds and returns
  `PGSQL_ERR_UNSUPPORTED`: returning a stored plaintext password to any code in
  the application is not needed for normal use. Building with
  `-DPGSQL_EXPOSE_PASSWORD=ON` re-enables it for applications that relied on it;
  that is a product-owner decision.
* libpq keeps the password in memory for `PGSQL_ResetConn` until the connection
  is closed.
* Prefer a password file (`PGPASSFILE`), a service file or SCRAM
  authentication over passwords embedded in 4D code.

## SQL injection

`PGSQL_Execute` and `PGSQL_ExecuteWithBlob` send SQL text exactly as given,
like the legacy plug-in. **Never concatenate untrusted values into SQL.**
Validate them, or quote them on the server side (`quote_literal`,
`quote_ident`, `format('%L', …)`), and use `PGSQL_EscapeBytea` only for bytea
literals. The plug-in rejects SQL containing NUL characters. A future
parameterized command will use `PQexecParams`.

## Large Object file paths

`PGSQL_ImportLOB` and `PGSQL_ExportLOB` read and write any local path the 4D
process can access, with the 4D user's file permissions. Do not pass paths that
come from untrusted input without restricting them to an expected folder.
`PGSQL_ExportLOB` overwrites an existing file and removes it if the export
fails.

## Hardening in the implementation

* Every handle and index is validated; a stale or forged ID returns an error.
* All allocations, conversions, libpq calls and file operations are checked.
* No C++ exception crosses the plug-in boundary (`dispatch` catches all and maps
  them to `PGSQL_ERR_INTERNAL`/`PGSQL_ERR_OUT_OF_MEMORY`).
* Sizes that do not fit 4D's 32-bit types are reported as
  `PGSQL_ERR_OVERFLOW`, never truncated.
* UTF-8/UTF-16 conversion rejects overlong forms, surrogates and out-of-range
  code points.
* Tests run under AddressSanitizer and UndefinedBehaviorSanitizer
  (`-DPGSQL_SANITIZE=ON`).
* Dependencies are pinned: PostgreSQL by tag and verified commit, OpenSSL by
  release URL and SHA-256 (macOS), vcpkg by baseline commit (Windows). Raise
  them for security releases; see BUILDING.md.

Not yet done: fuzzing of the bytea decoder, UTF-8 conversion and numeric parsers
(required by the specification before release).
