# `libprotocol_core`

Shared C++20/23 protocol core guaranteeing deterministic hash parity across clients and relays.

- **Responsibilities:** Deterministic CBOR event encoding/decoding (`QCBOR`), OpenPGP key/subkey delegation and detached signatures (`RNP`), Hashcash Proof-of-Work mining and verification, Capped Web of Trust graph math ($d_{\max} = 3$), vote deduplication, and `Hot(p)` ranking.
- **Constraints:** All parsers accept `std::span<const std::byte>` with no raw pointer arithmetic; covered by ASan, UBSan, and `libFuzzer` harnesses (`fuzz/`).
