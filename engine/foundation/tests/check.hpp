#pragma once

#include <cstdio>

namespace test {
inline int failures = 0;

inline void check(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "check failed at line %d\n", line);
    ++failures;
}
}

#define CHECK(condition) ::test::check((condition), __LINE__)
