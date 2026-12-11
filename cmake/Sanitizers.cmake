# AddressSanitizer (ASan) and UndefinedBehaviorSanitizer (UBSan) configuration.

add_library(redoit_sanitizers INTERFACE)

set(_redoit_sanitizer_list "")
if(REDOIT_ENABLE_ASAN)
    list(APPEND _redoit_sanitizer_list "address")
endif()
if(REDOIT_ENABLE_UBSAN)
    list(APPEND _redoit_sanitizer_list "undefined")
endif()

if(_redoit_sanitizer_list)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
        list(JOIN _redoit_sanitizer_list "," _redoit_sanitizers_arg)
        target_compile_options(redoit_sanitizers INTERFACE
            "-fsanitize=${_redoit_sanitizers_arg}"
            -fno-omit-frame-pointer
        )
        target_link_options(redoit_sanitizers INTERFACE
            "-fsanitize=${_redoit_sanitizers_arg}"
        )
    elseif(MSVC)
        if(REDOIT_ENABLE_ASAN)
            target_compile_options(redoit_sanitizers INTERFACE /fsanitize=address)
        endif()
    endif()
endif()
