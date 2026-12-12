# Emscripten WASM bindings for libprotocol_core and libs/sync.
if(NOT EMSCRIPTEN)
    message(FATAL_ERROR
        "bindings/wasm must be configured with the Emscripten toolchain (emcmake cmake ...)."
    )
endif()
