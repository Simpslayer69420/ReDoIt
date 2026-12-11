add_library(protocol_core STATIC
    src/version.cpp
)
add_library(redoit::protocol_core ALIAS protocol_core)

target_include_directories(protocol_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(protocol_core
    PRIVATE
        redoit_warnings
    PUBLIC
        redoit_sanitizers
)

if(REDOIT_BUILD_TESTS)
    add_executable(protocol_core_tests
        tests/smoke_test.cpp
    )
    target_link_libraries(protocol_core_tests
        PRIVATE
            redoit::protocol_core
            GTest::gtest_main
            redoit_warnings
            redoit_sanitizers
    )
    gtest_discover_tests(protocol_core_tests)
endif()

if(REDOIT_BUILD_FUZZERS)
    redoit_add_fuzzer(
        TARGET fuzz_event_decode
        SOURCES fuzz/fuzz_event_decode.cpp
        LIBS redoit::protocol_core
    )
endif()
