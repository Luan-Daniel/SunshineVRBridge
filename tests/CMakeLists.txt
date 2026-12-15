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
    test_opentrack
    test_orientation
    test_pose_mark
    test_pose_tracker
    test_protocol
    test_quat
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
