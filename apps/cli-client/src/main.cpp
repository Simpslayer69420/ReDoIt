#include <csignal>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "protocol_core/crypto.hpp"
#include "protocol_core/payload.hpp"
#include "protocol_core/types.hpp"
#include "protocol_core/version.hpp"
#include "sync/forum_client.hpp"

namespace {

using namespace redoit::protocol_core;
using namespace redoit::sync;

[[nodiscard]] std::string short_hex(const Hash32& h) {
    return to_hex(h).substr(0, 12U);
}

[[nodiscard]] Hash32 require_hash32_hex(std::string_view hex, std::string_view label) {
    const auto parsed = parse_hash32_hex(hex);
    if (!parsed.has_value()) {
        throw std::runtime_error(
            "Expected 64-character hex SHA-256 for " + std::string(label) + ", got: " +
            std::string(hex));
    }
    return *parsed;
}

void print_relay_reports(const PublishOutcome& outcome) {
    for (const auto& report : outcome.relay_reports) {
        std::cout << "  relay " << report << "\n";
    }
}

[[nodiscard]] const PostView* find_post_in_feed(
    const CommunityFeedView& feed,
    const Hash32& post_id) {
    for (const auto& p : feed.posts) {
        if (p.id == post_id) {
            return &p;
        }
    }
    return nullptr;
}

void print_comment_tree(const std::vector<CommentView>& comments, std::size_t depth) {
    for (const auto& c : comments) {
        std::cout << std::string(depth * 2U, ' ') << "- [" << short_hex(c.author_id)
                  << " | " << short_hex(c.id) << "] " << c.body << "\n";
        if (!c.replies.empty()) {
            print_comment_tree(c.replies, depth + 1U);
        }
    }
}

void print_usage() {
    std::cout
        << "redoit-cli " << version_string() << " - Decentralized Relay Forum Client\n\n"
        << "Usage: redoit-cli <command> [options]\n\n"
        << "Commands:\n"
        << "  keygen                               Generate Master + Subkey Ed25519 identity\n"
        << "  register                             Publish DELEGATION to relay(s)\n"
        << "  post      --community C --title T --body B\n"
        << "  comment   --community C --parent ID --body B\n"
        << "  vote      --community C --parent ID (--up|--down)\n"
        << "  endorse   --community C --target AUTHOR_ID\n"
        << "  mod       --community C (--hide-event ID | --ban-user ID) [--reason R]\n"
        << "  feed      --community C [--anchor AUTHOR_ID]\n"
        << "  thread    --community C --post ID\n\n"
        << "Common options:\n"
        << "  --relay HOST:PORT                    Relay WebSocket endpoint (repeatable; default 127.0.0.1:8080)\n"
        << "  --identity PATH                      Identity key file (default ~/.redoit/identity.key)\n"
        << "  --help                               Show this help message\n";
}

}  // namespace

