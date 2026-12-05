# Testing

Three native test programs run under CTest, and a 4D project runs the plug-in
itself in tool4d.

| Suite | What it exercises | Needs |
|---|---|---|
| `pgsql_unit_tests` | UTF-8/UTF-16 conversion, numeric/boolean/date/time parsing and limits, OID mapping, handle registry, error names | nothing |
| `pgsql_integration_tests` | The libpq engine against a real server: connect failure, properties, statuses, COPY, metadata, typed getters, NULL vs empty, Unicode, bytea (all 256 byte values), binary cursors, Large Objects (both transaction modes), bulk paging, reset/close invalidation, connection loss and recovery, concurrent connections | PostgreSQL |
| `pgsql_adapter_tests` | The real command handlers and `PluginMain` against a test double of the 4D runtime (`tests/fakehost`): manifest ↔ selector table, constants ↔ error codes, parameter/return types, outputs on failure, BLOB handle ownership (no leaks), every `GetValues` array type | PostgreSQL for the live part |
| `postgresql-test` (4D) | The packaged plug-in in tool4d: registration, invalid handles, failed connect diagnostics, bytea; live typed values, Unicode, bulk arrays, Large Objects and file export/import when configured | tool4d; PostgreSQL for the live part |

Without a server, the live parts exit with code 77 and CTest reports them as
skipped; nothing is faked.

## PostgreSQL for the tests

Any PostgreSQL 13 or later. A database with a password-authenticated user:

```bash
sudo -u postgres psql -c "CREATE ROLE pgtest LOGIN PASSWORD 'pgtest'" -c "CREATE DATABASE pgtest OWNER pgtest ENCODING 'UTF8' TEMPLATE template0"
```

The connection-loss test calls `pg_terminate_backend` on its own session, which
needs no extra privilege.

## Native tests

```bash
cmake -S postgresql -B build -DCMAKE_BUILD_TYPE=Debug -DPGSQL_SANITIZE=ON
```

```bash
cmake --build build -j
```

```bash
PGSQL_TEST_CONNINFO="host=localhost user=pgtest password=pgtest dbname=pgtest" ctest --test-dir build --output-on-failure
```

`PGSQL_TEST_CONNINFO` is a libpq connection string or URI. Tests create and drop
their own temporary tables and Large Objects. Temporary files go to the build
directory.

## 4D test project

`postgresql/postgresql-test` runs `test_all` at startup in headless mode and
prints `PASS` when every assertion held:

```bash
tool4d --dataless --startup-method=test_all --project="$PWD/postgresql/postgresql-test/Project/postgresql.4DProject"
```

Build the plug-in first (it is written into the project's `Plugins` folder). To
run the live methods, put a connection string in
`postgresql/postgresql-test/Resources/pgsql-test-conninfo.txt` (ignored by Git).
When that file exists, a failed connection fails the run.

A failed `ASSERT` can still exit with status 0 in tool4d; only the exact `PASS`
line means success (the CI action checks both).

## Fixtures

The Unicode fixture of the specification (§15.3) is covered by
`unicode_everywhere` (the specification's Japanese/Korean/Chinese/emoji string
in values, table and column names, server error messages and BLOB-supplied SQL) and by the 4D `test_live` method. Byte
round trips use every byte value 0–255.

## Verified so far

| Configuration | Result |
|---|---|
| Linux x86_64, GCC, ASan+UBSan, system libpq 16, PostgreSQL 16 | all three suites pass |
| Linux x86_64, from-source static libpq 18.7 + OpenSSL 3.5.10, PostgreSQL 16 | all three suites pass |
| macOS universal / Windows x64 builds, tool4d | not yet run (CI) |
| 4D host qualification on macOS and Windows | not yet done |

The bulk-retrieval benchmark of §15.4 (individual getters vs `PGSQL_GetValues`
from 4D) is still to be measured in a 4D host.
