# `libs/sync`

Set reconciliation and multi-relay synchronization library for `libprotocol_core` events.

- **Responsibilities:** Range-based set reconciliation over $(t_{\text{receipt}}, \text{ID}(E))$ using `hoytech/negentropy`, `NEG_OPEN`/`NEG_MSG` protocol framing, and multi-relay event fan-out/convergence.
- **Constraints:** Links `libprotocol_core`; includes `libFuzzer` targets (`fuzz/`) for untrusted Negentropy frame decoding.
