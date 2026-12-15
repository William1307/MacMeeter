// SPDX-License-Identifier: GPL-3.0-or-later
// Minimal test framework (no dependencies).
#pragma once

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

inline int g_failures = 0;
inline std::vector<std::pair<std::string, std::function<void()>>>& registry() {
    static std::vector<std::pair<std::string, std::function<void()>>> r;
    return r;
}
struct Register {
    Register(const char* name, std::function<void()> fn) { registry().emplace_back(name, std::move(fn)); }
};
#define TEST(name)                                   \
    static void name();                              \
    static ::Register reg_##name(#name, name);       \
    static void name()
#define CHECK(cond)                                                                   \
    do {                                                                              \
        if (!(cond)) {                                                                \
            std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
            ++g_failures;                                                             \
        }                                                                             \
    } while (0)
#define CHECK_NEAR(a, b, tol)                                                         \
    do {                                                                              \
        const double va = (a), vb = (b);                                              \
        if (std::fabs(va - vb) > (tol)) {                                             \
            std::printf("  FAIL %s:%d: %s = %g, expected %g (+-%g)\n", __FILE__,      \
                        __LINE__, #a, va, vb, double(tol));                           \
            ++g_failures;                                                             \
        }                                                                             \
    } while (0)

