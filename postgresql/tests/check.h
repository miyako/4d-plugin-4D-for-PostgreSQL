// Minimal dependency-free test harness (no network fetch needed in CI).
#pragma once

#include <cstdlib>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace check {

struct Case {
    const char* name;
    std::function<void()> fn;
};

inline std::vector<Case>& cases() {
    static std::vector<Case> v;
    return v;
}
inline int& failures() {
    static int n = 0;
    return n;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) { cases().push_back({name, std::move(fn)}); }
};

inline void fail(const char* file, int line, const std::string& what) {
    ++failures();
    std::cerr << file << ":" << line << ": FAILED: " << what << "\n";
}

template <class A, class B>
void eq(const A& a, const B& b, const char* ea, const char* eb, const char* file, int line) {
    if (!(a == b)) {
        std::ostringstream os;
        os << ea << " == " << eb << " (" << a << " vs " << b << ")";
        fail(file, line, os.str());
    }
}

// Exit code 77 tells CTest the test was skipped (SKIP_RETURN_CODE).
constexpr int kSkip = 77;

inline int runAll(const char* only = nullptr) {
    for (auto& c : cases()) {
        if (only && std::string(only) != c.name) continue;
        const int before = failures();
        try {
            c.fn();
        } catch (const std::exception& e) {
            fail(c.name, 0, std::string("exception: ") + e.what());
        }
        std::cout << (failures() == before ? "ok   " : "FAIL ") << c.name << "\n";
    }
    std::cout << (failures() ? "FAILED" : "PASSED") << " (" << failures() << " failure(s))\n";
    return failures() ? 1 : 0;
}

}  // namespace check

#define TEST(name)                                              \
    static void name();                                         \
    static check::Registrar registrar_##name(#name, name);      \
    static void name()

#define CHECK(c)                                                       \
    do {                                                               \
        if (!(c)) check::fail(__FILE__, __LINE__, #c);                 \
    } while (0)

#define CHECK_EQ(a, b) check::eq((a), (b), #a, #b, __FILE__, __LINE__)
