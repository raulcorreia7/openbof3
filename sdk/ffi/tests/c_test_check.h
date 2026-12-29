#ifndef OPENBOF_C_TEST_CHECK_H
#define OPENBOF_C_TEST_CHECK_H

#include <stdio.h>

static int c_test_fail(const char* file, int line, const char* expr) {
    (void)fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expr);
    return 1;
}

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) return c_test_fail(__FILE__, __LINE__, #cond);                                                    \
    } while (0)
#define CHECK_EQ(a, b) CHECK((a) == (b))
#define CHECK_FAIL(cond)                                                                                               \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            (void)c_test_fail(__FILE__, __LINE__, #cond);                                                              \
            goto fail;                                                                                                 \
        }                                                                                                              \
    } while (0)
#define CHECK_FAIL_EQ(a, b) CHECK_FAIL((a) == (b))

#endif
