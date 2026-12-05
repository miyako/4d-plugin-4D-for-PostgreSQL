#include "fake4d.h"

#include <cstdlib>
#include <cstring>
#include <map>
#include <stdexcept>

#include "../../postgresql-4dplugin.h"
#include "../../src/core/utf.h"

// ------------------------------------------------------------------ runtime

namespace {

PA_ErrorCode gLastError = eER_NoErr;
int32_t gProcess = 1;
std::map<PA_Handle, PA_long32>& handles() {
    static std::map<PA_Handle, PA_long32> m;
    return m;
}

PA_Handle newHandle(PA_long32 len) {
    char** h = static_cast<char**>(std::malloc(sizeof(char*)));
    if (!h) return nullptr;
    *h = static_cast<char*>(std::calloc(len > 0 ? static_cast<size_t>(len) : 1, 1));
    handles()[h] = len;
    return h;
}

void disposeHandle(PA_Handle h) {
    if (!h) return;
    auto it = handles().find(h);
    if (it == handles().end()) throw std::logic_error("dispose of unknown handle");
    std::free(*h);
    std::free(h);
    handles().erase(it);
}

size_t unicharLen(const PA_Unichar* s) {
    size_t n = 0;
    while (s && s[n]) ++n;
    return n;
}

PA_Unistring makeUnistring(const PA_Unichar* s) {
    PA_Unistring u{};
    const size_t n = unicharLen(s);
    u.fLength = static_cast<PA_long32>(n);
    u.fString = static_cast<PA_Unichar*>(std::calloc(n + 1, sizeof(PA_Unichar)));
    if (n) std::memcpy(u.fString, s, n * sizeof(PA_Unichar));
    return u;
}

void freeUnistring(PA_Unistring& u) {
    std::free(u.fString);
    u = PA_Unistring{};
}

size_t elementSize(char type) {
    switch (type) {
        case eVK_ArrayInteger: return sizeof(short);
        case eVK_ArrayLongint: return sizeof(PA_long32);
        case eVK_ArrayReal: return sizeof(double);
        case eVK_ArrayDate: return sizeof(PA_Date);
        case eVK_ArrayUnicode: return sizeof(PA_Unistring);
        case eVK_ArrayBoolean: return 1;  // fake representation: one byte per element
        default: return 0;
    }
}

template <class T>
T* elements(const PA_Variable& ar) {
    return reinterpret_cast<T*>(*ar.uValue.fArray.fData);
}

bool validElement(const PA_Variable& ar, char type, PA_long32 i) {
    return ar.fType == type && ar.uValue.fArray.fData && i >= 0 && i <= ar.uValue.fArray.fNbElements;
}

}  // namespace

// Definitions of SDK functions (declared extern "C" by 4DPluginAPI.h).

PA_ErrorCode PA_GetLastError() { return gLastError; }
PA_long32 PA_GetCurrentProcessNumber() { return gProcess; }

PA_Handle PA_NewHandle(PA_long32 len) {
    gLastError = eER_NoErr;
    PA_Handle h = newHandle(len);
    if (!h) gLastError = eER_NotEnoughMemory;
    return h;
}
void PA_DisposeHandle(PA_Handle h) { disposeHandle(h); }
PA_long32 PA_GetHandleSize(PA_Handle h) {
    auto it = handles().find(h);
    return it == handles().end() ? 0 : it->second;
}
char* PA_LockHandle(PA_Handle h) { return h ? *h : nullptr; }
void PA_UnlockHandle(PA_Handle) {}

PA_Unichar* PA_GetUnistring(PA_Unistring* u) { return u ? u->fString : nullptr; }
PA_long32 PA_GetUnistringLength(PA_Unistring* u) { return u ? u->fLength : 0; }
PA_Unistring PA_CreateUnistring(PA_Unichar* s) { return makeUnistring(s); }
void PA_DisposeUnistring(PA_Unistring* u) {
    if (u) freeUnistring(*u);
}
void PA_SetUnistring(PA_Unistring* u, PA_Unichar* s) {
    PA_Unistring fresh = makeUnistring(s);
    freeUnistring(*u);
    *u = fresh;
}

