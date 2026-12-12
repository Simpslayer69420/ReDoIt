# System Architecture & Implementation Design Document: Decentralized Relay-Based Forum (C++ Core)

**Target Audience:** Systems, Backend, and Protocol Engineers  
**Architecture Paradigm:** Thick, verifying clients; thin, untrusted, store-and-forward relays.  
**Core Language:** C++20/23 (Shared Protocol Core + Relay Server)

---

## 1. Technology Stack & Component Boundaries

To guarantee 100% deterministic hash parity across all nodes, all cryptographic, serialization, and graph-math logic lives in a single C++20/23 library (`libprotocol_core`).

| Subsystem | Technology | Rationale & Constraints |
| :--- | :--- | :--- |
| **Build & Dependencies** | **CMake 3.25+** & **vcpkg** | Reproducible cross-platform builds; pin exact commit hashes for all crypto/network dependencies. |
| **OpenPGP Engine** | **`RNP`** (Ribose) | Native C++ OpenPGP (RFC 9580 / RFC 4880). Does not shell out to `gpg`, making it thread-safe for high-concurrency relays and compilable to WASM/mobile. |
| **Wire Serialization** | **`QCBOR`** | Strict RFC 8949 Deterministic CBOR. Native binary handling (no Base64 bloat for 32-byte hashes or PGP signatures) and canonical key ordering. |
| **Relay Network I/O** | **`uWebSockets`** | Ultra-low-overhead C++ WebSocket server (WSS). Handles tens of thousands of concurrent connections on a single-core VPS. |
| **Relay Storage** | **`SQLite 3` (WAL Mode)** | Zero-ops embedded database for easy community self-hosting. Supports concurrent readers with a single writer thread. *(Optional swap: `LMDB` for extreme read-heavy relays).* |
| **Set Reconciliation** | **`hoytech/negentropy`** | Reference C++ implementation of range-based set reconciliation over $(t_{\text{receipt}}, \text{ID}(E))$. |
| **Client UI (Thin)** | **Svelte** (Web via Emscripten WASM) or **Qt 6** (Desktop) | Avoids React overhead. The UI is strictly a view layer; it passes raw user input to `libprotocol_core` and renders pre-sorted, pre-filtered structs. |

---

## 2. Canonical Wire Protocol & Event Schema

### 2.1 Deterministic CBOR Event Format
Every event $E$ is encoded as a **Deterministic CBOR Map** using integer keys (ordered strictly ascending) to minimize wire size and guarantee identical $\text{ID}(E) = \text{SHA-256}(E_{\text{unsigned}})$ hashes across all compilers and architectures.

```cddl
; CDDL (Concise Data Definition Language) Specification
Event = {
  0: uint,            ; ver: Protocol version (currently 1)
  1: uint,            ; type: 1=POST, 2=COMMENT, 3=VOTE, 4=EDIT, 5=TOMBSTONE, 6=ENDORSE, 7=MOD_ACTION, 8=RELAY_LIST, 9=DELEGATION, 10=REVOCATION
  2: bstr .size 32,   ; author_id: SHA-256(Master Public Key)
  3: bstr .size 32,   ; subkey_fp: Fingerprint of signing subkey S_pub
  4: bstr .size 32,   ; community_id: SHA-256(Community Root Key) or empty bstr
  5: bstr .size 32,   ; parent_id: Event ID of parent or empty bstr
  6: uint,            ; t_client: UTC Unix timestamp in seconds
  7: bstr,            ; payload: Canonical CBOR-encoded type-specific body (max 64 KB)
  8: uint,            ; nonce: 64-bit Proof-of-Work nonce
  9: bstr             ; signature: Detached OpenPGP signature over SHA-256(keys 0..8)
}
```

### 2.2 WebSocket Message Framing
All WebSocket frames are binary CBOR arrays where index `0` is a message type enum:

*   **Client $\rightarrow$ Relay:**
    *   `[1, Event]` (**`PUBLISH`**): Submit a signed event for validation and storage.
    *   `[2, sub_id, FilterMap]` (**`SUBSCRIBE`**): Open a live subscription (filter by `community_id`, `parent_id`, `author_id`, `since`, `limit`).
    *   `[3, sub_id]` (**`UNSUBSCRIBE`**): Close an active subscription.
    *   `[4, sub_id, FilterMap, neg_msg_bytes]` (**`NEG_OPEN`**): Initiate Negentropy set reconciliation.
    *   `[5, sub_id, neg_msg_bytes]` (**`NEG_MSG`**): Continue Negentropy bisection round.
