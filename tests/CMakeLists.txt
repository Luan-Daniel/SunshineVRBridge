find_package(cmocka CONFIG REQUIRED)
if(TARGET cmocka::cmocka)
    set(SVB_CMOCKA cmocka::cmocka)
else()
    set(SVB_CMOCKA ${CMOCKA_LIBRARIES})
endif()

add_library(svb_testutil STATIC test_util.c)
target_include_directories(svb_testutil PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(svb_testutil PUBLIC
    SVB_TEST_VECTORS="${PROJECT_SOURCE_DIR}/protocol/test-vectors.txt"
    SVB_SHIPPED_CONFIG="${PROJECT_SOURCE_DIR}/config/sunshinevrbridge.ini")
target_link_libraries(svb_testutil PUBLIC svbbridge ${SVB_CMOCKA})
svb_target_defaults(svb_testutil)

set(SVB_TESTS
    test_clock_sync
    test_config
    test_display_target
    test_opentrack
    test_orientation
    test_pose_mark
    test_pose_tracker
    test_protocol
    test_quat
    test_render_fov
    test_session
    test_shared_pose)

foreach(t IN LISTS SVB_TESTS)
    add_executable(${t} ${t}.c)
    target_link_libraries(${t} PRIVATE svb_testutil)
    svb_target_defaults(${t})
    add_test(NAME ${t} COMMAND ${t})
endforeach()

if(NOT WIN32)
    find_package(Threads REQUIRED)
    target_link_libraries(test_shared_pose PRIVATE Threads::Threads)
endif()

# OpenVR driver: C core always, the built module when it is enabled.
add_executable(test_driver_core test_driver_core.c)
target_link_libraries(test_driver_core PRIVATE svb_testutil svbdcore)
svb_target_defaults(test_driver_core)
add_test(NAME test_driver_core COMMAND test_driver_core)

if(SVB_BUILD_DRIVER)
    add_executable(test_driver_load test_driver_load.c)
    target_link_libraries(test_driver_load PRIVATE svb_testutil ${CMAKE_DL_LIBS})
    target_compile_definitions(test_driver_load PRIVATE
        SVB_DRIVER_PATH="$<TARGET_FILE:driver_sunshinevr>")
    add_dependencies(test_driver_load driver_sunshinevr)
    svb_target_defaults(test_driver_load)
    add_test(NAME test_driver_load COMMAND test_driver_load)
endif()