int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);

    if (argc < 2) {
        print_usage();
        return 1;
    }

    const std::string_view cmd(argv[1]);
    if (cmd == "--help" || cmd == "-h") {
        print_usage();
        return 0;
    }

    std::filesystem::path identity_path = default_identity_path();
    std::string relays_csv;
    std::string community_arg;
    std::string title_arg;
    std::string body_arg;
    std::string parent_arg;
    std::string target_arg;
    std::string anchor_arg;
    std::string hide_event_arg;
    std::string ban_user_arg;
    std::string reason_arg;
    std::optional<std::int8_t> vote_value;

    try {
        for (int i = 2; i < argc; ++i) {
            const std::string_view arg(argv[i]);
            auto next_val = [&](const char* flag) -> std::string {
                if (i + 1 >= argc) {
                    throw std::runtime_error(std::string("Missing value for ") + flag);
                }
                return std::string(argv[++i]);
            };

            if (arg == "--help" || arg == "-h") {
                print_usage();
                return 0;
            }
            if (arg == "--identity") {
                identity_path = next_val("--identity");
            } else if (arg == "--relay") {
                if (!relays_csv.empty()) {
                    relays_csv.push_back(',');
                }
                relays_csv.append(next_val("--relay"));
            } else if (arg == "--community") {
                community_arg = next_val("--community");
            } else if (arg == "--title") {
                title_arg = next_val("--title");
            } else if (arg == "--body") {
                body_arg = next_val("--body");
            } else if (arg == "--parent" || arg == "--post") {
                parent_arg = next_val("--parent/--post");
            } else if (arg == "--target") {
                target_arg = next_val("--target");
            } else if (arg == "--anchor") {
                anchor_arg = next_val("--anchor");
            } else if (arg == "--hide-event") {
                hide_event_arg = next_val("--hide-event");
            } else if (arg == "--ban-user") {
                ban_user_arg = next_val("--ban-user");
            } else if (arg == "--reason") {
                reason_arg = next_val("--reason");
            } else if (arg == "--up") {
                vote_value = 1;
            } else if (arg == "--down") {
                vote_value = -1;
            } else {
                throw std::runtime_error("Unknown option: " + std::string(arg));
            }
        }

        const auto relays =
            parse_relay_list(relays_csv.empty() ? std::string_view{"127.0.0.1:8080"} : relays_csv);

        if (cmd == "keygen") {
            const Identity id = generate_identity();
            save_identity_file(identity_path, id);
            std::cout << "Saved identity to " << identity_path << "\n"
                      << "  author_id: " << to_hex(key_id(id.master.public_key)) << "\n"
                      << "  subkey_fp: " << to_hex(key_id(id.subkey.public_key)) << "\n";
            return 0;
        }

        if (cmd == "register") {
            const Identity id = load_identity_file(identity_path);
            const auto outcome = register_identity(id, relays);
            print_relay_reports(outcome);
            std::cout << "Registered subkey delegation: " << to_hex(outcome.event_id) << "\n";
            return 0;
        }

        if (community_arg.empty()) {
            throw std::runtime_error("--community is required for command '" + std::string(cmd) + "'");
        }
        const Hash32 community_id = resolve_community_id(community_arg);

        if (cmd == "post") {
            const Identity id = load_identity_file(identity_path);
            const auto outcome = publish_post(id, relays, community_id, title_arg, body_arg);
            print_relay_reports(outcome);
            std::cout << "Published POST: " << to_hex(outcome.event_id) << "\n";
            return 0;
        }

        if (cmd == "comment") {
            if (parent_arg.empty()) {
                throw std::runtime_error("--parent is required");
            }
            const Identity id = load_identity_file(identity_path);
            const auto outcome = publish_comment(
                id,
                relays,
                community_id,
                require_hash32_hex(parent_arg, "parent"),
                body_arg);
            print_relay_reports(outcome);
            std::cout << "Published COMMENT: " << to_hex(outcome.event_id) << "\n";
            return 0;
        }

        if (cmd == "vote") {
            if (parent_arg.empty() || !vote_value.has_value()) {
                throw std::runtime_error("--parent and (--up or --down) are required");
            }
            const Identity id = load_identity_file(identity_path);
            const auto outcome = publish_vote(
                id,
                relays,
                community_id,
                require_hash32_hex(parent_arg, "parent"),
                *vote_value);
            print_relay_reports(outcome);
            std::cout << "Published VOTE: " << to_hex(outcome.event_id) << "\n";
            return 0;
        }

        if (cmd == "endorse") {
            if (target_arg.empty()) {
                throw std::runtime_error("--target AUTHOR_ID is required");
            }
            const Identity id = load_identity_file(identity_path);
            const auto outcome = publish_endorse(
                id,
                relays,
                community_id,
                require_hash32_hex(target_arg, "target"));
            print_relay_reports(outcome);
            std::cout << "Published ENDORSE: " << to_hex(outcome.event_id) << "\n";
            return 0;
        }

        if (cmd == "mod") {
            if (hide_event_arg.empty() == ban_user_arg.empty()) {
                throw std::runtime_error("Specify exactly one of --hide-event or --ban-user");
            }
            const Identity id = load_identity_file(identity_path);
            const auto action =
                hide_event_arg.empty() ? ModActionKind::BanUser : ModActionKind::HideEvent;
            const Hash32 target = hide_event_arg.empty()
                                      ? require_hash32_hex(ban_user_arg, "ban-user")
                                      : require_hash32_hex(hide_event_arg, "hide-event");
            const auto outcome =
                publish_mod_action(id, relays, community_id, action, target, reason_arg);
            print_relay_reports(outcome);
            std::cout << "Published MOD_ACTION: " << to_hex(outcome.event_id) << "\n";
            return 0;
        }

        std::optional<Hash32> anchor;
        if (!anchor_arg.empty()) {
            anchor = require_hash32_hex(anchor_arg, "anchor");
        } else if (const auto local_id = try_load_identity_file(identity_path)) {
            anchor = key_id(local_id->master.public_key);
        }

        if (cmd == "feed") {
            const auto feed = fetch_community_feed(relays, community_arg, anchor);
            std::cout << "Community " << community_arg << " (" << short_hex(feed.community_id)
                      << ") — " << feed.posts.size() << " verified post(s)\n";
            for (std::size_t idx = 0; idx < feed.posts.size(); ++idx) {
                const auto& p = feed.posts[idx];
                std::cout << "[" << (idx + 1U) << "] " << p.title << "\n"
                          << "    score=" << std::fixed << std::setprecision(2) << p.weighted_score
                          << " hot=" << p.hot_score
                          << " comments=" << p.comment_count
                          << " author=" << short_hex(p.author_id)
                          << " id=" << to_hex(p.id) << "\n";
            }
            return 0;
        }

        if (cmd == "thread") {
            if (parent_arg.empty()) {
                throw std::runtime_error("--post EVENT_ID is required");
            }
            const Hash32 root_id = require_hash32_hex(parent_arg, "post");
            const auto feed = fetch_community_feed(relays, community_arg, anchor);
            const PostView* root_post = find_post_in_feed(feed, root_id);
            if (root_post == nullptr) {
                throw std::runtime_error(
                    "Post not found or failed local verification: " + parent_arg);
            }

            std::cout << "=== " << root_post->title << " ===\n"
                      << "Author: " << to_hex(root_post->author_id) << "\n"
                      << "ID:     " << to_hex(root_post->id) << "\n\n"
                      << root_post->body << "\n\nComments:\n";
            print_comment_tree(root_post->comments, 1U);
            return 0;
        }

        throw std::runtime_error("Unknown command: " + std::string(cmd));
    } catch (const std::exception& ex) {
        std::cerr << "Error: " << ex.what() << "\n";
        return 1;
    }
}