*   **Relay $\rightarrow$ Client:**
    *   `[10, event_id, accepted_bool, reason_str]` (**`ACK`**): Result of a `PUBLISH` (e.g., `pow_too_low`, `timestamp_out_of_bounds`, `ok`).
    *   `[11, sub_id, t_relay, Event]` (**`EVENT`**): Streamed event matching a subscription, tagged with the relay's unsigned ingestion timestamp $t_{\text{relay}}$.
    *   `[12, sub_id]` (**`EOSE`**): End of Stored Events (signals transition from historical backfill to live streaming).
    *   `[13, sub_id, neg_msg_bytes]` (**`NEG_MSG`**): Relay's Negentropy reconciliation response.
    *   `[14, min_pow_map]` (**`POLICY`**): Sent on connect; advertises current dynamic PoW difficulty $d$ per event type.

---

## 3. Relay Backend Architecture & Concurrency Model

A relay must never block its network event loop on CPU-heavy cryptography (`RNP` signature verification) or disk I/O (`SQLite` writes).

### 3.1 Threading Architecture
1.  **Network I/O Thread (`uWebSockets`):** Single-threaded event loop handling TLS termination, WebSocket framing, per-IP token-bucket rate limiting, and broadcasting live events to matching `sub_id` channels.
2.  **Verification Worker Pool ($N = \text{CPU cores} - 2$):** Lock-free MPSC queue receiving raw `PUBLISH` frames. Workers execute the deterministic validation pipeline:
    *   Check byte length (max 64 KB) and decode CBOR via `QCBOR` using `std::span<const std::byte>`.
    *   Check timestamp bounds: $|t_{\text{client}} - t_{\text{relay}}| \le 600\text{ s}$.
    *   Verify Hashcash PoW: $\text{SHA-256}(E_{\text{core}} \parallel \nu) < 2^{256 - d}$.
    *   Verify `subkey_fp` delegation/revocation status from an in-memory LRU cache (backed by SQLite).
    *   Verify OpenPGP signature $\sigma$ via `RNP`.
3.  **Storage Writer Thread (Single Thread):** Consumes validated events from workers, batches inserts into SQLite transactions every 10–50 ms (maximizing WAL throughput), updates the in-memory Negentropy index, and notifies the Network I/O thread to fan out to active subscribers.

### 3.2 Relay SQLite Schema & Indexing
Configure SQLite on startup with `PRAGMA journal_mode=WAL;`, `PRAGMA synchronous=NORMAL;`, and `PRAGMA foreign_keys=ON;`.

```sql
CREATE TABLE events (
    id            BLOB PRIMARY KEY,          -- 32-byte SHA-256
    type          INTEGER NOT NULL,
    author_id     BLOB NOT NULL,             -- 32-byte Master Key hash
    community_id  BLOB,                      -- 32-byte Community Root hash
    parent_id     BLOB,                      -- 32-byte Parent Event hash
    t_client      INTEGER NOT NULL,
    t_relay       INTEGER NOT NULL,          -- Ingestion timestamp
    raw_cbor      BLOB NOT NULL              -- Exact verified wire bytes
) WITHOUT ROWID;

-- Primary feed & Negentropy sync index
CREATE INDEX idx_community_time ON events (community_id, t_relay DESC, id);

-- Thread reconstruction (Merkle DAG traversal)
CREATE INDEX idx_parent ON events (parent_id, type, t_relay ASC);

-- Author history & moderation/delegation lookups
CREATE INDEX idx_author_type ON events (author_id, type, t_relay DESC);
```

*   **Retention & Pruning Policy:** A background timer runs every hour to enforce storage quotas: delete events older than $T_{\text{max}}$ (e.g., 90 days) unless they are structural events (`DELEGATION`, `REVOCATION`, `RELAY_LIST`, `MOD_ACTION`) or belong to a sponsored `community_id`.

---

## 4. Client Core & Web of Trust Engine

The client links `libprotocol_core` directly. When browsing community $I_C$, the client:
1.  Opens WebSocket connections to the $m$ relays listed in $I_C$'s `RELAY_LIST`.
2.  Runs Negentropy sync against each relay to pull missing events into its local SQLite cache.
3.  Computes the **Capped Web of Trust** weights $W(u)$ from the community root $I_C$ (or user anchor $I_{\text{user}}$) up to $d_{\max} = 3$ hops, normalizing each node's outgoing trust by its out-degree $\deg^+(x)$ to neutralize Sybil amplification.
4.  Computes the median $t_{\text{relay}}$ across queried relays for each post $p$, deduplicates votes by `author_id`, and computes the local ranking score:

$$\text{Hot}(p) = \log_{10}\!\Big(\max(|S(p)|, 1)\Big) \cdot \text{sgn}(S(p)) + \frac{t_{\text{eff}}(p) - t_0}{\tau}$$

5.  Applies `MOD_ACTION` events (`HIDE_EVENT`, `BAN_USER`) as a final view-layer filter.

