#pragma once

#include <QDateTime>
#include <QLabel>
#include <QString>

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>

#include "protocol_core/types.hpp"

namespace redoit::desktop::theme {

inline constexpr const char* kRedditDarkQss = R"(
QMainWindow, QDialog {
    background-color: #0B1416;
    color: #F2F4F5;
    font-family: "Inter", "Noto Sans", "Segoe UI", sans-serif;
    font-size: 13px;
}

QWidget#canvas {
    background-color: #0B1416;
}

QFrame#topNavBar {
    background-color: #0B1416;
    border-bottom: 1px solid #242E33;
}

QFrame#leftRail {
    background-color: #0B1416;
    border-right: 1px solid #242E33;
}

QFrame#card, QFrame#postCard {
    background-color: #131F23;
    border: 1px solid #242E33;
    border-radius: 12px;
}

QFrame#postCard:hover {
    background-color: #17262B;
    border: 1px solid #35464E;
}

QFrame#bannerCard {
    background-color: #131F23;
    border: 1px solid #242E33;
    border-radius: 12px;
}

QFrame#bannerStrip {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
        stop:0 #FF4500, stop:0.55 #CC3700, stop:1 #1A282D);
    border-top-left-radius: 11px;
    border-top-right-radius: 11px;
}

QFrame#votePill {
    background-color: #1A282D;
    border: 1px solid #243339;
    border-radius: 15px;
}

QScrollArea {
    background-color: #0B1416;
    border: none;
}

QScrollBar:vertical {
    background: #0B1416;
    width: 10px;
    margin: 0px;
}

QScrollBar::handle:vertical {
    background: #26363D;
    min-height: 28px;
    border-radius: 5px;
}

QScrollBar::handle:vertical:hover {
    background: #354A54;
}

QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {
    height: 0px;
}

QLabel {
    color: #F2F4F5;
    background: transparent;
}

QLabel#brandTitle {
    font-size: 18px;
    font-weight: 800;
    color: #F2F4F5;
    letter-spacing: -0.3px;
}

QLabel#bannerTitle {
    font-size: 22px;
    font-weight: 800;
    color: #FFFFFF;
}

QLabel#postCardTitle {
    font-size: 16px;
    font-weight: 700;
    color: #F2F4F5;
}

QLabel#threadTitle {
    font-size: 21px;
    font-weight: 800;
    color: #FFFFFF;
}

QLabel#postBody {
    font-size: 14px;
    color: #D7E0E4;
    line-height: 1.4;
}

QLabel#postSnippet {
    font-size: 13px;
    color: #A8B8C0;
}

QLabel#metaText {
    font-size: 12px;
    color: #8BA2AD;
}

QLabel#sectionHeader {
    font-size: 11px;
    font-weight: 700;
    color: #7B909B;
    letter-spacing: 0.8px;
}

QLabel#cardTitle {
    font-size: 14px;
    font-weight: 700;
    color: #F2F4F5;
}

QLineEdit, QPlainTextEdit {
    background-color: #1A282D;
    color: #F2F4F5;
    border: 1px solid #2A3A42;
    border-radius: 8px;
    padding: 7px 10px;
    selection-background-color: #FF4500;
}

QLineEdit:focus, QPlainTextEdit:focus {
    border: 1px solid #FF4500;
}

QLineEdit#searchPill {
    background-color: #1A282D;
    border: 1px solid #26363E;
    border-radius: 18px;
    padding: 7px 16px;
    font-size: 13px;
}

QLineEdit#searchPill:focus {
    background-color: #203137;
    border: 1px solid #475E68;
}

QListWidget#communityNav {
    background-color: transparent;
    border: none;
    outline: none;
}

QListWidget#communityNav::item {
    color: #D7E0E4;
    padding: 8px 10px;
    border-radius: 8px;
    margin: 1px 0px;
    font-weight: 500;
}

QListWidget#communityNav::item:hover {
    background-color: #162226;
}

QListWidget#communityNav::item:selected {
    background-color: #1D2D33;
    color: #FFFFFF;
    font-weight: 700;
}

QPushButton {
    background-color: #1A282D;
    color: #E8EEF0;
    border: 1px solid #26363E;
    border-radius: 16px;
    padding: 6px 14px;
    font-weight: 600;
}

QPushButton:hover {
    background-color: #24363D;
}

QPushButton:disabled {
    color: #5C707A;
    background-color: #131E22;
    border-color: #1C292E;
}

QPushButton#accentButton {
    background-color: #FF4500;
    border: 1px solid #FF571A;
    color: #FFFFFF;
    font-weight: 700;
}

QPushButton#accentButton:hover {
    background-color: #FF571A;
}

