#ifndef TEST_H
#define TEST_H

#include <stdio.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

static int tests_run = 0;
static int tests_failed = 0;

#define TEST_FAIL(msg)                                                         \
    do {                                                                       \
        printf("\nFAIL %s:%d (%s): %s\n", __FILE__, __LINE__, __func__,        \
               (msg));                                                         \
        return 1;                                                              \
    } while (0)

#define TEST_ASSERT_TRUE(x)                                                    \
    do {                                                                       \
        if (!(x))                                                              \
            TEST_FAIL("assert true failed: " #x);                              \
    } while (0)

#define TEST_ASSERT_EQUAL_INT(exp, got)                                        \
    do {                                                                       \
        int _e = (exp);                                                        \
        int _g = (got);                                                        \
        if (_e != _g) {                                                        \
            TEST_FAIL("integers not equal");                                   \
        }                                                                      \
    } while (0)

#define TEST_ASSERT_EQUAL_STRING(exp, got)                                     \
    do {                                                                       \
        const char *_e = (exp);                                                \
        const char *_g = (got);                                                \
        if ((_e == NULL && _g != NULL) || (_e != NULL && _g == NULL) ||        \
            (_e && _g && strcmp(_e, _g) != 0)) {                               \
            TEST_FAIL("strings not equal");                                    \
        }                                                                      \
    } while (0)

#define TEST_VERIFY(test_fn)                                                   \
    do {                                                                       \
        int _r = (test_fn)();                                                  \
        tests_run++;                                                           \
        if (_r) {                                                              \
            tests_failed++;                                                    \
            return 1;                                                          \
        }                                                                      \
    } while (0)

#ifdef __cplusplus
}
#endif

#endif // TEST_H
