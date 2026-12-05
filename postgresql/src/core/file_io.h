// Platform file access for Large Object import/export.
//
// Paths arrive from 4D as UTF-8 (converted from UTF-16 by the adapter).
//  * Windows: converted to UTF-16 and opened with _wfopen, so non-ANSI paths
//    work regardless of the system code page.
//  * macOS: a path that does not start with '/' and contains ':' is treated
//    as a 4D/HFS system path ("Macintosh HD:Users:me:file") and converted to
//    POSIX with CoreFoundation; POSIX paths are used as is.
//  * Other POSIX systems: used as is.
// libpq's lo_import/lo_export are deliberately not used: they open files
// with narrow, code-page dependent APIs on Windows.
#pragma once

#include <cstdio>
#include <string>

namespace pgsql {

class File {
public:
    File() = default;
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File();

    // mode: "rb" or "wb". Returns false and sets errorMessage on failure.
    bool open(const std::string& utf8Path, const char* mode, std::string& errorMessage);
    // Reads up to `capacity` bytes. Returns bytes read; sets error on failure.
    size_t read(void* buffer, size_t capacity, bool& error);
    bool write(const void* buffer, size_t length);
    // Flushes and closes; returns false if either fails.
    bool close();

private:
    std::FILE* fp_ = nullptr;
};

// Converts a 4D path to a native path (see header comment). Returns false if
// the path is empty, contains NUL, or cannot be converted.
bool toNativePath(const std::string& utf8Path, std::string& nativeUtf8Path);

// Best-effort removal of a partially written export file.
void removeFile(const std::string& utf8Path);

}  // namespace pgsql
