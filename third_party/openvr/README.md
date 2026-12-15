# OpenVR driver header

`openvr_driver.h` from [ValveSoftware/openvr](https://github.com/ValveSoftware/openvr)
tag v2.18.4, unmodified, under the BSD-3-Clause license in `LICENSE`.

A driver needs only this header (no library), so it is vendored instead of
pulling the whole OpenVR SDK through vcpkg. To build against another copy,
configure with `-DOPENVR_INCLUDE_DIR=<dir containing openvr_driver.h>`.
