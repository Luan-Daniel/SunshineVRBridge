#include "test_util.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static int hexval(int c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    c = tolower(c);
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    return -1;
}

size_t svb_test_vector(const char *name, uint8_t *buf, size_t cap)
{
    FILE *f = fopen(SVB_TEST_VECTORS, "r");
    assert_non_null(f);
    char line[4096];
    size_t len = 0;
    bool found = false;
    while (!found && fgets(line, sizeof line, f)) {
        if (line[0] == '#') {
            continue;
        }
        char *sp = strchr(line, ' ');
        if (!sp) {
            continue;
        }
        *sp = '\0';
        if (strcmp(line, name) != 0) {
            continue;
        }
        found = true;
        const char *p = sp + 1;
        while (isxdigit((unsigned char)p[0]) && isxdigit((unsigned char)p[1])) {
            assert_true(len < cap);
            buf[len++] = (uint8_t)(hexval(p[0]) * 16 + hexval(p[1]));
            p += 2;
        }
    }
    fclose(f);
    assert_true(found);
    return len;
}

svb_addr svb_test_addr(uint16_t port)
{
    svb_addr a;
    assert_int_equal(svb_addr_resolve("127.0.0.1", port, &a), SVB_OK);
    return a;
}
