add_executable(redoit-cli
    src/main.cpp
)

target_link_libraries(redoit-cli
    PRIVATE
        redoit::protocol_core
        redoit::sync
        redoit_warnings
        redoit_sanitizers
)
