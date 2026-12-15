#include "ini.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *trim(char *s)
{
    while (*s && isspace((unsigned char)*s)) {
        s++;
    }
    char *end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) {
        end--;
    }
    *end = '\0';
    return s;
}

static void strip_inline_comment(char *s)
{
    for (char *p = s; *p; p++) {
        if ((*p == ';' || *p == '#') && p > s && isspace((unsigned char)p[-1])) {
            *p = '\0';
            return;
        }
    }
}

int svb_ini_parse_string(const char *text, svb_ini_handler handler, void *user)
{
    char section[SVB_INI_MAX_LINE] = "";
    char line[SVB_INI_MAX_LINE];
    int lineno = 0;
    int first_error = 0;
    const char *p = text;

    /* Skip a UTF-8 byte order mark. */
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) {
        p += 3;
    }

    while (*p) {
        lineno++;
        const char *eol = strchr(p, '\n');
        const size_t len = eol ? (size_t)(eol - p) : strlen(p);
        const char *next = eol ? eol + 1 : p + len;
        bool ok = true;

        if (len >= sizeof line) {
            ok = false;
        } else {
            memcpy(line, p, len);
            line[len] = '\0';
            char *s = trim(line);
            if (*s == '\0' || *s == ';' || *s == '#') {
                /* blank or comment */
            } else if (*s == '[') {
                char *close = strchr(s, ']');
                if (!close) {
                    ok = false;
                } else {
                    *close = '\0';
                    char *name = trim(s + 1);
                    memcpy(section, name, strlen(name) + 1);
                }
            } else {
                char *eq = strchr(s, '=');
                if (!eq) {
                    ok = false;
                } else {
                    *eq = '\0';
                    char *key = trim(s);
                    char *value = eq + 1;
                    strip_inline_comment(value);
                    value = trim(value);
                    ok = *key != '\0' && handler(user, section, key, value) != 0;
                }
            }
        }
        if (!ok && first_error == 0) {
            first_error = lineno;
        }
        p = next;
    }
    return first_error;
}

int svb_ini_parse_file(const char *path, svb_ini_handler handler, void *user)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return -1;
    }
    char *buf = malloc(SVB_INI_MAX_FILE + 1);
    if (!buf) {
        fclose(f);
        return -1;
    }
    const size_t n = fread(buf, 1, SVB_INI_MAX_FILE + 1, f);
    const bool too_big = n > SVB_INI_MAX_FILE;
    const bool failed = ferror(f) != 0;
    fclose(f);
    if (too_big || failed) {
        free(buf);
        return -1;
    }
    buf[n] = '\0';
    /* Treat CR as whitespace: trim() removes it at the end of each line. */
    const int rc = svb_ini_parse_string(buf, handler, user);
    free(buf);
    return rc;
}