QPushButton#accentButton:disabled {
    background-color: #5E2816;
    border-color: #6B301C;
    color: #9DA7AB;
}

QPushButton#sortPill {
    background-color: transparent;
    border: none;
    color: #8BA2AD;
    border-radius: 15px;
    padding: 6px 14px;
    font-weight: 700;
}

QPushButton#sortPill:hover {
    background-color: #1A282D;
    color: #F2F4F5;
}

QPushButton#sortPillActive {
    background-color: #1E2E34;
    border: 1px solid #30454E;
    color: #FFFFFF;
    border-radius: 15px;
    padding: 6px 14px;
    font-weight: 700;
}

QPushButton#ghostButton {
    background-color: transparent;
    border: none;
    color: #8BA2AD;
    border-radius: 12px;
    padding: 4px 10px;
    font-weight: 600;
}

QPushButton#ghostButton:hover {
    background-color: #1E2E34;
    color: #F2F4F5;
}

QPushButton#voteUpBtn {
    background-color: transparent;
    border: none;
    color: #C7D3D9;
    border-radius: 14px;
    padding: 4px 10px;
    font-weight: 700;
}

QPushButton#voteUpBtn:hover {
    background-color: #26363D;
    color: #FF4500;
}

QPushButton#voteDownBtn {
    background-color: transparent;
    border: none;
    color: #C7D3D9;
    border-radius: 14px;
    padding: 4px 10px;
    font-weight: 700;
}

QPushButton#voteDownBtn:hover {
    background-color: #26363D;
    color: #7193FF;
}

QStatusBar {
    background-color: #080F11;
    color: #8BA2AD;
    border-top: 1px solid #1E282C;
    padding: 4px 14px;
    font-size: 12px;
}
)";

[[nodiscard]] inline QString short_hex(const protocol_core::Hash32& h) {
    return QString::fromStdString(protocol_core::to_hex(h).substr(0, 10U));
}

[[nodiscard]] inline QString full_hex(const protocol_core::Hash32& h) {
    return QString::fromStdString(protocol_core::to_hex(h));
}

[[nodiscard]] inline QString format_score(double score) {
    if (std::abs(score - std::round(score)) < 0.005) {
        return QString::number(static_cast<long long>(std::llround(score)));
    }
    return QString::number(score, 'f', 2);
}

[[nodiscard]] inline QString avatar_color_hex(const protocol_core::Hash32& id) {
    static constexpr std::array<const char*, 8> kPalette{
        "#FF4500",
        "#0079D3",
        "#46D160",
        "#FF585B",
        "#7193FF",
        "#FFB000",
        "#00A6A5",
        "#EA0027",
    };
    const auto idx = static_cast<std::size_t>(std::to_integer<std::uint8_t>(id[0])) % kPalette.size();
    return QString::fromLatin1(kPalette[idx]);
}

[[nodiscard]] inline QString format_exact_time(std::uint64_t unix_seconds) {
    if (unix_seconds == 0ULL) {
        return "pending";
    }
    return QDateTime::fromSecsSinceEpoch(static_cast<qint64>(unix_seconds))
        .toString("yyyy-MM-dd HH:mm:ss");
}

[[nodiscard]] inline QString format_relative_time(std::uint64_t unix_seconds) {
    if (unix_seconds == 0ULL) {
        return "just now";
    }
    const auto now_s = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
    if (now_s <= unix_seconds) {
        return "just now";
    }
    const std::uint64_t diff = now_s - unix_seconds;
    if (diff < 60ULL) {
        return "just now";
    }
    if (diff < 3600ULL) {
        return QString::number(diff / 60ULL) + "m ago";
    }
    if (diff < 86400ULL) {
        return QString::number(diff / 3600ULL) + "h ago";
    }
    return QString::number(diff / 86400ULL) + "d ago";
}

[[nodiscard]] inline QLabel* make_avatar_badge(
    const protocol_core::Hash32& id,
    int size,
    QWidget* parent) {
    const QString initials =
        QString::fromStdString(protocol_core::to_hex(id).substr(0, 2U)).toUpper();
    auto* badge = new QLabel(initials, parent);
    badge->setFixedSize(size, size);
    badge->setAlignment(Qt::AlignCenter);
    const int radius = size / 2;
    const int font_px = std::max(9, size / 2 - 1);
    badge->setStyleSheet(QString("background-color: %1; color: #FFFFFF; border-radius: %2px; "
                                 "font-weight: 800; font-size: %3px;")
                             .arg(avatar_color_hex(id))
                             .arg(radius)
                             .arg(font_px));
    return badge;
}

}  // namespace redoit::desktop::theme
