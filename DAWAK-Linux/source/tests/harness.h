// The smallest thing that can fail a build. No test framework: one executable
// per test, exit code 0 for pass and 1 for fail, so CTest and CI read it
// without a plugin.
#pragma once

#include <cstdio>
#include <string>

namespace dawaktest {

inline int g_failures = 0;

inline void check(bool condition, const std::string &what)
{
    if (condition) {
        std::printf("  ok   %s\n", what.c_str());
    } else {
        std::printf("  FAIL %s\n", what.c_str());
        ++g_failures;
    }
}

inline int result(const char *name)
{
    if (g_failures == 0) {
        std::printf("%s: PASS\n", name);
        return 0;
    }
    std::printf("%s: FAIL (%d checks)\n", name, g_failures);
    return 1;
}

} // namespace dawaktest
