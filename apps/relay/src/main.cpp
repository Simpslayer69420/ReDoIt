#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <thread>

#include "net/relay_server.hpp"
#include "protocol_core/version.hpp"

namespace {

volatile std::sig_atomic_t g_shutdown_requested = 0;

void handle_signal(int) {
    g_shutdown_requested = 1;
}

void print_usage() {
    std::cout
        << "redoit-relay " << redoit::protocol_core::version_string() << "\n"
        << "Usage: redoit-relay [options]\n"
        << "  --host HOST        Bind address (default: 127.0.0.1)\n"
        << "  --port PORT        Listen port, 0 for ephemeral (default: 8080)\n"
        << "  --db PATH          SQLite database path (default: relay.db)\n"
        << "  --pow BITS         Minimum PoW leading zero bits (default: 8)\n"
        << "  --workers N        Verification worker threads (default: 2)\n"
        << "  --help             Show this help message\n";
}

}  // namespace

int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGINT, handle_signal);
    std::signal(SIGTERM, handle_signal);

    redoit::relay::net::RelayConfig cfg{};
    std::uint32_t pow_bits = 8U;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        auto next_val = [&](const char* flag) -> std::string {
            if (i + 1 >= argc) {
                std::cerr << "Missing value for " << flag << "\n";
                std::exit(1);
            }
            return std::string(argv[++i]);
        };

        if (arg == "--help" || arg == "-h") {
            print_usage();
            return 0;
        }
        if (arg == "--host") {
            cfg.bind_host = next_val("--host");
        } else if (arg == "--port") {
            cfg.port = static_cast<std::uint16_t>(std::stoul(next_val("--port")));
        } else if (arg == "--db") {
            cfg.db_path = next_val("--db");
        } else if (arg == "--pow") {
            pow_bits = static_cast<std::uint32_t>(std::stoul(next_val("--pow")));
        } else if (arg == "--workers") {
            cfg.worker_threads = static_cast<std::uint32_t>(std::stoul(next_val("--workers")));
        } else {
            std::cerr << "Unknown option: " << arg << "\n";
            print_usage();
            return 1;
        }
    }

    cfg.verifier_config.min_pow = redoit::relay::verify::make_uniform_pow_policy(pow_bits);

    try {
        redoit::relay::net::RelayServer server(cfg);
        server.start();
        std::cout << "redoit-relay listening on ws://" << cfg.bind_host << ":"
                  << server.bound_port() << " (db=" << cfg.db_path
                  << ", pow=" << pow_bits << ")\n"
                  << std::flush;

        while (g_shutdown_requested == 0 && server.is_running()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }

        server.stop();
        std::cout << "redoit-relay stopped cleanly.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "Relay fatal error: " << ex.what() << "\n";
        return 1;
    }
}
