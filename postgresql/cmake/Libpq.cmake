# libpq dependency for the plug-in and its tests.
#
# Defines the INTERFACE target `pgsql_libpq` (include dirs + full static link
# closure) according to PGSQL_LIBPQ:
#
#   BUILD  (default on macOS) builds OpenSSL and libpq statically from pinned
#          sources, per architecture, and joins slices with lipo. The result
#          links only system libraries, as the static dependency profile of
#          the plug-in pipeline requires.
#   VCPKG  (default on Windows) uses the vcpkg ports pinned by ../vcpkg.json,
#          installed with the x64-windows-static-release triplet.
#   SYSTEM (default elsewhere) uses an installed libpq (development/tests only;
#          never for a distributed plug-in).
#
# Pinned inputs (also recorded in BUILDING.md and THIRD-PARTY-NOTICES/):
set(PGSQL_OPENSSL_VERSION "3.5.10")
set(PGSQL_OPENSSL_URL
    "https://github.com/openssl/openssl/releases/download/openssl-${PGSQL_OPENSSL_VERSION}/openssl-${PGSQL_OPENSSL_VERSION}.tar.gz")
set(PGSQL_OPENSSL_SHA256 "809c73022dfbda5dc7c6c6908cb838d59cbbace61c02f4e6b5cbf0b3c456ca03")
set(PGSQL_POSTGRES_REPOSITORY "https://github.com/postgres/postgres.git")
set(PGSQL_POSTGRES_TAG "REL_18_7")
set(PGSQL_POSTGRES_COMMIT "f5c41f6681c910b3f69951bf6fb97c6d74605d25")

if(APPLE)
    set(_pgsql_default_libpq BUILD)
elseif(WIN32)
    set(_pgsql_default_libpq VCPKG)
else()
    set(_pgsql_default_libpq SYSTEM)
endif()
set(PGSQL_LIBPQ "${_pgsql_default_libpq}" CACHE STRING "How to obtain libpq: BUILD, VCPKG or SYSTEM")
set_property(CACHE PGSQL_LIBPQ PROPERTY STRINGS BUILD VCPKG SYSTEM)

add_library(pgsql_libpq INTERFACE)

if(PGSQL_LIBPQ STREQUAL "SYSTEM")
    find_package(PostgreSQL REQUIRED)
    target_link_libraries(pgsql_libpq INTERFACE PostgreSQL::PostgreSQL)
    return()
endif()

if(PGSQL_LIBPQ STREQUAL "VCPKG")
    # vcpkg's FindPostgreSQL wrapper adds pgcommon/pgport, OpenSSL and the
    # Windows system libraries (secur32, ws2_32, crypt32...) for static linkage.
    find_package(PostgreSQL REQUIRED)
    target_link_libraries(pgsql_libpq INTERFACE PostgreSQL::PostgreSQL)
    get_target_property(_pgsql_pq_libs PostgreSQL::PostgreSQL INTERFACE_LINK_LIBRARIES)
    if(NOT _pgsql_pq_libs OR _pgsql_pq_libs MATCHES "-NOTFOUND")
        message(FATAL_ERROR "vcpkg libpq did not provide its static link interface")
    endif()
    return()
endif()

if(NOT PGSQL_LIBPQ STREQUAL "BUILD")
    message(FATAL_ERROR "PGSQL_LIBPQ must be BUILD, VCPKG or SYSTEM")
endif()

include(ExternalProject)
find_program(PGSQL_MAKE NAMES gmake make REQUIRED)
find_program(PGSQL_PERL perl REQUIRED)  # PostgreSQL generates headers with Perl
include(ProcessorCount)
ProcessorCount(_pgsql_jobs)
if(_pgsql_jobs EQUAL 0)
    set(_pgsql_jobs 2)
endif()

set(_pgsql_deps "${CMAKE_BINARY_DIR}/deps")

# One shallow clone of the pinned tag, verified against the pinned commit;
# every architecture builds out of tree (VPATH) from it.
ExternalProject_Add(postgres_source
    GIT_REPOSITORY "${PGSQL_POSTGRES_REPOSITORY}"
    GIT_TAG "${PGSQL_POSTGRES_TAG}"
    GIT_SHALLOW TRUE
    GIT_PROGRESS FALSE
    GIT_SUBMODULES ""
    UPDATE_COMMAND ""
    SOURCE_DIR "${_pgsql_deps}/postgres-src"
    CONFIGURE_COMMAND ""
    BUILD_COMMAND ""
    INSTALL_COMMAND ""
    TEST_COMMAND ""
    LOG_DOWNLOAD TRUE)
