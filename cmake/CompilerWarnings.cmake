# Strict compiler warnings enforced across all ReDoIt C++ targets.

add_library(redoit_warnings INTERFACE)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    target_compile_options(redoit_warnings INTERFACE
        -Wall
        -Wextra
        -Wconversion
        -Wsign-conversion
        $<$<BOOL:${REDOIT_WARNINGS_AS_ERRORS}>:-Werror>
    )
elseif(MSVC)
    target_compile_options(redoit_warnings INTERFACE
        /W4
        /permissive-
        $<$<BOOL:${REDOIT_WARNINGS_AS_ERRORS}>:/WX>
    )
endif()
