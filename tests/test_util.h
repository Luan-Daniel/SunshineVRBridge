#ifndef SVB_TEST_UTIL_H
#define SVB_TEST_UTIL_H

/* cmocka needs these before its header. */
#include <math.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <cmocka.h>

#include "net.h"

/* Load a vector from protocol/test-vectors.txt. Fails the test if missing. */
size_t svb_test_vector(const char *name, uint8_t *buf, size_t cap);

/* IPv4 loopback address with the given port, for session tests. */
svb_addr svb_test_addr(uint16_t port);

#define assert_float_near(a, b, eps) assert_true(fabs((double)(a) - (double)(b)) <= (eps))

#endif
