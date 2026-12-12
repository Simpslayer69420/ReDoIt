# `apps/web`

Thin Svelte frontend consuming `bindings/wasm`.

- **Boundary:** Strictly a view layer; passes raw user input to `libprotocol_core` via WASM and renders pre-sorted, pre-filtered, WoT-ranked structs without duplicating protocol logic in TypeScript.