// Parameter access: same layout as 4DPluginAPI.c.
PA_long32 PA_GetLongParameter(PA_PluginParameters p, short i) {
    return *((static_cast<PA_long32**>(p->fParameters))[i - 1]);
}
PA_Unistring* PA_GetStringParameter(PA_PluginParameters p, short i) {
    return (static_cast<PA_Unistring**>(p->fParameters))[i - 1];
}
PA_Handle PA_GetBlobHandleParameter(PA_PluginParameters p, short i) {
    return *((static_cast<PA_Handle**>(p->fParameters))[i - 1]);
}
PA_Variable PA_GetVariableParameter(PA_PluginParameters p, short i) {
    return *((static_cast<PA_Variable**>(p->fParameters))[i - 1]);
}
void PA_SetLongParameter(PA_PluginParameters p, short i, PA_long32 v) {
    *((static_cast<PA_long32**>(p->fParameters))[i - 1]) = v;
}
void PA_SetDoubleParameter(PA_PluginParameters p, short i, double v) {
    *((static_cast<double**>(p->fParameters))[i - 1]) = v;
}
void PA_SetDateParameter(PA_PluginParameters p, short i, short d, short m, short y) {
    PA_Date* pd = (static_cast<PA_Date**>(p->fParameters))[i - 1];
    pd->fDay = d;
    pd->fMonth = m;
    pd->fYear = y;
}
void PA_SetBlobHandleParameter(PA_PluginParameters p, short i, PA_Handle h) {
    // Like the SDK: assigns the slot, does not dispose the previous handle.
    *((static_cast<PA_Handle**>(p->fParameters))[i - 1]) = h;
}
void PA_SetVariableParameter(PA_PluginParameters p, short i, PA_Variable v, char clear) {
    PA_Variable* slot = (static_cast<PA_Variable**>(p->fParameters))[i - 1];
    if (clear) throw std::logic_error("adapter must not clear array parameters");
    *slot = v;
}
void PA_ReturnLong(PA_PluginParameters p, PA_long32 v) {
    *static_cast<sLONG_PTR*>(p->fResult) = static_cast<sLONG_PTR>(v);
}
void PA_ReturnString(PA_PluginParameters p, PA_Unichar* s) {
    PA_SetUnistring(*static_cast<PA_Unistring**>(p->fResult), s);
}

PA_VariableKind PA_GetVariableKind(PA_Variable v) { return static_cast<PA_VariableKind>(v.fType); }
PA_long32 PA_GetArrayNbElements(PA_Variable ar) {
    return elementSize(ar.fType) ? ar.uValue.fArray.fNbElements : -1;
}
void PA_ResizeArray(PA_Variable* ar, PA_long32 nb) {
    const size_t es = elementSize(ar->fType);
    if (!es || nb < 0 || !ar->uValue.fArray.fData) return;
    const PA_long32 old = ar->uValue.fArray.fNbElements;
    if (ar->fType == eVK_ArrayUnicode) {
        for (PA_long32 i = nb + 1; i <= old; ++i) freeUnistring(elements<PA_Unistring>(*ar)[i]);
    }
    PA_Handle h = ar->uValue.fArray.fData;
    char* grown = static_cast<char*>(std::realloc(*h, es * static_cast<size_t>(nb + 1)));
    if (!grown) return;
    if (nb > old) std::memset(grown + es * static_cast<size_t>(old + 1), 0, es * static_cast<size_t>(nb - old));
    *h = grown;
    handles()[h] = static_cast<PA_long32>(es * static_cast<size_t>(nb + 1));
    ar->uValue.fArray.fNbElements = nb;
}
void PA_SetIntegerInArray(PA_Variable ar, PA_long32 i, short v) {
    if (validElement(ar, eVK_ArrayInteger, i)) elements<short>(ar)[i] = v;
}
void PA_SetLongintInArray(PA_Variable ar, PA_long32 i, PA_long32 v) {
    if (validElement(ar, eVK_ArrayLongint, i)) elements<PA_long32>(ar)[i] = v;
}
void PA_SetRealInArray(PA_Variable ar, PA_long32 i, double v) {
    if (validElement(ar, eVK_ArrayReal, i)) elements<double>(ar)[i] = v;
}
void PA_SetDateInArray(PA_Variable ar, PA_long32 i, short d, short m, short y) {
    if (validElement(ar, eVK_ArrayDate, i)) elements<PA_Date>(ar)[i] = PA_Date{d, m, y};
}
void PA_SetStringInArray(PA_Variable ar, PA_long32 i, PA_Unistring* u) {
    if (!validElement(ar, eVK_ArrayUnicode, i) || !u) return;
    freeUnistring(elements<PA_Unistring>(ar)[i]);
    elements<PA_Unistring>(ar)[i] = *u;  // ownership moves into the array
}
void PA_SetBooleanInArray(PA_Variable ar, PA_long32 i, char v) {
    if (validElement(ar, eVK_ArrayBoolean, i)) elements<char>(ar)[i] = v ? 1 : 0;
}


