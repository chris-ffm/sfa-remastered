#pragma once

// Minimal test framework without third party library.
//   TEST(name) { CHECK(a == b); CHECK_THROWS(expr, Typ); }
//   SKIP("reason") – report the test as skipped

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace test {

struct Case {
    const char* name;
    std::function<void()> fn;
};

inline std::vector<Case>& registry() {
    static std::vector<Case> r;
    return r;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) { registry().push_back({name, std::move(fn)}); }
};

struct Failure {
    std::string message;
};
struct Skipped {
    std::string reason;
};

inline int& checks() {
    static int n = 0;
    return n;
}

} // namespace test

#define TEST_CAT2(a, b) a##b
#define TEST_CAT(a, b) TEST_CAT2(a, b)
#define TEST(name)                                                                                  \
    static void TEST_CAT(test_fn_, __LINE__)();                                                     \
    static test::Registrar TEST_CAT(test_reg_, __LINE__)(name, TEST_CAT(test_fn_, __LINE__));        \
    static void TEST_CAT(test_fn_, __LINE__)()

#define CHECK(cond)                                                                                 \
    do {                                                                                            \
        ++test::checks();                                                                           \
        if (!(cond)) throw test::Failure{std::string(__FILE__) + ":" + std::to_string(__LINE__) + ": " #cond}; \
    } while (0)

#define CHECK_THROWS(expr, type)                                                                    \
    do {                                                                                            \
        ++test::checks();                                                                           \
        bool thrown_ = false;                                                                       \
        try { (void)(expr); } catch (const type&) { thrown_ = true; }                               \
        if (!thrown_) throw test::Failure{std::string(__FILE__) + ":" + std::to_string(__LINE__) + ": expected " #type " at " #expr}; \
    } while (0)

#define SKIP(reason) throw test::Skipped{reason}
