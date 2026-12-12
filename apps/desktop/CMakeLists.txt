add_executable(redoit-desktop
    src/main.cpp
    src/main_window.cpp
    src/widgets.cpp
)

set_target_properties(redoit-desktop PROPERTIES
    AUTOMOC ON
)

target_link_libraries(redoit-desktop
    PRIVATE
        Qt6::Widgets
        redoit::protocol_core
        redoit::sync
        redoit_warnings
        redoit_sanitizers
)