// ------------------------------------------------------------------ harness

namespace fake4d {

void setProcessNumber(int32_t n) { gProcess = n; }
size_t liveHandles() { return handles().size(); }

struct Call::Slot {
    char kind = 0;  // 'L', '8', 'T', 'D', 'O', 'Y'
    PA_long32 longint = 0;
    double real = 0;
    PA_Unistring text{};
    PA_Date date{};
    PA_Handle blob = nullptr;
    PA_Handle originalBlob = nullptr;
    PA_Variable var{};
};

Call::Call() = default;

Call::~Call() {
    for (auto& s : slots_) {
        if (s->kind == 'T') freeUnistring(s->text);
        if (s->kind == 'O') {
            if (s->blob && s->blob != s->originalBlob) disposeHandle(s->blob);
            if (s->originalBlob) disposeHandle(s->originalBlob);
        }
        if (s->kind == 'Y') {
            if (s->var.fType == eVK_ArrayUnicode) {
                for (PA_long32 i = 0; i <= s->var.uValue.fArray.fNbElements; ++i)
                    freeUnistring(elements<PA_Unistring>(s->var)[i]);
            }
            disposeHandle(s->var.uValue.fArray.fData);
        }
    }
    freeUnistring(resultText_);
}

Call::Slot& Call::add() {
    slots_.push_back(std::make_unique<Slot>());
    return *slots_.back();
}

Call::Slot& Call::slot(int index) const {
    if (index < 1 || static_cast<size_t>(index) > slots_.size()) throw std::out_of_range("parameter");
    return *slots_[static_cast<size_t>(index - 1)];
}

Call& Call::longint(int32_t v) {
    Slot& s = add();
    s.kind = 'L';
    s.longint = v;
    return *this;
}

Call& Call::real(double v) {
    Slot& s = add();
    s.kind = '8';
    s.real = v;
    return *this;
}

Call& Call::rawText(const std::u16string& u) {
    Slot& s = add();
    s.kind = 'T';
    s.text.fLength = static_cast<PA_long32>(u.size());
    s.text.fString = static_cast<PA_Unichar*>(std::calloc(u.size() + 1, sizeof(PA_Unichar)));
    if (!u.empty()) std::memcpy(s.text.fString, u.data(), u.size() * sizeof(PA_Unichar));
    return *this;
}

Call& Call::text(const std::string& utf8) {
    std::u16string u;
    if (!pgsql::utf8ToUtf16(utf8, u)) throw std::invalid_argument("test text is not UTF-8");
    return rawText(u);
}

Call& Call::date(int16_t d, int16_t m, int16_t y) {
    Slot& s = add();
    s.kind = 'D';
    s.date = PA_Date{d, m, y};
    return *this;
}

Call& Call::blob(const std::vector<unsigned char>& bytes) {
    Slot& s = add();
    s.kind = 'O';
    if (!bytes.empty()) {
        s.blob = newHandle(static_cast<PA_long32>(bytes.size()));
        std::memcpy(*s.blob, bytes.data(), bytes.size());
    }
    s.originalBlob = s.blob;
    return *this;
}

Call& Call::array(PA_VariableKind kind, int32_t n) {
    Slot& s = add();
    s.kind = 'Y';
    s.var.fType = static_cast<char>(kind);
    const size_t es = elementSize(static_cast<char>(kind));
    s.var.uValue.fArray.fNbElements = n;
    s.var.uValue.fArray.fData = newHandle(static_cast<PA_long32>((es ? es : 1) * static_cast<size_t>(n + 1)));
    return *this;
}

Call& Call::run(const char* name) {
    using namespace pgsql_plugin;
    size_t selector = 0;
    ReturnKind kind = ReturnKind::None;
    for (size_t i = 0; i < kCommandCount; ++i) {
        if (std::strcmp(kCommands[i].name, name) == 0) {
            selector = i + 1;
            kind = kCommands[i].returns;
        }
    }
    if (!selector) throw std::invalid_argument(std::string("unknown command ") + name);
    pointers_.clear();
    for (auto& s : slots_) {
        switch (s->kind) {
            case 'L': pointers_.push_back(&s->longint); break;
            case '8': pointers_.push_back(&s->real); break;
            case 'T': pointers_.push_back(&s->text); break;
            case 'D': pointers_.push_back(&s->date); break;
            case 'O': pointers_.push_back(&s->blob); break;
            case 'Y': pointers_.push_back(&s->var); break;
        }
    }
    block_.fParameters = pointers_.data();
    block_.fResult = (kind == ReturnKind::Text) ? static_cast<void*>(&resultTextPtr_)
                                                : static_cast<void*>(&resultLong_);
    block_.fData = nullptr;
    PluginMain(static_cast<PA_long32>(selector), &block_);
    return *this;
}

int64_t Call::resultLong() const { return resultLong_; }

static std::string toUtf8(const PA_Unistring& u) {
    std::string s;
    if (u.fLength > 0 &&
        !pgsql::utf16ToUtf8(reinterpret_cast<const char16_t*>(u.fString), static_cast<size_t>(u.fLength), s))
        throw std::runtime_error("plug-in wrote invalid UTF-16");
    return s;
}

std::string Call::resultText() const { return toUtf8(resultText_); }
int32_t Call::outLong(int i) const { return slot(i).longint; }
double Call::outReal(int i) const { return slot(i).real; }
std::string Call::outText(int i) const { return toUtf8(slot(i).text); }
PA_Date Call::outDate(int i) const { return slot(i).date; }

std::vector<unsigned char> Call::outBlob(int i) const {
    const Slot& s = slot(i);
    if (!s.blob) return {};
    const PA_long32 n = PA_GetHandleSize(s.blob);
    return std::vector<unsigned char>(*s.blob, *s.blob + n);
}

bool Call::outBlobIsNull(int i) const { return slot(i).blob == nullptr; }

int32_t Call::arraySize(int i) const { return slot(i).var.uValue.fArray.fNbElements; }

int32_t Call::arrayLong(int i, int32_t el) const {
    const PA_Variable& v = slot(i).var;
    switch (v.fType) {
        case eVK_ArrayInteger: return elements<short>(v)[el];
        case eVK_ArrayLongint: return elements<PA_long32>(v)[el];
        case eVK_ArrayBoolean: return elements<char>(v)[el];
        default: throw std::logic_error("not an integer array");
    }
}

double Call::arrayReal(int i, int32_t el) const { return elements<double>(slot(i).var)[el]; }
PA_Date Call::arrayDate(int i, int32_t el) const { return elements<PA_Date>(slot(i).var)[el]; }
std::string Call::arrayText(int i, int32_t el) const {
    return toUtf8(elements<PA_Unistring>(slot(i).var)[el]);
}

}  // namespace fake4d
