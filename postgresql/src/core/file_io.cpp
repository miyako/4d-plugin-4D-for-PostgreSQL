#include "file_io.h"

#include <cerrno>
#include <cstring>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <limits.h>
#include <unistd.h>
#else
#include <unistd.h>
#endif

namespace pgsql {

namespace {

#if defined(_WIN32)
bool widen(const std::string& s, std::wstring& out) {
    out.clear();
    if (s.empty()) return true;
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                                      static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return false;
    out.resize(static_cast<size_t>(n));
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()),
                               &out[0], n) == n;
}
#endif

#if defined(__APPLE__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
bool hfsToPosix(const std::string& hfs, std::string& posix) {
    CFStringRef str = CFStringCreateWithBytes(kCFAllocatorDefault,
                                              reinterpret_cast<const UInt8*>(hfs.data()),
                                              static_cast<CFIndex>(hfs.size()),
                                              kCFStringEncodingUTF8, false);
    if (!str) return false;
    CFURLRef url = CFURLCreateWithFileSystemPath(kCFAllocatorDefault, str, kCFURLHFSPathStyle, false);
    CFRelease(str);
    if (!url) return false;
    char buffer[PATH_MAX * 4];
    const Boolean ok = CFURLGetFileSystemRepresentation(url, true, reinterpret_cast<UInt8*>(buffer),
                                                        sizeof(buffer));
    CFRelease(url);
    if (!ok) return false;
    posix.assign(buffer);
    return !posix.empty();
}
#pragma clang diagnostic pop
#endif

}  // namespace

bool toNativePath(const std::string& utf8Path, std::string& native) {
    native.clear();
    if (utf8Path.empty() || utf8Path.find('\0') != std::string::npos) return false;
#if defined(__APPLE__)
    if (utf8Path[0] != '/' && utf8Path.find(':') != std::string::npos) {
        return hfsToPosix(utf8Path, native);
    }
#endif
    native = utf8Path;
    return true;
}

File::~File() {
    if (fp_) std::fclose(fp_);
}

bool File::open(const std::string& utf8Path, const char* mode, std::string& errorMessage) {
    if (fp_) {
        std::fclose(fp_);
        fp_ = nullptr;
    }
    std::string native;
    if (!toNativePath(utf8Path, native)) {
        errorMessage = "invalid file path";
        return false;
    }
#if defined(_WIN32)
    std::wstring wpath, wmode;
    if (!widen(native, wpath) || !widen(mode, wmode)) {
        errorMessage = "file path is not valid UTF-8";
        return false;
    }
    fp_ = _wfopen(wpath.c_str(), wmode.c_str());
#else
    fp_ = std::fopen(native.c_str(), mode);
#endif
    if (!fp_) {
        const int err = errno;
        errorMessage = std::string("cannot open file: ") + std::strerror(err);
        return false;
    }
    return true;
}

size_t File::read(void* buffer, size_t capacity, bool& error) {
    error = false;
    if (!fp_) {
        error = true;
        return 0;
    }
    const size_t n = std::fread(buffer, 1, capacity, fp_);
    if (n < capacity && std::ferror(fp_)) error = true;
    return n;
}

bool File::write(const void* buffer, size_t length) {
    if (!fp_) return false;
    if (length == 0) return true;
    return std::fwrite(buffer, 1, length, fp_) == length;
}

bool File::close() {
    if (!fp_) return true;
    const bool flushed = std::fflush(fp_) == 0;
    const bool closed = std::fclose(fp_) == 0;
    fp_ = nullptr;
    return flushed && closed;
}

void removeFile(const std::string& utf8Path) {
    std::string native;
    if (!toNativePath(utf8Path, native)) return;
#if defined(_WIN32)
    std::wstring wpath;
    if (widen(native, wpath)) _wremove(wpath.c_str());
#else
    std::remove(native.c_str());
#endif
}

}  // namespace pgsql
