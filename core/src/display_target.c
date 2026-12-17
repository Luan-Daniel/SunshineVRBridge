#include "svb/display_target.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool ieq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return false;
        }
    }
    return *a == *b;
}

/* Case-insensitive strstr. */
static bool icontains(const char *hay, const char *needle)
{
    const size_t n = strlen(needle);
    if (n == 0) {
        return false;
    }
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < n && hay[i] &&
               tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == n) {
            return true;
        }
    }
    return false;
}

bool svb_display_target_parse(const char *text, svb_display_target *out)
{
    memset(out, 0, sizeof *out);
    out->kind = SVB_DISPLAY_AUTO;
    out->index = -1;
    if (!text) {
        return true;
    }
    while (isspace((unsigned char)*text)) {
        text++;
    }
    size_t len = strlen(text);
    while (len > 0 && isspace((unsigned char)text[len - 1])) {
        len--;
    }
    char buf[SVB_DISPLAY_NAME_MAX];
    if (len >= sizeof buf) {
        return false;
    }
    memcpy(buf, text, len);
    buf[len] = '\0';

    if (len == 0 || ieq(buf, "auto")) {
        return true;
    }
    if (ieq(buf, "virtual")) {
        out->kind = SVB_DISPLAY_VIRTUAL;
        return true;
    }
    if (ieq(buf, "primary") || ieq(buf, "main")) {
        out->kind = SVB_DISPLAY_PRIMARY;
        return true;
    }
    if (ieq(buf, "secondary")) {
        out->kind = SVB_DISPLAY_SECONDARY;
        return true;
    }
    bool digits = true;
    for (size_t i = 0; i < len; i++) {
        digits = digits && isdigit((unsigned char)buf[i]);
    }
    if (digits) {
        const long v = strtol(buf, NULL, 10);
        if (v > 64) {
            return false;
        }
        out->kind = SVB_DISPLAY_INDEX;
        out->index = (int)v;
        return true;
    }
    out->kind = SVB_DISPLAY_NAME;
    (void)snprintf(out->name, sizeof out->name, "%s", buf);
    return true;
}

const char *svb_display_kind_str(svb_display_kind kind)
{
    switch (kind) {
    case SVB_DISPLAY_AUTO:
        return "auto";
    case SVB_DISPLAY_VIRTUAL:
        return "virtual";
    case SVB_DISPLAY_PRIMARY:
        return "primary";
    case SVB_DISPLAY_SECONDARY:
        return "secondary";
    case SVB_DISPLAY_INDEX:
        return "index";
    case SVB_DISPLAY_NAME:
        return "name";
    }
    return "?";
}

bool svb_display_name_is_virtual(const char *friendly)
{
    static const char *const known[] = {
        "virtual", /* "SudoMaker Virtual Display", "Virtual Display Driver", "Parsec Virtual..." */
        "sudovda", "iddsample", "vdd by mtt", "linux fhd", "dummy",
    };
    if (!friendly) {
        return false;
    }
    for (size_t i = 0; i < sizeof known / sizeof known[0]; i++) {
        if (icontains(friendly, known[i])) {
            return true;
        }
    }
    return false;
}

static bool same_size(const svb_monitor_info *m, uint32_t w, uint32_t h)
{
    return w > 0 && h > 0 && m->width == w && m->height == h;
}

/* Strips "\\.\" so "DISPLAY2" matches "\\.\DISPLAY2". */
static const char *short_gdi(const char *name)
{
    return strncmp(name, "\\\\.\\", 4) == 0 ? name + 4 : name;
}

int svb_display_pick(const svb_display_target *target, const svb_monitor_info *monitors,
                     size_t count, uint32_t want_w, uint32_t want_h)
{
    if (!target || !monitors) {
        return -1;
    }
    const int n = (int)count;
    switch (target->kind) {
    case SVB_DISPLAY_AUTO:
    case SVB_DISPLAY_VIRTUAL:
        for (int i = 0; i < n; i++) {
            if (monitors[i].is_virtual && same_size(&monitors[i], want_w, want_h)) {
                return i;
            }
        }
        if (target->kind == SVB_DISPLAY_AUTO) {
            for (int i = 0; i < n; i++) {
                if (same_size(&monitors[i], want_w, want_h)) {
                    return i;
                }
            }
        }
        for (int i = 0; i < n; i++) {
            if (monitors[i].is_virtual) {
                return i;
            }
        }
        return -1;
    case SVB_DISPLAY_PRIMARY:
        for (int i = 0; i < n; i++) {
            if (monitors[i].primary) {
                return i;
            }
        }
        return n == 1 ? 0 : -1;
    case SVB_DISPLAY_SECONDARY:
        for (int i = 0; i < n; i++) {
            if (!monitors[i].primary && !monitors[i].is_virtual &&
                same_size(&monitors[i], want_w, want_h)) {
                return i;
            }
        }
        for (int i = 0; i < n; i++) {
            if (!monitors[i].primary && !monitors[i].is_virtual) {
                return i;
            }
        }
        return -1;
    case SVB_DISPLAY_INDEX:
        return target->index >= 0 && target->index < n ? target->index : -1;
    case SVB_DISPLAY_NAME:
        for (int i = 0; i < n; i++) {
            if (ieq(short_gdi(monitors[i].gdi_name), short_gdi(target->name))) {
                return i;
            }
        }
        for (int i = 0; i < n; i++) {
            if (icontains(monitors[i].friendly, target->name)) {
                return i;
            }
        }
        return -1;
    }
    return -1;
}
