# libFuzzer instrumentation and target helper (requires Clang).

if(REDOIT_BUILD_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR
            "REDOIT_BUILD_FUZZERS=ON requires Clang (current compiler: ${CMAKE_CXX_COMPILER_ID}). "
            "Use the 'fuzz' preset or pass -DCMAKE_CXX_COMPILER=clang++."
        )
    endif()

    # Instrument linked libraries with fuzzer coverage without linking libFuzzer's main() into them.
    target_compile_options(redoit_sanitizers INTERFACE -fsanitize=fuzzer-no-link)
endif()

function(redoit_add_fuzzer)
    cmake_parse_arguments(ARG "" "TARGET" "SOURCES;LIBS" ${ARGN})

    if(NOT ARG_TARGET)
        message(FATAL_ERROR "redoit_add_fuzzer requires TARGET")
    endif()
    if(NOT ARG_SOURCES)
        message(FATAL_ERROR "redoit_add_fuzzer requires SOURCES")
    endif()

    add_executable(${ARG_TARGET} ${ARG_SOURCES})
    target_link_libraries(${ARG_TARGET} PRIVATE
        redoit_warnings
        redoit_sanitizers
        ${ARG_LIBS}
    )
    target_compile_options(${ARG_TARGET} PRIVATE -fsanitize=fuzzer)
    target_link_options(${ARG_TARGET} PRIVATE -fsanitize=fuzzer)
endfunction()
