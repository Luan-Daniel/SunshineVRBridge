# Client simulator: speaks protocol v0 like moonlightVRmod, for testing the
# bridge without a phone.
add_executable(svb_simclient svb_simclient.c ${PROJECT_SOURCE_DIR}/bridge/src/net.c)
target_include_directories(svb_simclient PRIVATE ${PROJECT_SOURCE_DIR}/bridge/src)
target_link_libraries(svb_simclient PRIVATE svb::core)
if(WIN32)
    target_link_libraries(svb_simclient PRIVATE ws2_32)
endif()
svb_target_defaults(svb_simclient)

# Shared memory reader: shows what the driver sees.
add_executable(svb_shmdump svb_shmdump.c)
target_link_libraries(svb_shmdump PRIVATE svb::core)
svb_target_defaults(svb_shmdump)

install(TARGETS svb_simclient svb_shmdump RUNTIME DESTINATION bin)