ExternalProject_Add_Step(postgres_source verify_commit
    COMMAND "${CMAKE_COMMAND}" -DSOURCE_DIR=${_pgsql_deps}/postgres-src
            -DEXPECTED=${PGSQL_POSTGRES_COMMIT}
            -P "${CMAKE_CURRENT_LIST_DIR}/VerifyCommit.cmake"
    DEPENDEES download
    DEPENDERS update
    INDEPENDENT TRUE)

if(APPLE)
    if(CMAKE_OSX_ARCHITECTURES)
        set(_pgsql_archs ${CMAKE_OSX_ARCHITECTURES})
    else()
        set(_pgsql_archs ${CMAKE_HOST_SYSTEM_PROCESSOR})
    endif()
else()
    set(_pgsql_archs native)
endif()

set(_pgsql_libnames libpq.a libpgcommon_shlib.a libpgport_shlib.a libssl.a libcrypto.a)
set(_pgsql_slice_targets)

foreach(_arch IN LISTS _pgsql_archs)
    set(_ssl_prefix "${_pgsql_deps}/${_arch}/openssl")
    set(_pq_prefix "${_pgsql_deps}/${_arch}/libpq")
    set(_cflags "-O2 -fPIC")
    set(_ssl_target "")
    set(_host_flag "")
    set(_libs "")
    if(APPLE)
        if(_arch STREQUAL "arm64")
            set(_ssl_target darwin64-arm64-cc)
            set(_host_flag --host=aarch64-apple-darwin)
        elseif(_arch STREQUAL "x86_64")
            set(_ssl_target darwin64-x86_64-cc)
            set(_host_flag --host=x86_64-apple-darwin)
        else()
            message(FATAL_ERROR "Unsupported macOS architecture ${_arch}")
        endif()
        execute_process(COMMAND xcrun --show-sdk-path OUTPUT_VARIABLE _sdk OUTPUT_STRIP_TRAILING_WHITESPACE)
        set(_cflags "${_cflags} -arch ${_arch} -isysroot ${_sdk}")
        if(CMAKE_OSX_DEPLOYMENT_TARGET)
            set(_cflags "${_cflags} -mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}")
        endif()
        set(_cc "clang")
    else()
        set(_cc "${CMAKE_C_COMPILER}")
        set(_libs "-lpthread -ldl")
    endif()
    if(_ssl_target)
        set(_ssl_configure "<SOURCE_DIR>/Configure" ${_ssl_target})
    else()
        set(_ssl_configure "<SOURCE_DIR>/config")
    endif()

    ExternalProject_Add(openssl_${_arch}
        URL "${PGSQL_OPENSSL_URL}"
        URL_HASH SHA256=${PGSQL_OPENSSL_SHA256}
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        PREFIX "${_pgsql_deps}/${_arch}/openssl-build"
        CONFIGURE_COMMAND ${CMAKE_COMMAND} -E env "CC=${_cc}" "CFLAGS=${_cflags}"
            ${_ssl_configure} no-shared no-module no-tests no-apps no-docs
            # OPENSSLDIR is compiled in: point it at the system store (macOS ships
            # /etc/ssl/cert.pem) so sslrootcert=system works on users' machines
            # and no build-machine path ends up in the binary.
            "--prefix=${_ssl_prefix}" --openssldir=/etc/ssl --libdir=lib
        BUILD_COMMAND ${PGSQL_MAKE} -j${_pgsql_jobs} build_libs
        INSTALL_COMMAND ${PGSQL_MAKE} install_dev
        BUILD_BYPRODUCTS "${_ssl_prefix}/lib/libssl.a" "${_ssl_prefix}/lib/libcrypto.a"
        LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE LOG_OUTPUT_ON_FAILURE TRUE)

    # Client library only: no ICU/readline/zlib/zstd/lz4/GSSAPI/LDAP/NLS, so the
    # static closure is libpq + pgcommon + pgport + OpenSSL + system libraries.
    set(_pq_build "${_pgsql_deps}/${_arch}/libpq-build")
    ExternalProject_Add(libpq_${_arch}
        DEPENDS postgres_source openssl_${_arch}
        DOWNLOAD_COMMAND ""
        SOURCE_DIR "${_pgsql_deps}/postgres-src"
        BINARY_DIR "${_pq_build}"
        CONFIGURE_COMMAND ${CMAKE_COMMAND} -E env "CC=${_cc}" "CFLAGS=${_cflags}" "LIBS=${_libs}"
            # sysconfdir is compiled in (global pg_service.conf; PGSYSCONFDIR
            # overrides it): use /etc rather than a build-machine path.
            "<SOURCE_DIR>/configure" ${_host_flag} "--prefix=${_pq_prefix}" --sysconfdir=/etc
            --with-ssl=openssl "--with-includes=${_ssl_prefix}/include" "--with-libraries=${_ssl_prefix}/lib"
            --without-icu --without-readline --without-zlib --without-zstd --without-lz4
            --without-gssapi --without-ldap --without-libcurl --disable-nls
        # A git checkout lacks the generated headers a release tarball ships
        # (utils/errcodes.h etc.); generate them before building libpq.
        BUILD_COMMAND ${PGSQL_MAKE} -C src/backend generated-headers
            COMMAND ${PGSQL_MAKE} -j${_pgsql_jobs} -C src/interfaces/libpq all-static-lib
        INSTALL_COMMAND ${PGSQL_MAKE} -C src/include install
            COMMAND ${PGSQL_MAKE} -C src/interfaces/libpq install-lib-static
            # libpq's "install" target would also build the shared library;
            # copy the two public headers it installs instead.
            COMMAND ${CMAKE_COMMAND} -E copy "<SOURCE_DIR>/src/interfaces/libpq/libpq-fe.h"
                                             "<SOURCE_DIR>/src/interfaces/libpq/libpq-events.h" "${_pq_prefix}/include/"
            COMMAND ${CMAKE_COMMAND} -E copy "${_pq_build}/src/common/libpgcommon_shlib.a"
                                             "${_pq_build}/src/port/libpgport_shlib.a" "${_pq_prefix}/lib/"
            COMMAND ${CMAKE_COMMAND} -E copy "${_ssl_prefix}/lib/libssl.a"
                                             "${_ssl_prefix}/lib/libcrypto.a" "${_pq_prefix}/lib/"
        BUILD_BYPRODUCTS "${_pq_prefix}/lib/libpq.a"
        LOG_CONFIGURE TRUE LOG_BUILD TRUE LOG_INSTALL TRUE LOG_OUTPUT_ON_FAILURE TRUE)
    list(APPEND _pgsql_slice_targets libpq_${_arch})
    set(_pgsql_first_prefix "${_pgsql_deps}/${_arch}/libpq")
