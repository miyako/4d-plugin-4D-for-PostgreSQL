# Building

## Pinned inputs

| Input | Pin | Where |
|---|---|---|
| 4D Plugin SDK | submodule `4D-Plugin-SDK` @ `ad7944bc7a13d93db8097c4c8ff55ba2f6e36f86` | `.gitmodules` |
| Pipeline template | submodule `4d-plugin-template` @ `283640da2789c18b3e8d482aa65a980bb0955e36` | `.gitmodules` |
| PostgreSQL (libpq, macOS) | tag `REL_18_7`, verified commit `f5c41f6681c910b3f69951bf6fb97c6d74605d25` | `postgresql/cmake/Libpq.cmake` |
| OpenSSL (macOS) | 3.5.10, SHA-256 `809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03` | `postgresql/cmake/Libpq.cmake` |
| libpq + OpenSSL (Windows) | vcpkg `builtin-baseline` `486a3d0c50d99d9a58d1bbe479a846f62d831c6f` (libpq 18.4, OpenSSL 3.5.10) | `vcpkg.json` |
| Plug-in version | `VERSION` | drives bundle versions and release tags |

The built plug-in links libpq, libpgcommon, libpgport, libssl and libcrypto
**statically**: the macOS Mach-O imports only `/usr/lib` and `/System/Library`,
and the Windows 4DX imports only system DLLs (including `secur32`, `ws2_32`,
`crypt32`, `advapi32`, `wldap32`). Nothing else ships next to the binary.

Clone with submodules:

```bash
git clone --recurse-submodules https://github.com/miyako/4d-plugin-4D-for-PostgreSQL.git
```

## macOS (universal arm64 + x86_64)

Tools: Xcode (clang, `make`, `lipo`, plus the `flex`, `bison` and `perl` the
command-line tools provide), CMake ≥ 3.20, Git and network access to GitHub.

```bash
cmake -S postgresql -B postgresql/build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
```

```bash
cmake --build postgresql/build --config Release --parallel
```

The first build clones PostgreSQL at the pinned tag (and fails unless `HEAD` is
the pinned commit), downloads and hash-checks OpenSSL, builds both once per
architecture out of tree, and merges the slices with `lipo`. The plug-in is
written to `postgresql/postgresql-test/Plugins/postgresql.bundle`.

## Windows x64

Tools: Visual Studio 2022 (MSVC x64), CMake ≥ 3.20, Git, and a vcpkg checkout
at the pinned baseline.

```powershell
git clone https://github.com/microsoft/vcpkg $env:VCPKG_ROOT; git -C $env:VCPKG_ROOT checkout 486a3d0c50d99d9a58d1bbe479a846f62d831c6f; & $env:VCPKG_ROOT\bootstrap-vcpkg.bat
```

```powershell
& $env:VCPKG_ROOT\vcpkg install --x-manifest-root=. --overlay-triplets=vcpkg-triplets --triplet x64-windows-static-release --host-triplet x64-windows-release-host --x-install-root=postgresql/build/vcpkg_installed
```

```powershell
cmake -S postgresql -B postgresql/build -A x64 "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" -DVCPKG_TARGET_TRIPLET=x64-windows-static-release -DVCPKG_HOST_TRIPLET=x64-windows-release-host "-DVCPKG_OVERLAY_TRIPLETS=$PWD/vcpkg-triplets" "-DVCPKG_INSTALLED_DIR=$PWD/postgresql/build/vcpkg_installed" -DVCPKG_MANIFEST_MODE=OFF -DVCPKG_MANIFEST_INSTALL=OFF
```

```powershell
cmake --build postgresql/build --config Release --parallel
```

These are the commands the generated **Build and Test** workflow runs. The
static CRT (`/MT`) is used for the plug-in and every dependency. The 4DX is
written to `postgresql/postgresql-test/Plugins/postgresql/Contents/Windows64/`.

## Linux (core and tests only)

4D plug-ins exist for macOS and Windows only. On Linux the core library and the
native tests build against an installed libpq (`-DPGSQL_LIBPQ=SYSTEM`, the
default), or against the same from-source recipe as macOS with
`-DPGSQL_LIBPQ=BUILD` (needs `flex`, `bison`, `perl`, `make`).

```bash
cmake -S postgresql -B build -DCMAKE_BUILD_TYPE=Debug -DPGSQL_SANITIZE=ON
```

```bash
cmake --build build -j
```

## Build options

| Option | Default | Effect |
|---|---|---|
| `PGSQL_LIBPQ` | `BUILD` (macOS), `VCPKG` (Windows), `SYSTEM` (other) | How libpq is obtained. Only `BUILD`/`VCPKG` produce distributable binaries. |
| `PGSQL_BUILD_TESTS` | `ON` | Native unit, integration and adapter tests. |
| `PGSQL_SANITIZE` | `OFF` | ASan + UBSan for the core and tests (clang/gcc). |
| `PGSQL_EXPOSE_PASSWORD` | `OFF` | Lets `PGSQL_GetPassword` return the password (see SECURITY.md). |

## Updating dependencies

* **libpq (macOS):** change `PGSQL_POSTGRES_TAG` and `PGSQL_POSTGRES_COMMIT`
  together (`git ls-remote https://github.com/postgres/postgres refs/tags/REL_18_*`).
* **OpenSSL (macOS):** change version and SHA-256 together, from the release's
  published `.sha256`.
* **Windows:** raise `builtin-baseline` in `vcpkg.json` (or add an `overrides`
  entry for a security fix).
* Update `THIRD-PARTY-NOTICES/` and the table above in the same commit.

## CI and releases

`.github/workflows/` is generated from `.github/plugin-pipeline.json` by the
pinned template (see [AGENTS.md](AGENTS.md)):

```bash
python3 4d-plugin-template/scripts/generate_plugin_pipeline.py --config .github/plugin-pipeline.json --output "$PWD" --check
```

**Build and Test** builds both platforms, runs the native tests and the tool4d
test project, and validates the combined package. Releases (**Bump version**,
then **Build**) sign and notarize the macOS bundle; Windows binaries are
unsigned.
