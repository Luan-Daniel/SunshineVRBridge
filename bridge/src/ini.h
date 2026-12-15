/*
 * ini.h - small INI reader.
 *
 * Syntax: "[section]" headers, "key = value" pairs, full-line comments
 * starting with ';' or '#', and inline comments starting with " ;" or " #".
 * Whitespace around names and values is trimmed. Keys before any section
 * header get the empty section name.
 */
#ifndef SVB_INI_H
#define SVB_INI_H

#include <stddef.h>

enum {
    SVB_INI_MAX_LINE = 512,
    SVB_INI_MAX_FILE = 64 * 1024,
};

/* Return nonzero to continue, zero to report an error at this line. */
typedef int (*svb_ini_handler)(void *user, const char *section, const char *key, const char *value);

/* Return 0 on success, the 1-based line number of the first error (syntax
 * error, overlong line or handler refusal), or -1 if the file can't be read. */
int svb_ini_parse_string(const char *text, svb_ini_handler handler, void *user);
int svb_ini_parse_file(const char *path, svb_ini_handler handler, void *user);

#endif /* SVB_INI_H */