endforeach()

list(LENGTH _pgsql_archs _pgsql_arch_count)
if(_pgsql_arch_count GREATER 1)
    # Join per-architecture archives into universal archives.
    set(_universal "${_pgsql_deps}/universal/lib")
    set(_lipo_commands COMMAND ${CMAKE_COMMAND} -E make_directory "${_universal}")
    set(_universal_libs)
    foreach(_lib IN LISTS _pgsql_libnames)
        set(_inputs)
        foreach(_arch IN LISTS _pgsql_archs)
            list(APPEND _inputs "${_pgsql_deps}/${_arch}/libpq/lib/${_lib}")
        endforeach()
        list(APPEND _lipo_commands COMMAND lipo -create ${_inputs} -output "${_universal}/${_lib}")
        list(APPEND _universal_libs "${_universal}/${_lib}")
    endforeach()
    add_custom_command(OUTPUT ${_universal_libs} ${_lipo_commands}
        DEPENDS ${_pgsql_slice_targets} VERBATIM)
    add_custom_target(pgsql_libpq_build DEPENDS ${_universal_libs})
    set(_pgsql_lib_dir "${_universal}")
else()
    add_custom_target(pgsql_libpq_build DEPENDS ${_pgsql_slice_targets})
    set(_pgsql_lib_dir "${_pgsql_first_prefix}/lib")
endif()

# The include directory must exist at configure time for the INTERFACE target.
file(MAKE_DIRECTORY "${_pgsql_first_prefix}/include")
add_dependencies(pgsql_libpq pgsql_libpq_build)
target_include_directories(pgsql_libpq INTERFACE "${_pgsql_first_prefix}/include")
set(_pgsql_link)
foreach(_lib IN LISTS _pgsql_libnames)
    list(APPEND _pgsql_link "${_pgsql_lib_dir}/${_lib}")
endforeach()
target_link_libraries(pgsql_libpq INTERFACE ${_pgsql_link})
if(NOT APPLE AND NOT WIN32)
    target_link_libraries(pgsql_libpq INTERFACE pthread dl m)
endif()
