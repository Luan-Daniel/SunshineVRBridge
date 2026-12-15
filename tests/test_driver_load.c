/* Smoke test: the built driver loads and hands out its provider, the way
 * vrserver does it. Needs no SteamVR. */
#include <stdio.h>
#include <string.h>

#include "test_util.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

typedef void *(*factory_fn)(const char *, int *);

static void test_load(void **state)
{
    (void)state;
#ifdef _WIN32
    /* LoadLibrary wants backslashes; CMake gives forward slashes. */
    char path[1024];
    (void)snprintf(path, sizeof path, "%s", SVB_DRIVER_PATH);
    for (char *c = path; *c; c++) {
        if (*c == '/') {
            *c = '\\';
        }
    }
    HMODULE lib = LoadLibraryA(path);
    assert_non_null(lib);
    FARPROC sym = GetProcAddress(lib, "HmdDriverFactory");
#else
    void *lib = dlopen(SVB_DRIVER_PATH, RTLD_NOW | RTLD_LOCAL);
    assert_non_null(lib);
    void *sym = dlsym(lib, "HmdDriverFactory");
#endif
    assert_non_null(sym);
    factory_fn factory;
    memcpy(&factory, &sym, sizeof factory);

    int rc = 0;
    assert_non_null(factory("IServerTrackedDeviceProvider_004", &rc));
    assert_null(factory("IServerTrackedDeviceProvider_999", &rc));
    assert_int_not_equal(rc, 0);

#ifndef _WIN32
    /* Only the factory is exported. */
    assert_null(dlsym(lib, "svb_quat_mul"));
    assert_null(dlsym(lib, "svbd_tracking_poll"));
#endif
}

int main(void)
{
    const struct CMUnitTest tests[] = {cmocka_unit_test(test_load)};
    return cmocka_run_group_tests(tests, NULL, NULL);
}
