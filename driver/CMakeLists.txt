# OpenVR driver. Phase D0: pose mark prototype tool. The driver itself
# (thin C++ layer over the OpenVR interfaces + C logic) starts in phase D1.

add_executable(svb_posemark
    posemark/main.c
    posemark/pgm.c
    $<$<PLATFORM_ID:Windows>:posemark/window_win32.c>)
target_link_libraries(svb_posemark PRIVATE svb::core)
if(WIN32)
    target_link_libraries(svb_posemark PRIVATE user32 gdi32 dwmapi)
endif()
svb_target_defaults(svb_posemark)

install(TARGETS svb_posemark RUNTIME DESTINATION bin)
