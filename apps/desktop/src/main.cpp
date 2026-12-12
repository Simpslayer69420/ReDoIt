#include <QApplication>
#include <QStyleFactory>
#include <QTimer>

#include <csignal>
#include <iostream>
#include <string>
#include <string_view>

#include "main_window.hpp"
#include "protocol_core/version.hpp"

namespace {

void print_usage() {
    std::cout
        << "redoit-desktop " << redoit::protocol_core::version_string()
        << " - Decentralized Forum Desktop Client (Qt 6)\n\n"
        << "Usage: redoit-desktop [options]\n"
        << "  --relay HOST:PORT[,HOST:PORT]  Comma-separated relay endpoints (default: 127.0.0.1:8080)\n"
        << "  --community NAME_OR_HEX        Initial community to load (default: rust)\n"
        << "  --identity PATH                Identity key file path (default: ~/.redoit/identity.key)\n"
        << "  --smoke-test                   Construct UI and exit immediately (headless CI check)\n"
        << "  --help                         Show this help message\n";
}

}  // namespace

int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);

    redoit::desktop::DesktopLaunchOptions opts{};
    bool smoke_test = false;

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
        if (arg == "--relay") {
            opts.relays = next_val("--relay");
        } else if (arg == "--community") {
            opts.community = next_val("--community");
        } else if (arg == "--identity") {
            opts.identity_path = next_val("--identity");
        } else if (arg == "--smoke-test") {
            smoke_test = true;
            opts.skip_initial_refresh = true;
        }
    }

    QApplication app(argc, argv);
    app.setApplicationName("ReDoIt");
    app.setApplicationVersion(
        QString::fromLatin1(redoit::protocol_core::version_string().data(),
                            static_cast<qsizetype>(redoit::protocol_core::version_string().size())));
    if (QStyleFactory::keys().contains("Fusion")) {
        app.setStyle(QStyleFactory::create("Fusion"));
    }

    redoit::desktop::MainWindow window(opts);
    window.show();

    if (smoke_test) {
        QTimer::singleShot(50, &app, &QApplication::quit);
    }

    return app.exec();
}
