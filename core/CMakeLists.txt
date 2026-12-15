# svbcore: protocol, math, pose mark and clock. Shared by the bridge, the
# OpenVR driver and the tools. No third-party dependencies.

add_library(svbcore STATIC
    src/clock.c
    src/orientation.c
    src/pose_mark.c
    src/pose_protocol.c
    src/quat.c
    src/status.c)
add_library(svb::core ALIAS svbcore)

target_include_directories(svbcore
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

# The OpenVR driver is a DLL, so the library it links must be PIC.
set_target_properties(svbcore PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(NOT MSVC)
    find_library(SVB_LIBM m)
    if(SVB_LIBM)
        target_link_libraries(svbcore PUBLIC ${SVB_LIBM})
    endif()
endif()

svb_target_defaults(svbcore)
