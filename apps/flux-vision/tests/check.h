#pragma once

/* The tests' own small harness: a test is a function, a failed check says
 * where, and the program ends with how many failed. */

#include <cmath>
#include <cstdio>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <QString>

inline std::ostream &operator<<(std::ostream &out, const QString &text) { return out << text.toStdString(); }

struct Test {
    std::string name;
    std::function<void()> run;
};
inline std::vector<Test> &tests() { static std::vector<Test> list; return list; }
inline int &failures() { static int count = 0; return count; }
struct Register {
    Register(const char *name, std::function<void()> run) { tests().push_back({name, std::move(run)}); }
};

#define TEST(name)                                                                                                     \
    static void name();                                                                                                \
    static const Register register_##name{#name, name};                                                               \
    static void name()
#define CHECK(what)                                                                                                    \
    do {                                                                                                               \
        if (!(what)) {                                                                                                 \
            ++failures();                                                                                              \
            std::printf("  %s:%d: %s\n", __FILE__, __LINE__, #what);                                                   \
        }                                                                                                              \
    } while (0)
#define CHECK_EQ(a, b)                                                                                                 \
    do {                                                                                                               \
        const auto x = (a);                                                                                            \
        const auto y = (b);                                                                                            \
        if (!(x == decltype(x)(y))) {                                                                                  \
            ++failures();                                                                                              \
            std::ostringstream text;                                                                                   \
            text << "  " << __FILE__ << ":" << __LINE__ << ": " << #a << " is " << x << ", not " << y;                 \
            std::puts(text.str().c_str());                                                                             \
        }                                                                                                              \
    } while (0)
#define CHECK_NEAR(a, b, by)                                                                                           \
    do {                                                                                                               \
        const double x = (a), y = (b);                                                                                 \
        if (!(std::abs(x - y) <= (by))) {                                                                              \
            ++failures();                                                                                              \
            std::printf("  %s:%d: %s is %g, not %g\n", __FILE__, __LINE__, #a, x, y);                                  \
        }                                                                                                              \
    } while (0)

/* Runs those whose name holds the argument given; all without one. */
inline int run_tests(int argc, char **argv)
{
    const std::string only = argc > 1 ? argv[1] : "";
    int bad = 0;
    for (const Test &test : tests()) {
        if (!only.empty() && test.name.find(only) == std::string::npos)
            continue;
        const int before = failures();
        test.run();
        const bool ok = failures() == before;
        bad += !ok;
        std::printf("%s %s\n", ok ? "PASS" : "FAIL", test.name.c_str());
        std::fflush(stdout);
    }
    return bad ? 1 : 0;
}
