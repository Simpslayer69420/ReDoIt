add_library(relay_core STATIC
    src/storage/event_store.cpp
    src/verify/verifier.cpp
    src/net/relay_server.cpp
)

target_include_directories(relay_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(relay_core
    PUBLIC
        redoit::protocol_core
        redoit::sync
        SQLite3::SQLite3
        Threads::Threads
        redoit_sanitizers
    PRIVATE
        redoit_warnings
)

add_executable(redoit-relay
    src/main.cpp
)

target_link_libraries(redoit-relay
    PRIVATE
        relay_core
        redoit_warnings
        redoit_sanitizers
)

if(REDOIT_BUILD_TESTS)
    add_executable(relay_tests
        tests/storage_test.cpp
        tests/mvp_integration_test.cpp
    )
    target_link_libraries(relay_tests
        PRIVATE
            relay_core
            GTest::gtest_main
            redoit_warnings
            redoit_sanitizers
    )
    gtest_discover_tests(relay_tests)
endif()
