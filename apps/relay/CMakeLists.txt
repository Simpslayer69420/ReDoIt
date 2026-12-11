add_executable(redoit-relay
    src/main.cpp
)

target_link_libraries(redoit-relay
    PRIVATE
        redoit::protocol_core
        redoit::sync
        redoit_warnings
        redoit_sanitizers
)