---

## 5. C++ Memory Safety & Security Guardrails

Because the relay parses untrusted binary data from the open internet, the repository must enforce these non-negotiable CI rules from Day 1:

*   **No Raw Pointer Arithmetic:** All parsing functions accept `std::span<const std::byte>`. Compile with `-Wall -Wextra -Werror -Wconversion`.
*   **Sanitizers in CI:** All unit and integration tests must run under AddressSanitizer (`-fsanitize=address`) and UndefinedBehaviorSanitizer (`-fsanitize=undefined`).
*   **Continuous Fuzzing:** Maintain `libFuzzer` harnesses for (1) `QCBOR` event decoding, (2) `RNP` signature/key parsing, and (3) `negentropy` frame decoding. Run fuzzers in CI on every PR touching `libprotocol_core`.

---

## 6. Engineering Roadmap & Implementation Timeline

This 14-week roadmap assumes a team of 2–3 C++ backend engineers and 1 frontend engineer. Backend and protocol milestones strictly lead the UI.

* Weeks 1–2: Phase 1: Repository Setup, Build System & CI Guardrails
*   Initialize monorepo (`libs/protocol-core`, `libs/sync`, `apps/relay`, `apps/cli-client`, `bindings/wasm`).
    *   Configure CMake + vcpkg manifests pinning `RNP`, `QCBOR`, `uWebSockets`, `SQLite3`, and `hoytech/negentropy`.
    *   Set up GitHub Actions/CI with ASan, UBSan, and initial `libFuzzer` targets.
    *   **Exit Criteria:** Clean cross-platform build (Linux/macOS) passing empty sanitizer test suites.

* Weeks 3–4: Phase 2: Canonical Data Model & Cryptography Core
*   Implement deterministic CBOR encoding/decoding for all 10 event types in `libprotocol_core`.
    *   Integrate `RNP` for Master Key generation, Subkey `DELEGATION`/`REVOCATION`, and detached event signing/verification.
    *   Implement Hashcash PoW miner (multi-threaded) and constant-time leading-zero verifier.
    *   **Exit Criteria:** 100% deterministic test vectors (known CBOR bytes produce exact SHA-256 IDs and valid PGP signatures); 24-hour fuzzing run with zero crashes.

* Weeks 5–7: Phase 3: Relay Server, SQLite Storage & Live Subscriptions
*   Build `apps/relay` using `uWebSockets` with the 3-tier threading model (I/O loop, Worker Pool, SQLite Writer).
    *   Implement the SQLite WAL schema, indexes, and hourly retention pruner.
    *   Implement `PUBLISH`, `SUBSCRIBE`, `UNSUBSCRIBE`, `ACK`, and `EOSE` framing, plus dynamic PoW difficulty scaling and per-IP rate limiting.
    *   **Exit Criteria:** Relay sustains 5,000+ concurrent WebSocket connections and 1,000+ verified events/sec on a 2-vCPU VPS under load testing.

* Weeks 8–9: Phase 4: Set Reconciliation & CLI Reference Client
*   Integrate `hoytech/negentropy` into both `apps/relay` and `libs/sync`.
    *   Build `apps/cli-client` capable of creating keys, delegating subkeys, posting to a community, fanning out to 3+ relays, and syncing missed threads offline-to-online.
    *   Test split-brain recovery by taking one relay offline, posting to two others, and verifying automatic convergence via Negentropy.
    *   **Exit Criteria:** Two CLI clients on different relay subsets converge to identical Merkle DAG thread states automatically.

* Weeks 10–11: Phase 5: Web of Trust Engine, Ranking & Moderation
*   Implement the Capped Web of Trust graph solver (out-degree normalized, $d_{\max} = 3$) in `libprotocol_core`.
    *   Implement vote deduplication, median $t_{\text{relay}}$ timestamp anchoring, and $\text{Hot}(p)$ scoring.
    *   Implement `MOD_ACTION` filtering and `EDIT`/`TOMBSTONE` resolution.
    *   **Exit Criteria:** Automated Sybil-attack simulation (10,000 fake keys endorsed by 1 compromised node) proves zero net gain in post ranking score.

* Weeks 12–14: Phase 6: Thin Client Bindings, UI & Public Testnet
*   Compile `libprotocol_core` + `libs/sync` to WASM via Emscripten (or C-ABI for Qt 6) and wire up a minimal Svelte/Qt frontend.
    *   Package `apps/relay` as a single static binary and minimal Docker image with a 1-page self-hosting guide.
    *   Deploy 3 geographically distributed seed relays and launch a closed alpha testnet.
    *   **Exit Criteria:** External community members can spin up a relay in under 5 minutes and browse/post via the thin client.
