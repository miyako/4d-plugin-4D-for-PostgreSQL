# Changelog

All notable changes are documented here. Versions follow
[Semantic Versioning](https://semver.org/); the version is the `VERSION` file.

## [0.1.0] - unreleased

First clean-room implementation of the legacy `PGSQL_*` command set.

### Added

- All 48 commands of the 2006 *4D for PostgreSQL* reference guide, with their
  names, parameter order and zero-based indexes.
- Unicode (UTF-8 ↔ UTF-16) end to end, with strict validation.
- Error-code catalogue (`PGSQL_ERR_*`) and constants for connection status and
  Large Object modes.
- Native `PGSQL_GetValues` for Integer, Longint, Real, Date, Text and Boolean
  arrays.
- Large Objects with chunked 64-bit transfer and a documented transaction policy.
- libpq 18.7 and OpenSSL 3.5.10 linked statically on macOS (universal); libpq
  and OpenSSL from a pinned vcpkg baseline on Windows x64.
- Native unit, integration (live PostgreSQL) and 4D-adapter tests; a tool4d test
  project; generated CI and release pipeline.

### Fixed during development

- `PGSQL_EscapeBytea` no longer depends on libpq's process-wide state, which
  made its output differ before and after the first connection (found by the
  tool4d run in CI). It always produces the hex format.

### Known open items

- Product-owner decisions pending: `PGSQL_Register` policy, `PGSQL_GetPassword`
  exposure, Integer → Longint parameters (see COMPATIBILITY.md).
- Not yet qualified in a 4D host on macOS or Windows.
