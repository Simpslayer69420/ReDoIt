# `apps/desktop`

Thin Qt 6 Widgets desktop client for ReDoIt.

- **Boundary:** Strictly a presentation layer; passes raw user input to `redoit::sync` (`ForumClient`) and `redoit::protocol_core` on background worker threads and renders pre-verified, Web-of-Trust-ranked `CommunityFeedView` / `PostView` structs.
