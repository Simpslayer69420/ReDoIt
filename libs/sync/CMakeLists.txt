add_library(sync STATIC
    src/sync.cpp
    src/websocket.cpp
    src/relay_client.cpp
    src/forum_client.cpp
)
add_library(redoit::sync ALIAS sync)

target_include_directories(sync
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(sync
    PUBLIC
        redoit::protocol_core
        redoit_sanitizers
    PRIVATE
        OpenSSL::Crypto
        redoit_warnings
)

if(REDOIT_BUILD_TESTS)
    add_executable(sync_tests
        tests/smoke_test.cpp
        tests/websocket_test.cpp
    )
    target_link_libraries(sync_tests
        PRIVATE
            redoit::sync
            GTest::gtest_main
            redoit_warnings
            redoit_sanitizers
    )
    gtest_discover_tests(sync_tests)
endif()

if(REDOIT_BUILD_FUZZERS)
    redoit_add_fuzzer(
        TARGET fuzz_negentropy_decode
        SOURCES fuzz/fuzz_negentropy_decode.cpp
        LIBS redoit::sync
    )
endif()
