add_library(protocol_core STATIC
    src/version.cpp
    src/types.cpp
    src/cbor.cpp
    src/hash.cpp
    src/pow.cpp
    src/wot.cpp
    src/ranking.cpp
    src/crypto.cpp
    src/payload.cpp
    src/wire.cpp
)
add_library(redoit::protocol_core ALIAS protocol_core)

target_include_directories(protocol_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(protocol_core
    PRIVATE
        OpenSSL::Crypto
        Threads::Threads
        redoit_warnings
    PUBLIC
        redoit_sanitizers
)

if(REDOIT_BUILD_TESTS)
    add_executable(protocol_core_tests
        tests/smoke_test.cpp
        tests/cbor_test.cpp
        tests/pow_test.cpp
        tests/wot_ranking_test.cpp
        tests/wire_crypto_test.cpp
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
