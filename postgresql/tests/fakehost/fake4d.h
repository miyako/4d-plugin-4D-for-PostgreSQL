// Test double for the 4D runtime (Linux test builds only).
//
// It implements the subset of the 4D Plugin API that the adapter uses, with
// the same parameter memory layout as the SDK's 4DPluginAPI.c (an array of
// pointers in PluginBlock::fParameters; sLONG_PTR results; PA_Unistring* for
// Text), so the real PluginMain and command handlers run unmodified.
//
// This is native evidence about the adapter's own logic (selector table,
// parameter indexes, conversions, array filling, BLOB staging). It is NOT
// 4D host qualification: run the 4D test project under tool4d/4D for that.
#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "4DPluginAPI.h"

namespace fake4d {

void setProcessNumber(int32_t n);
size_t liveHandles();  // PA_Handle allocations not yet disposed

class Call {
public:
    Call();
    ~Call();
    Call(const Call&) = delete;
    Call& operator=(const Call&) = delete;

    // Parameter builders, in order (parameter 1 first).
    Call& longint(int32_t v);
    Call& real(double v);
    Call& text(const std::string& utf8);
    Call& rawText(const std::u16string& utf16);
    Call& date(int16_t d = 0, int16_t m = 0, int16_t y = 0);
    Call& blob(const std::vector<unsigned char>& bytes);
    Call& array(PA_VariableKind kind, int32_t elements = 0);

    // Runs the command named `name` (looked up in the plug-in command table).
    Call& run(const char* name);

    int64_t resultLong() const;
    std::string resultText() const;
    int32_t outLong(int index) const;
    double outReal(int index) const;
    std::string outText(int index) const;
    PA_Date outDate(int index) const;
    std::vector<unsigned char> outBlob(int index) const;
    bool outBlobIsNull(int index) const;

    // Array element accessors (element 0..n). `index` is the parameter index.
    int32_t arraySize(int index) const;
    int32_t arrayLong(int index, int32_t el) const;     // Integer/Longint/Boolean
    double arrayReal(int index, int32_t el) const;
    PA_Date arrayDate(int index, int32_t el) const;
    std::string arrayText(int index, int32_t el) const;

private:
    struct Slot;
    std::deque<std::unique_ptr<Slot>> slots_;
    std::vector<void*> pointers_;
    PluginBlock block_{};
    sLONG_PTR resultLong_ = 0;
    PA_Unistring resultText_{};
    PA_Unistring* resultTextPtr_ = &resultText_;
    Slot& add();
    Slot& slot(int index) const;
};

}  // namespace fake4d
