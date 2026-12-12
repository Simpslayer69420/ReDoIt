# `apps/relay`

Thin, untrusted, store-and-forward WebSocket relay server.

- **Architecture:** 3-tier concurrency model isolating `uWebSockets` network I/O (`src/net/`), `RNP`/CBOR/PoW verification worker pool (`src/verify/`), and single-threaded `SQLite 3` WAL batch writer (`src/storage/`).
- **Packaging:** Ships as a static binary and minimal Docker image (`docker/`) with hourly retention pruning and dynamic per-type PoW policy advertising.
