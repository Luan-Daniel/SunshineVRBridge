configure_file(${CMAKE_CURRENT_SOURCE_DIR}/src/version.h.in
               ${CMAKE_CURRENT_BINARY_DIR}/generated/svb/version.h @ONLY)

# Everything except main(), so the tests can link it.
add_library(svbbridge STATIC
    src/bridge.c
    src/config.c
    src/ini.c
    src/log.c
    src/net.c
    src/opentrack.c
    src/session.c)
target_include_directories(svbbridge PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_BINARY_DIR}/generated)
target_link_libraries(svbbridge PUBLIC svb::core)
if(WIN32)
    target_link_libraries(svbbridge PUBLIC ws2_32)
endif()
svb_target_defaults(svbbridge)

add_executable(sunshinevrbridge src/main.c)
target_link_libraries(sunshinevrbridge PRIVATE svbbridge)
if(WIN32)
    target_link_libraries(sunshinevrbridge PRIVATE winmm) # 1 ms timer for the frame forwarding
endif()
svb_target_defaults(sunshinevrbridge)

install(TARGETS sunshinevrbridge RUNTIME DESTINATION bin)
install(FILES ${PROJECT_SOURCE_DIR}/config/sunshinevrbridge.ini DESTINATION etc)
