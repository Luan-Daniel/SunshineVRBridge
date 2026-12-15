# OpenVR driver: C core (svbd_*.c) + thin C++ layer over the OpenVR interfaces.
# Phase D0's pose mark prototype tool lives here too.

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

# ---- C core: no OpenVR, no C++; unit tested on every platform -----------------
if(WIN32)
    set(SVBD_PRESENTER src/svbd_presenter_d3d11.c)
else()
    set(SVBD_PRESENTER src/svbd_presenter_null.c) # extended mode; Vulkan later
endif()
add_library(svbdcore STATIC src/svbd_core.c src/svbd_tracking.c ${SVBD_PRESENTER})
target_include_directories(svbdcore PUBLIC src)
target_link_libraries(svbdcore PUBLIC svb::core)
set_target_properties(svbdcore PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(WIN32)
    target_link_libraries(svbdcore PUBLIC d3d11 dxgi dxguid user32)
endif()
svb_target_defaults(svbdcore)

# ---- The driver itself (needs the OpenVR headers) ------------------------------
if(NOT SVB_BUILD_DRIVER)
    return()
endif()

enable_language(CXX)
set(OPENVR_INCLUDE_DIR ${PROJECT_SOURCE_DIR}/third_party/openvr
    CACHE PATH "Directory with openvr_driver.h (vendored v2.18.4 by default)")
if(NOT EXISTS ${OPENVR_INCLUDE_DIR}/openvr_driver.h)
    message(FATAL_ERROR "openvr_driver.h not found in ${OPENVR_INCLUDE_DIR}")
endif()

add_library(driver_sunshinevr MODULE src/svbd_driver.cpp)
# OpenVR's header is not warning clean: SYSTEM (-isystem, MSVC /external:I).
target_include_directories(driver_sunshinevr SYSTEM PRIVATE ${OPENVR_INCLUDE_DIR})
target_link_libraries(driver_sunshinevr PRIVATE svbdcore)
target_compile_features(driver_sunshinevr PRIVATE cxx_std_17)
set_target_properties(driver_sunshinevr PROPERTIES
    PREFIX ""                       # SteamVR loads driver_<name>.dll / .so
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(WIN32)
    target_link_libraries(driver_sunshinevr PRIVATE winmm)
    if(MINGW)
        target_link_options(driver_sunshinevr PRIVATE -static) # no libstdc++/pthread DLLs
    endif()
    set(SVBD_PLATFORM win64)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(driver_sunshinevr PRIVATE Threads::Threads)
    # Export HmdDriverFactory only, not the static C libraries.
    target_link_options(driver_sunshinevr PRIVATE -Wl,--exclude-libs,ALL -Wl,--no-undefined)
    set(SVBD_PLATFORM linux64)
endif()
if(MSVC)
    target_compile_options(driver_sunshinevr PRIVATE /W4 /permissive- /utf-8 /external:W0
                           $<$<BOOL:${SVB_WARNINGS_AS_ERRORS}>:/WX>)
    target_compile_definitions(driver_sunshinevr PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
else()
    target_compile_options(driver_sunshinevr PRIVATE -Wall -Wextra
                           $<$<BOOL:${SVB_WARNINGS_AS_ERRORS}>:-Werror>)
    if(SVB_SANITIZE)
        target_compile_options(driver_sunshinevr PRIVATE -fsanitize=address,undefined)
        target_link_options(driver_sunshinevr PRIVATE -fsanitize=address,undefined)
    endif()
endif()

# Lay out the SteamVR driver folder next to the build:
#   sunshinevr/driver.vrdrivermanifest
#   sunshinevr/resources/settings/default.vrsettings
#   sunshinevr/bin/<platform>/driver_sunshinevr.<dll|so>
set(SVBD_ROOT ${CMAKE_BINARY_DIR}/sunshinevr)
add_custom_command(TARGET driver_sunshinevr POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory ${SVBD_ROOT}/bin/${SVBD_PLATFORM}
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:driver_sunshinevr> ${SVBD_ROOT}/bin/${SVBD_PLATFORM}/
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/package ${SVBD_ROOT}
    VERBATIM)
install(DIRECTORY package/ DESTINATION sunshinevr)
install(TARGETS driver_sunshinevr LIBRARY DESTINATION sunshinevr/bin/${SVBD_PLATFORM})
