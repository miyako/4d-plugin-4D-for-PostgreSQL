#include "fourd_io.h"

#include <cstring>
#include <limits>

#include "../core/utf.h"

static_assert(sizeof(PA_Unichar) == sizeof(char16_t), "PA_Unichar must be UTF-16");

namespace fourd {

using pgsql::ErrorCode;

bool toUnichars(const std::string& utf8, std::u16string& out, bool lossy) {
    if (lossy) {
        out = pgsql::utf8ToUtf16Lossy(utf8);
    } else if (!pgsql::utf8ToUtf16(utf8, out)) {
        out.clear();
        return false;
    }
    return true;
}

bool getText(PA_PluginParameters params, short index, std::string& utf8) {
    utf8.clear();
    PA_Unistring* ustr = PA_GetStringParameter(params, index);
    if (!ustr) return true;
    const PA_Unichar* chars = PA_GetUnistring(ustr);
    const PA_long32 len = PA_GetUnistringLength(ustr);
    if (!chars || len <= 0) return true;
    return pgsql::utf16ToUtf8(reinterpret_cast<const char16_t*>(chars), static_cast<size_t>(len),
                              utf8);
}

ErrorCode setText(PA_PluginParameters params, short index, const std::string& utf8, bool lossy) {
    std::u16string u;
    ErrorCode e = pgsql::kOK;
    if (!toUnichars(utf8, u, lossy)) e = pgsql::kUnicode;
    PA_Unistring* ustr = PA_GetStringParameter(params, index);
    if (ustr) PA_SetUnistring(ustr, reinterpret_cast<PA_Unichar*>(const_cast<char16_t*>(u.c_str())));
    return e;
}

void returnText(PA_PluginParameters params, const std::string& utf8, bool lossy) {
    std::u16string u;
    toUnichars(utf8, u, lossy);
    PA_ReturnString(params, reinterpret_cast<PA_Unichar*>(const_cast<char16_t*>(u.c_str())));
}

void getBlob(PA_PluginParameters params, short index, std::vector<unsigned char>& out) {
    out.clear();
    PA_Handle h = PA_GetBlobHandleParameter(params, index);
    if (!h) return;
    const PA_long32 size = PA_GetHandleSize(h);
    if (size <= 0) return;
    char* p = PA_LockHandle(h);
    if (!p) return;
    out.assign(reinterpret_cast<unsigned char*>(p), reinterpret_cast<unsigned char*>(p) + size);
    PA_UnlockHandle(h);
}

ErrorCode setBlob(PA_PluginParameters params, short index, const unsigned char* data,
                  size_t length) {
    if (length > static_cast<size_t>(std::numeric_limits<PA_long32>::max())) {
        PA_SetBlobHandleParameter(params, index, nullptr);
        return pgsql::kOverflow;
    }
    if (length == 0) {
        PA_SetBlobHandleParameter(params, index, nullptr);  // empty BLOB, no allocation
        return pgsql::kOK;
    }
    PA_Handle h = PA_NewHandle(static_cast<PA_long32>(length));
    if (!h || PA_GetLastError() != eER_NoErr) {
        PA_SetBlobHandleParameter(params, index, nullptr);
        return pgsql::kOutOfMemory;
    }
    char* p = PA_LockHandle(h);
    if (!p) {
        PA_DisposeHandle(h);  // never transferred: still ours to dispose
        PA_SetBlobHandleParameter(params, index, nullptr);
        return pgsql::kOutOfMemory;
    }
    std::memcpy(p, data, length);
    PA_UnlockHandle(h);
    PA_SetBlobHandleParameter(params, index, h);  // 4D owns the handle from here
    return pgsql::kOK;
}

}  // namespace fourd
