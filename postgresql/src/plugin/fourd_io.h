// Typed 4D parameter helpers. Only SDK functions declared in
// 4D-Plugin-SDK/4D Plugin API/4DPluginAPI.h (pinned submodule) are used.
//
// Parameter indexes are 1-based, as in the SDK.
//  * Text in:  PA_GetStringParameter -> UTF-16 -> strict UTF-8.
//  * Text out: PA_SetUnistring on the parameter's PA_Unistring (the SDK
//              documents this for &T parameters; there is no
//              PA_SetStringParameter). The caller passes a variable, as in
//              the legacy plug-in, not a pointer.
//  * BLOB in:  PA_GetBlobHandleParameter + PA_GetHandleSize + lock/unlock.
//  * BLOB out: staged PA_NewHandle copy, then PA_SetBlobHandleParameter
//              (ownership passes to 4D); a null handle clears the BLOB.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "4DPluginAPI.h"
#include "../core/error_codes.h"

namespace fourd {

// Reads a Text parameter. Returns false if it is not valid UTF-16.
bool getText(PA_PluginParameters params, short index, std::string& utf8);

// Writes UTF-8 text to a Text parameter. Strict: invalid UTF-8 writes an
// empty string and returns kUnicode. `lossy` substitutes U+FFFD instead
// (for diagnostic messages only).
pgsql::ErrorCode setText(PA_PluginParameters params, short index, const std::string& utf8,
                         bool lossy = false);
void returnText(PA_PluginParameters params, const std::string& utf8, bool lossy);

// Copies a BLOB parameter's bytes.
void getBlob(PA_PluginParameters params, short index, std::vector<unsigned char>& out);

// Replaces a BLOB parameter. Returns kOverflow for > 2 GB, kOutOfMemory if
// 4D cannot allocate the handle (the BLOB is then cleared).
pgsql::ErrorCode setBlob(PA_PluginParameters params, short index, const unsigned char* data,
                         size_t length);
inline pgsql::ErrorCode setBlob(PA_PluginParameters params, short index,
                                const std::vector<unsigned char>& v) {
    return setBlob(params, index, v.data(), v.size());
}

// UTF-8 -> NUL-terminated UTF-16 for the SDK.
bool toUnichars(const std::string& utf8, std::u16string& out, bool lossy);

}  // namespace fourd
