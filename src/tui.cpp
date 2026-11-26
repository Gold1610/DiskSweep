#include "tui.hpp"

#include "cleaner.hpp"
#include "drives.hpp"
#include "i18n.hpp"
#include "scanner.hpp"
#include "win_utils.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

constexpr int kMinConsoleWidth = 72;
constexpr int kMaxConsoleWidth = 100;
constexpr int kDefaultConsoleWidth = 80;
constexpr int kMinConsoleRows = 18;
constexpr int kMaxConsoleRows = 40;
constexpr int kDefaultConsoleRows = 25;
constexpr const char* kAppVersion = "1.0.0";

constexpr const char* kAnsiReset = "\x1b[0m";
constexpr const char* kAnsiBold = "\x1b[1m";
constexpr const char* kAnsiDim = "\x1b[2m";
constexpr const char* kAnsiRed = "\x1b[31m";
constexpr const char* kAnsiGreen = "\x1b[32m";
constexpr const char* kAnsiYellow = "\x1b[33m";
constexpr const char* kAnsiMagenta = "\x1b[35m";
constexpr const char* kAnsiCyan = "\x1b[36m";
constexpr const char* kAnsiBrightCyan = "\x1b[1;36m";
constexpr const char* kAnsiBrightGreen = "\x1b[1;32m";
constexpr const char* kAnsiBrightYellow = "\x1b[1;33m";
constexpr const char* kAnsiBrightWhite = "\x1b[1;37m";

bool is_combining_codepoint(uint32_t cp) noexcept {
    return (cp >= 0x0300U && cp <= 0x036FU) ||
           (cp >= 0x1AB0U && cp <= 0x1AFFU) ||
           (cp >= 0x1DC0U && cp <= 0x1DFFU) ||
           (cp >= 0x20D0U && cp <= 0x20FFU) ||
           (cp >= 0xFE20U && cp <= 0xFE2FU);
}

bool is_wide_codepoint(uint32_t cp) noexcept {
    return (cp >= 0x1100U && cp <= 0x115FU) ||
           (cp >= 0x2E80U && cp <= 0x9FFFU) ||
           (cp >= 0xAC00U && cp <= 0xD7A3U) ||
           (cp >= 0xF900U && cp <= 0xFAFFU) ||
           (cp >= 0xFE10U && cp <= 0xFE1FU) ||
           (cp >= 0xFE30U && cp <= 0xFE6FU) ||
           (cp >= 0xFF01U && cp <= 0xFF60U) ||
           (cp >= 0xFFE0U && cp <= 0xFFE6U) ||
           (cp >= 0x1F300U && cp <= 0x1FAFFU);
}

std::size_t codepoint_width(uint32_t cp) noexcept {
    if (cp < 0x20U || (cp >= 0x7FU && cp < 0xA0U)) {
        return 0;
    }
    if (is_combining_codepoint(cp)) {
        return 0;
    }
    if (is_wide_codepoint(cp)) {
        return 2;
    }
    return 1;
}

bool decode_utf8_step(std::string_view text, std::size_t& pos, uint32_t& out_cp, std::size_t& out_bytes) noexcept {
    if (pos >= text.size()) {
        return false;
    }
    const unsigned char b0 = static_cast<unsigned char>(text[pos]);
    if (b0 < 0x80U) {
        out_cp = b0;
        out_bytes = 1;
        pos += 1;
        return true;
    }

    auto is_cont = [&](std::size_t idx) noexcept -> bool {
        return idx < text.size() && (static_cast<unsigned char>(text[idx]) & 0xC0U) == 0x80U;
    };

    if ((b0 & 0xE0U) == 0xC0U && b0 >= 0xC2U && is_cont(pos + 1)) {
        out_cp = ((static_cast<uint32_t>(b0 & 0x1FU)) << 6) |
                 static_cast<uint32_t>(static_cast<unsigned char>(text[pos + 1]) & 0x3FU);
        out_bytes = 2;
        pos += 2;
        return true;
    }
    if ((b0 & 0xF0U) == 0xE0U && is_cont(pos + 1) && is_cont(pos + 2)) {
        out_cp = ((static_cast<uint32_t>(b0 & 0x0FU)) << 12) |
                 ((static_cast<uint32_t>(static_cast<unsigned char>(text[pos + 1]) & 0x3FU)) << 6) |
                 static_cast<uint32_t>(static_cast<unsigned char>(text[pos + 2]) & 0x3FU);
        out_bytes = 3;
        pos += 3;
        return true;
    }
    if ((b0 & 0xF8U) == 0xF0U && b0 <= 0xF4U && is_cont(pos + 1) && is_cont(pos + 2) && is_cont(pos + 3)) {
        out_cp = ((static_cast<uint32_t>(b0 & 0x07U)) << 18) |
                 ((static_cast<uint32_t>(static_cast<unsigned char>(text[pos + 1]) & 0x3FU)) << 12) |
                 ((static_cast<uint32_t>(static_cast<unsigned char>(text[pos + 2]) & 0x3FU)) << 6) |
                 static_cast<uint32_t>(static_cast<unsigned char>(text[pos + 3]) & 0x3FU);
        out_bytes = 4;
        pos += 4;
        return true;
    }

    out_cp = 0xFFFDU;
    out_bytes = 1;
    pos += 1;
    return true;
}

bool skip_ansi_csi(std::string_view text, std::size_t& pos) noexcept {
    if (pos + 1 >= text.size() || text[pos] != '\x1b' || text[pos + 1] != '[') {
        return false;
    }
    pos += 2;
    while (pos < text.size()) {
        const unsigned char ch = static_cast<unsigned char>(text[pos]);
        ++pos;
        if (ch >= 0x40U && ch <= 0x7EU) {
            break;
        }
    }
    return true;
}

wchar_t to_upper_ascii(wchar_t ch) noexcept {
    if (ch >= L'A' && ch <= L'Z') {
        return ch;
    }
    if (ch >= L'a' && ch <= L'z') {
        return static_cast<wchar_t>(ch - L'a' + L'A');
    }
    return L'\0';
}

bool equals_ascii_ci(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const wchar_t ca = (a[i] >= L'A' && a[i] <= L'Z') ? static_cast<wchar_t>(a[i] - L'A' + L'a') : a[i];
        const wchar_t cb = (b[i] >= L'A' && b[i] <= L'Z') ? static_cast<wchar_t>(b[i] - L'A' + L'a') : b[i];
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

std::string replace_all_substrings(std::string text, std::string_view from, std::string_view to) {
    if (from.empty()) {
        return text;
    }
    std::size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
    return text;
}

struct ConsoleTheme {
    bool ansi = false;
    bool unicode = false;
    int width = kDefaultConsoleWidth;
    int rows = kDefaultConsoleRows;

    std::string tl() const { return unicode ? "\xE2\x95\xAD" : "+"; }
    std::string tr() const { return unicode ? "\xE2\x95\xAE" : "+"; }
    std::string bl() const { return unicode ? "\xE2\x95\xB0" : "+"; }
    std::string br() const { return unicode ? "\xE2\x95\xAF" : "+"; }
    std::string ml() const { return unicode ? "\xE2\x94\x9C" : "+"; }
    std::string mr() const { return unicode ? "\xE2\x94\xA4" : "+"; }
    std::string h() const { return unicode ? "\xE2\x94\x80" : "-"; }
    std::string v() const { return unicode ? "\xE2\x94\x82" : "|"; }

    std::string color(const char* ansi_code, std::string_view text) const {
        if (!ansi) {
            return std::string(text);
        }
        std::string out(ansi_code);
        out.append(text);
        out.append(kAnsiReset);
        return out;
    }

    std::string sanitize(std::string_view text) const {
        if (unicode) {
            return std::string(text);
        }
        std::string out(text);
        out = replace_all_substrings(std::move(out), "\xE2\x86\x91", "Up");
        out = replace_all_substrings(std::move(out), "\xE2\x86\x93", "Down");
        return out;
    }
};

ConsoleTheme detect_console_theme(const ConsoleSession& session) noexcept {
    ConsoleTheme theme;
    theme.ansi = session.vt_enabled();
    theme.unicode = session.vt_enabled();

    int cols = kDefaultConsoleWidth;
    int rows = kDefaultConsoleRows;
    const HANDLE out_handle = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out_handle != INVALID_HANDLE_VALUE && out_handle != nullptr) {
        CONSOLE_SCREEN_BUFFER_INFO info{};
        if (GetConsoleScreenBufferInfo(out_handle, &info) != 0) {
            cols = static_cast<int>(info.srWindow.Right - info.srWindow.Left + 1);
            rows = static_cast<int>(info.srWindow.Bottom - info.srWindow.Top + 1);
        }
    }
    theme.width = clamp_console_width(cols);
    theme.rows = clamp_console_rows(rows);
    return theme;
}

class ConsoleCursorGuard {
public:
    ConsoleCursorGuard() noexcept {
        out_handle_ = GetStdHandle(STD_OUTPUT_HANDLE);
        if (out_handle_ != INVALID_HANDLE_VALUE && out_handle_ != nullptr) {
            if (GetConsoleCursorInfo(out_handle_, &prev_info_) != 0) {
                has_info_ = true;
                CONSOLE_CURSOR_INFO hidden = prev_info_;
                hidden.bVisible = FALSE;
                SetConsoleCursorInfo(out_handle_, &hidden);
            }
        }
    }

    ~ConsoleCursorGuard() {
        if (has_info_ && out_handle_ != INVALID_HANDLE_VALUE && out_handle_ != nullptr) {
            SetConsoleCursorInfo(out_handle_, &prev_info_);
        }
    }

    ConsoleCursorGuard(const ConsoleCursorGuard&) = delete;
    ConsoleCursorGuard& operator=(const ConsoleCursorGuard&) = delete;
    ConsoleCursorGuard(ConsoleCursorGuard&&) = delete;
    ConsoleCursorGuard& operator=(ConsoleCursorGuard&&) = delete;

private:
    HANDLE out_handle_ = INVALID_HANDLE_VALUE;
    CONSOLE_CURSOR_INFO prev_info_{};
    bool has_info_ = false;
};

std::string repeat_str(const std::string& unit, std::size_t count) {
    std::string out;
    out.reserve(unit.size() * count);
    for (std::size_t i = 0; i < count; ++i) {
        out.append(unit);
    }
    return out;
}

struct TitledBorderParts {
    std::string left_dashes;
    std::string label;
    std::string right_dashes;
};

TitledBorderParts build_titled_border_parts(std::string_view h_unit, std::string_view title, int console_width) {
    const std::size_t clamped_width = static_cast<std::size_t>(clamp_console_width(console_width));
    const std::size_t total_dash = clamped_width - 2U;
    TitledBorderParts parts;
    const std::string dash_unit(h_unit);
    if (title.empty()) {
        parts.left_dashes = repeat_str(dash_unit, total_dash);
        return parts;
    }

    const std::size_t max_title_w = (total_dash > 6U) ? (total_dash - 6U) : total_dash;
    parts.label = " " + truncate_utf8_no_pad(title, max_title_w) + " ";
    const std::size_t label_vis = utf8_display_width(parts.label);
    const std::size_t left_count = 2U;
    const std::size_t right_count =
        (total_dash > left_count + label_vis) ? (total_dash - left_count - label_vis) : 0U;
    parts.left_dashes = repeat_str(dash_unit, left_count);
    parts.right_dashes = repeat_str(dash_unit, right_count);
    return parts;
}

class FrameBuilder {
public:
    explicit FrameBuilder(const ConsoleTheme& theme) : theme_(theme) {}

    std::size_t inner_width() const noexcept {
        return static_cast<std::size_t>(theme_.width) - 4U;
    }

    void add_top(std::string_view title = "") {
        add_border_line(theme_.tl(), theme_.tr(), title);
    }

    void add_sep(std::string_view title = "") {
        add_border_line(theme_.ml(), theme_.mr(), title);
    }

    void add_bottom() {
        add_border_line(theme_.bl(), theme_.br(), "");
    }

    void add_row(std::string_view content) {
        const std::size_t max_inner = inner_width();
        const std::size_t vis = utf8_display_width(content);
        const std::size_t pad = (vis < max_inner) ? (max_inner - vis) : 0U;

        const std::string bar = theme_.color(kAnsiCyan, theme_.v());
        buf_.append(bar);
        buf_.push_back(' ');
        buf_.append(content);
        buf_.append(pad, ' ');
        buf_.push_back(' ');
        buf_.append(bar);
        finish_line();
    }

    void add_wrapped_row(std::string_view plain_text, const char* ansi_color = nullptr) {
        const std::size_t max_inner = inner_width();
        const std::string clean = theme_.sanitize(plain_text);
        if (clean.empty()) {
            add_row("");
            return;
        }
        std::size_t pos = 0;
        while (pos < clean.size()) {
            std::size_t line_start = pos;
            std::size_t last_space_end = pos;
            std::size_t last_space_next = pos;
            std::size_t width_acc = 0;
            std::size_t cur = pos;
            bool hit_newline = false;
            while (cur < clean.size()) {
                const std::size_t prev = cur;
                uint32_t cp = 0;
                std::size_t bytes = 0;
                decode_utf8_step(clean, cur, cp, bytes);
                if (cp == '\n') {
                    last_space_end = prev;
                    last_space_next = cur;
                    hit_newline = true;
                    break;
                }
                const std::size_t cw = codepoint_width(cp);
                if (width_acc + cw > max_inner) {
                    break;
                }
                width_acc += cw;
                if (cp == ' ') {
                    last_space_end = prev;
                    last_space_next = cur;
                }
                if (cur == clean.size()) {
                    last_space_end = cur;
                    last_space_next = cur;
                }
            }

            std::size_t chunk_end = cur;
            std::size_t next_pos = cur;
            if (hit_newline) {
                chunk_end = last_space_end;
                next_pos = last_space_next;
            } else if (cur < clean.size() && last_space_end > line_start) {
                chunk_end = last_space_end;
                next_pos = last_space_next;
            } else if (cur == clean.size()) {
                chunk_end = cur;
                next_pos = cur;
            }
            if (!hit_newline && chunk_end == line_start && cur < clean.size()) {
                uint32_t cp = 0;
                std::size_t bytes = 0;
                std::size_t tmp = line_start;
                decode_utf8_step(clean, tmp, cp, bytes);
                chunk_end = tmp;
                next_pos = tmp;
            }

            const std::string_view slice(clean.data() + line_start, chunk_end - line_start);
            add_row(ansi_color != nullptr ? theme_.color(ansi_code_or_empty(ansi_color), slice)
                                          : std::string(slice));
            pos = next_pos;
            while (pos < clean.size() && clean[pos] == ' ') {
                ++pos;
            }
        }
    }

    void add_blank() {
        finish_line();
    }

    std::size_t line_count() const noexcept {
        return line_count_;
    }

    std::string take() {
        if (theme_.ansi) {
            buf_.append("\x1b[J");
        }
        return std::move(buf_);
    }

private:
    static const char* ansi_code_or_empty(const char* code) noexcept {
        return code != nullptr ? code : "";
    }

    void add_border_line(const std::string& left, const std::string& right, std::string_view title) {
        const std::string clean_title = title.empty() ? std::string{} : theme_.sanitize(title);
        const TitledBorderParts parts = build_titled_border_parts(theme_.h(), clean_title, theme_.width);
        std::string line = theme_.color(kAnsiCyan, left);
        line.append(theme_.color(kAnsiCyan, parts.left_dashes));
        if (!parts.label.empty()) {
            line.append(theme_.color(kAnsiBrightCyan, parts.label));
            line.append(theme_.color(kAnsiCyan, parts.right_dashes));
        }
        line.append(theme_.color(kAnsiCyan, right));
        buf_.append(line);
        finish_line();
    }

    void finish_line() {
        if (theme_.ansi) {
            buf_.append("\x1b[K");
        }
        buf_.push_back('\n');
        ++line_count_;
    }

    const ConsoleTheme& theme_;
    std::string buf_;
    std::size_t line_count_ = 0;
};

void write_console_text(const std::string& utf8_text) {
    const HANDLE out_handle = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (out_handle != INVALID_HANDLE_VALUE && out_handle != nullptr && GetConsoleMode(out_handle, &mode) != 0) {
        const std::wstring wide = utf8_to_wide(utf8_text);
        if (!wide.empty()) {
            const wchar_t* ptr = wide.data();
            DWORD remaining = static_cast<DWORD>(wide.size());
            while (remaining > 0) {
                DWORD written = 0;
                const DWORD chunk = std::min<DWORD>(remaining, 32768U);
                if (WriteConsoleW(out_handle, ptr, chunk, &written, nullptr) == 0) {
                    break;
                }
                ptr += written;
                remaining -= written;
            }
            return;
        }
    }
    std::fwrite(utf8_text.data(), 1, utf8_text.size(), stdout);
    std::fflush(stdout);
}

void clear_legacy_console_buffer() {
    const HANDLE out_handle = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out_handle == INVALID_HANDLE_VALUE || out_handle == nullptr) {
        return;
    }
    CONSOLE_SCREEN_BUFFER_INFO csbi{};
    if (GetConsoleScreenBufferInfo(out_handle, &csbi) == 0) {
        return;
    }
    const DWORD cell_count =
        static_cast<DWORD>(csbi.dwSize.X) * static_cast<DWORD>(csbi.dwSize.Y);
    const COORD home{0, 0};
    DWORD written = 0;
    FillConsoleOutputCharacterW(out_handle, L' ', cell_count, home, &written);
    FillConsoleOutputAttribute(out_handle, csbi.wAttributes, cell_count, home, &written);
    SetConsoleCursorPosition(out_handle, home);
}

void render_screen(const ConsoleTheme& theme, const std::string& frame, bool full_clear) {
    if (theme.ansi) {
        std::string out;
        out.reserve(frame.size() + 16U);
        if (full_clear) {
            out.append("\x1b[2J");
        }
        out.append("\x1b[H");
        out.append(frame);
        write_console_text(out);
    } else {
        clear_legacy_console_buffer();
        write_console_text(frame);
    }
}

RawKey read_raw_key() {
    const HANDLE in_handle = GetStdHandle(STD_INPUT_HANDLE);
    if (in_handle == INVALID_HANDLE_VALUE || in_handle == nullptr) {
        return RawKey::escape;
    }

    for (;;) {
        INPUT_RECORD record{};
        DWORD events_read = 0;
        if (ReadConsoleInputW(in_handle, &record, 1, &events_read) == 0 || events_read == 0) {
            return RawKey::escape;
        }
        if (record.EventType != KEY_EVENT || record.Event.KeyEvent.bKeyDown == FALSE) {
            continue;
        }
        const RawKey mapped = translate_console_key_event(
            record.Event.KeyEvent.wVirtualKeyCode,
            record.Event.KeyEvent.uChar.UnicodeChar);
        if (mapped != RawKey::none) {
            return mapped;
        }
    }
}

std::string format_more_paths_line(std::size_t extra, Language lang) {
    return "... (+" + std::to_string(extra) + (lang == Language::vi ? " mục khác)" : " more)");
}

void add_app_header(FrameBuilder& fb, const ConsoleTheme& theme, const Strings& s, bool elevated) {
    fb.add_top("");
    const std::string badge = elevated ? s.admin_badge : s.standard_user_badge;
    const std::string badge_colored =
        theme.color(elevated ? kAnsiBrightYellow : kAnsiDim, badge);
    const std::string left = theme.color(kAnsiBrightCyan, s.app_title) + "  " +
                             theme.color(kAnsiDim, s.app_subtitle);
    const std::size_t left_vis = utf8_display_width(left);
    const std::size_t badge_vis = utf8_display_width(badge);
    const std::size_t inner = fb.inner_width();
    const std::size_t gap = (inner > left_vis + badge_vis) ? (inner - left_vis - badge_vis) : 1U;
    fb.add_row(left + std::string(gap, ' ') + badge_colored);
}

const char* usage_ansi_color(UsageLevel level) noexcept {
    switch (level) {
        case UsageLevel::low:
            return kAnsiGreen;
        case UsageLevel::medium:
            return kAnsiYellow;
        case UsageLevel::critical:
            return kAnsiRed;
    }
    return kAnsiGreen;
}

std::string localized_item_title(const CleanupItem& item, Language lang) {
    return (lang == Language::vi && !item.title_vi.empty()) ? item.title_vi : item.title_en;
}

std::string localized_item_desc(const CleanupItem& item, Language lang) {
    return (lang == Language::vi && !item.desc_vi.empty()) ? item.desc_vi : item.desc_en;
}

std::string colorize_if(bool ansi, const char* ansi_code, std::string_view text) {
    if (!ansi) {
        return std::string(text);
    }
    std::string out(ansi_code);
    out.append(text);
    out.append(kAnsiReset);
    return out;
}

std::string colored_safety_tag(bool ansi, const Strings& s, SafetyTier tier) {
    switch (tier) {
        case SafetyTier::safe:
            return colorize_if(ansi, kAnsiGreen, pad_or_truncate_utf8(s.tag_safe, 11));
        case SafetyTier::review:
            return colorize_if(ansi, kAnsiYellow, pad_or_truncate_utf8(s.tag_review, 11));
        case SafetyTier::info_only:
            return colorize_if(ansi, kAnsiCyan, pad_or_truncate_utf8(s.tag_info, 11));
    }
    return pad_or_truncate_utf8(s.tag_safe, 11);
}

std::string colored_safety_tag(const ConsoleTheme& theme, const Strings& s, SafetyTier tier) {
    return colored_safety_tag(theme.ansi, s, tier);
}

std::string format_drive_label(const DriveInfo& drive, const Strings& s) {
    std::string label = drive.label.empty() ? s.drive_unnamed_label : wide_to_utf8(drive.label);
    if (drive.removable) {
        label += " " + s.drive_removable_tag;
    }
    return label;
}

void add_drive_overview_section(FrameBuilder& fb,
                                const ConsoleTheme& theme,
                                const Strings& s,
                                const std::vector<DriveInfo>& drives) {
    fb.add_sep(s.drives_overview_title);
    const std::size_t inner = fb.inner_width();
    const std::size_t drv_w = 5U;
    const std::size_t fixed_cols = drv_w + 9U + 9U + 9U + 15U + 5U;
    const std::size_t label_w = (inner > fixed_cols + 8U) ? (inner - fixed_cols) : 8U;

    const std::string hdr =
        pad_or_truncate_utf8(s.col_drive, drv_w) + " " +
        pad_or_truncate_utf8(s.col_label, label_w) + " " +
        pad_or_truncate_utf8(s.col_total, 9, true) + " " +
        pad_or_truncate_utf8(s.col_used, 9, true) + " " +
        pad_or_truncate_utf8(s.col_free, 9, true) + " " +
        pad_or_truncate_utf8(s.col_usage, 15);
    fb.add_row(theme.color(kAnsiBold, hdr));

    for (const DriveInfo& d : drives) {
        const uint64_t used = (d.total_bytes >= d.free_bytes) ? (d.total_bytes - d.free_bytes) : 0ULL;
        const double ratio =
            (d.total_bytes > 0) ? (static_cast<double>(used) / static_cast<double>(d.total_bytes)) : 0.0;
        const int pct = static_cast<int>(std::llround(std::clamp(ratio, 0.0, 1.0) * 100.0));
        const char* bar_color = usage_ansi_color(classify_usage_ratio(ratio));
        const std::string bar = theme.color(bar_color, build_usage_bar(ratio, 10, theme.unicode));
        const std::string pct_str = pad_or_truncate_utf8(std::to_string(pct) + "%", 4, true);
        const std::string drive_str = std::string(1, static_cast<char>(d.letter)) + ":";

        const std::string row =
            pad_or_truncate_utf8(drive_str, drv_w) + " " +
            pad_or_truncate_utf8(format_drive_label(d, s), label_w) + " " +
            pad_or_truncate_utf8(format_bytes(d.total_bytes), 9, true) + " " +
            pad_or_truncate_utf8(format_bytes(used), 9, true) + " " +
            pad_or_truncate_utf8(format_bytes(d.free_bytes), 9, true) + " " +
            bar + " " + theme.color(bar_color, pct_str);
        fb.add_row(row);
    }
}

Language prompt_language_screen(const ConsoleSession& session, Language default_lang, bool& out_quit) {
    out_quit = false;
    int cursor = (default_lang == Language::vi) ? 1 : 0;
    bool first_draw = true;

    for (;;) {
        const ConsoleTheme theme = detect_console_theme(session);
        const Language preview_lang = (cursor == 1) ? Language::vi : Language::en;
        const Strings& s = get_strings(preview_lang);

        FrameBuilder fb(theme);
        add_app_header(fb, theme, s, is_process_elevated());
        fb.add_sep(s.language_prompt_title);
        fb.add_row("");

        const std::string def_tag_en = (default_lang == Language::en) ? " *" : "";
        const std::string def_tag_vi = (default_lang == Language::vi) ? " *" : "";
        const std::string opt1 = (cursor == 0 ? theme.color(kAnsiBrightCyan, "> ") : "  ") +
                                 (cursor == 0 ? theme.color(kAnsiBrightWhite, s.language_option_en + def_tag_en)
                                              : (s.language_option_en + def_tag_en));
        const std::string opt2 = (cursor == 1 ? theme.color(kAnsiBrightCyan, "> ") : "  ") +
                                 (cursor == 1 ? theme.color(kAnsiBrightWhite, s.language_option_vi + def_tag_vi)
                                              : (s.language_option_vi + def_tag_vi));
        fb.add_row(opt1);
        fb.add_row(opt2);
        fb.add_row("");
        fb.add_sep();
        fb.add_wrapped_row(s.language_prompt_hint, kAnsiDim);
        fb.add_bottom();

        render_screen(theme, fb.take(), first_draw);
        first_draw = false;

        switch (read_raw_key()) {
            case RawKey::up:
            case RawKey::key_k:
            case RawKey::down:
            case RawKey::key_j:
            case RawKey::key_l:
                cursor = 1 - cursor;
                break;
            case RawKey::digit_1:
                return Language::en;
            case RawKey::digit_2:
                return Language::vi;
            case RawKey::enter:
                return (cursor == 1) ? Language::vi : Language::en;
            case RawKey::key_q:
            case RawKey::escape:
                out_quit = true;
                return preview_lang;
            default:
                break;
        }
    }
}

bool prompt_drive_selection_screen(const ConsoleSession& session,
                                   Language& lang,
                                   bool elevated,
                                   const std::vector<DriveInfo>& drives,
                                   std::vector<bool>& selected) {
    std::size_t cursor = 0;
    std::string notice;
    bool first_draw = true;

    for (;;) {
        const ConsoleTheme theme = detect_console_theme(session);
        const Strings& s = get_strings(lang);

        FrameBuilder fb(theme);
        add_app_header(fb, theme, s, elevated);
        add_drive_overview_section(fb, theme, s, drives);
        fb.add_sep(s.select_drives_title);

        for (std::size_t i = 0; i < drives.size(); ++i) {
            const bool active = (i == cursor);
            const std::string ptr = active ? theme.color(kAnsiBrightCyan, "> ") : "  ";
            const std::string chk =
                selected[i] ? theme.color(kAnsiBrightGreen, "[x]") : theme.color(kAnsiDim, "[ ]");
            const std::string line_text =
                std::string(1, static_cast<char>(drives[i].letter)) + ":\\  " +
                format_drive_label(drives[i], s) + "  (" +
                format_bytes(drives[i].free_bytes) + " / " +
                format_bytes(drives[i].total_bytes) + ")";
            const std::string formatted =
                ptr + chk + " " +
                (active ? theme.color(kAnsiBrightWhite, pad_or_truncate_utf8(line_text, fb.inner_width() - 6U))
                        : pad_or_truncate_utf8(line_text, fb.inner_width() - 6U));
            fb.add_row(formatted);
        }

        if (!notice.empty()) {
            fb.add_sep();
            fb.add_wrapped_row(s.warning_prefix + notice, kAnsiBrightYellow);
        }

        fb.add_sep();
        fb.add_wrapped_row(s.select_drives_hint, kAnsiDim);
        fb.add_bottom();

        render_screen(theme, fb.take(), first_draw);
        first_draw = false;

        const RawKey key = read_raw_key();
        notice.clear();
        switch (key) {
            case RawKey::up:
            case RawKey::key_k:
                if (cursor > 0) {
                    --cursor;
                }
                break;
            case RawKey::down:
            case RawKey::key_j:
                if (cursor + 1 < drives.size()) {
                    ++cursor;
                }
                break;
            case RawKey::space:
                selected[cursor] = !selected[cursor];
                break;
            case RawKey::key_a:
                std::fill(selected.begin(), selected.end(), true);
                break;
            case RawKey::key_l:
                lang = (lang == Language::en) ? Language::vi : Language::en;
                break;
            case RawKey::enter: {
                const bool any = std::any_of(selected.begin(), selected.end(), [](bool v) { return v; });
                if (!any) {
                    notice = s.no_drive_selected_warning;
                    break;
                }
                return true;
            }
            case RawKey::key_q:
            case RawKey::escape:
                return false;
            default:
                break;
        }
    }
}

void render_scanning_progress(const ConsoleSession& session,
                              Language lang,
                              bool elevated,
                              const std::string& target,
                              bool first_draw) {
    const ConsoleTheme theme = detect_console_theme(session);
    const Strings& s = get_strings(lang);

    FrameBuilder fb(theme);
    add_app_header(fb, theme, s, elevated);
    fb.add_sep(s.scanning_title);
    fb.add_row("");
    fb.add_wrapped_row(s.scanning_target_prefix + target, kAnsiBrightCyan);
    fb.add_row("");
    fb.add_bottom();
    render_screen(theme, fb.take(), first_draw);
}

void show_detail_modal(const ConsoleSession& session,
                       Language& lang,
                       bool elevated,
                       const CleanupItem& item) {
    bool first_draw = true;
    for (;;) {
        const ConsoleTheme theme = detect_console_theme(session);
        const Strings& s = get_strings(lang);

        FrameBuilder fb(theme);
        add_app_header(fb, theme, s, elevated);
        fb.add_sep(s.details_title);
        fb.add_wrapped_row(localized_item_title(item, lang), kAnsiBrightWhite);
        fb.add_wrapped_row(localized_item_desc(item, lang), kAnsiDim);
        fb.add_row("");

        const std::string drive_val =
            (item.drive_letter != L'\0') ? std::string(1, static_cast<char>(item.drive_letter)) + ":\\" : "-";
        std::string tier_str = colored_safety_tag(theme, s, item.tier);
        if (item.requires_admin) {
            tier_str += " " + theme.color(kAnsiMagenta, s.tag_admin);
        }

        fb.add_row(theme.color(kAnsiBold, s.details_drive_label) + drive_val);
        fb.add_row(theme.color(kAnsiBold, s.details_tier_label) + tier_str);
        fb.add_row(theme.color(kAnsiBold, s.details_files_label) + format_detail_file_count(item));
        fb.add_row(theme.color(kAnsiBold, s.details_size_label) + format_bytes(item.size_bytes));
        fb.add_sep(s.details_paths_label);

        const std::size_t max_paths = compute_detail_path_limit(theme.rows);
        if (item.target_paths.empty()) {
            for (const std::string& path : format_detail_paths(item, max_paths, lang)) {
                fb.add_wrapped_row("  " + path);
            }
        } else {
            const std::size_t total_paths = item.target_paths.size();
            const std::size_t row_cap = (theme.rows > 4) ? static_cast<std::size_t>(theme.rows - 4) : 1U;
            std::size_t shown = 0;
            for (std::size_t i = 0; i < total_paths && i < max_paths; ++i) {
                const std::string utf8_path = "  " + wide_to_utf8(item.target_paths[i]);
                FrameBuilder probe(theme);
                probe.add_wrapped_row(utf8_path);
                const std::size_t need_more_line = (i + 1U < total_paths) ? 1U : 0U;
                if (shown > 0 && fb.line_count() + probe.line_count() + need_more_line > row_cap) {
                    break;
                }
                fb.add_wrapped_row(utf8_path);
                ++shown;
            }
            if (total_paths > shown) {
                fb.add_wrapped_row("  " + format_more_paths_line(total_paths - shown, lang));
            }
        }

        fb.add_sep();
        fb.add_wrapped_row(s.details_back_hint, kAnsiDim);
        fb.add_bottom();

        render_screen(theme, fb.take(), first_draw);
        first_draw = false;

        switch (read_raw_key()) {
            case RawKey::enter:
            case RawKey::escape:
            case RawKey::key_d:
            case RawKey::key_q:
                return;
            case RawKey::key_l:
                lang = (lang == Language::en) ? Language::vi : Language::en;
                break;
            default:
                break;
        }
    }
}

enum class UacChoice {
    skip_admin,
    relaunch_admin,
    back
};

UacChoice prompt_uac_screen(const ConsoleSession& session, Language& lang, bool elevated) {
    bool first_draw = true;
    for (;;) {
        const ConsoleTheme theme = detect_console_theme(session);
        const Strings& s = get_strings(lang);

        FrameBuilder fb(theme);
        add_app_header(fb, theme, s, elevated);
        fb.add_sep(s.uac_title);
        fb.add_row("");
        fb.add_wrapped_row(s.uac_message, kAnsiBrightYellow);
        fb.add_row("");
        fb.add_wrapped_row("  " + s.uac_option_skip, kAnsiGreen);
        fb.add_wrapped_row("  " + s.uac_option_relaunch, kAnsiBrightCyan);
        fb.add_wrapped_row("  " + s.uac_option_back, kAnsiDim);
        fb.add_row("");
        fb.add_bottom();

        render_screen(theme, fb.take(), first_draw);
        first_draw = false;

        switch (read_raw_key()) {
            case RawKey::digit_1:
                return UacChoice::skip_admin;
            case RawKey::digit_2:
                return UacChoice::relaunch_admin;
            case RawKey::key_n:
            case RawKey::escape:
            case RawKey::key_q:
                return UacChoice::back;
            case RawKey::key_l:
                lang = (lang == Language::en) ? Language::vi : Language::en;
                break;
            default:
                break;
        }
    }
}

bool prompt_final_confirmation(const ConsoleSession& session,
                               Language& lang,
                               bool elevated,
                               const std::vector<CleanupItem>& items) {
    bool first_draw = true;
    for (;;) {
        const ConsoleTheme theme = detect_console_theme(session);
        const Strings& s = get_strings(lang);
        const SelectionTotals totals = compute_selected_totals(items);

        FrameBuilder fb(theme);
        add_app_header(fb, theme, s, elevated);
        fb.add_sep(s.confirm_title);
        fb.add_row("");
        fb.add_wrapped_row(s.confirm_prompt, kAnsiBrightYellow);
        fb.add_row("");
        fb.add_row(s.checklist_selected_summary +
                   theme.color(kAnsiBrightWhite, std::to_string(totals.selected_count) + " " + s.checklist_items_unit));
        fb.add_row(s.checklist_est_space +
                   theme.color(kAnsiBrightGreen, format_bytes(totals.total_bytes)));
        if (totals.cleanmgr_count > 0) {
            fb.add_wrapped_row("  + cleanmgr.exe", kAnsiCyan);
        }
        fb.add_row("");
        fb.add_sep();
        fb.add_wrapped_row(s.confirm_choices_hint, kAnsiBrightWhite);
        fb.add_bottom();

        render_screen(theme, fb.take(), first_draw);
        first_draw = false;

        switch (read_raw_key()) {
            case RawKey::key_y:
                return true;
            case RawKey::key_n:
            case RawKey::escape:
            case RawKey::key_q:
                return false;
            case RawKey::key_l:
                lang = (lang == Language::en) ? Language::vi : Language::en;
                break;
            default:
                break;
        }
    }
}

enum class ChecklistOutcome {
    proceed_clean,
    relaunch_uac,
    quit
};

ChecklistOutcome run_checklist_loop(const ConsoleSession& session,
                                    Language& lang,
                                    bool elevated,
                                    const std::vector<wchar_t>& selected_drives,
                                    const UserPaths& user_paths,
                                    std::vector<CleanupItem>& items,
                                    bool auto_confirm_uac) {
    if (auto_confirm_uac && elevated && compute_selected_totals(items).selected_count > 0) {
        if (prompt_final_confirmation(session, lang, elevated, items)) {
            return ChecklistOutcome::proceed_clean;
        }
    }

    std::size_t cursor = 0;
    std::size_t scroll_offset = 0;
    std::string notice;
    bool first_draw = true;

    for (;;) {
        const ConsoleTheme theme = detect_console_theme(session);
        const Strings& s = get_strings(lang);
        const std::size_t visible_rows = static_cast<std::size_t>(std::max(4, theme.rows - 15));

        if (cursor < scroll_offset) {
            scroll_offset = cursor;
        } else if (cursor >= scroll_offset + visible_rows) {
            scroll_offset = cursor - visible_rows + 1U;
        }
        const std::size_t end_row = std::min(items.size(), scroll_offset + visible_rows);

        const SelectionTotals totals = compute_selected_totals(items);

        FrameBuilder fb(theme);
        add_app_header(fb, theme, s, elevated);
        fb.add_sep(s.checklist_title);

        fb.add_row(theme.color(kAnsiBold, format_checklist_header(lang, theme.width)));

        if (scroll_offset > 0) {
            fb.add_row(theme.color(kAnsiDim, "  ... (" + std::to_string(scroll_offset) + " above)"));
        }

        for (std::size_t i = scroll_offset; i < end_row; ++i) {
            fb.add_row(format_checklist_row(items[i], lang, theme.width, i == cursor, theme.ansi));
        }

        if (end_row < items.size()) {
            fb.add_row(theme.color(kAnsiDim, "  ... (" + std::to_string(items.size() - end_row) + " below)"));
        }

        fb.add_sep();
        const std::string summary_line =
            s.checklist_selected_summary +
            theme.color(kAnsiBrightWhite, std::to_string(totals.selected_count) + " " + s.checklist_items_unit) +
            "   |   " + s.checklist_est_space +
            theme.color(kAnsiBrightGreen, format_bytes(totals.total_bytes));
        fb.add_row(summary_line);

        if (!notice.empty()) {
            fb.add_wrapped_row(s.warning_prefix + notice, kAnsiBrightYellow);
        }

        fb.add_wrapped_row(s.checklist_hint, kAnsiDim);
        fb.add_bottom();

        render_screen(theme, fb.take(), first_draw);
        first_draw = false;

        const RawKey key = read_raw_key();
        notice.clear();

        switch (key) {
            case RawKey::up:
            case RawKey::key_k:
                if (cursor > 0) {
                    --cursor;
                }
                break;
            case RawKey::down:
            case RawKey::key_j:
                if (cursor + 1 < items.size()) {
                    ++cursor;
                }
                break;
            case RawKey::page_up:
                cursor = (cursor > visible_rows) ? (cursor - visible_rows) : 0;
                break;
            case RawKey::page_down:
                if (!items.empty()) {
                    cursor = std::min(items.size() - 1U, cursor + visible_rows);
                }
                break;
            case RawKey::space:
                items[cursor].checked = !items[cursor].checked;
                break;
            case RawKey::key_a:
                select_all_safe_items(items);
                break;
            case RawKey::key_n:
                unselect_all_items(items);
                break;
            case RawKey::key_l:
                lang = (lang == Language::en) ? Language::vi : Language::en;
                break;
            case RawKey::key_d:
                show_detail_modal(session, lang, elevated, items[cursor]);
                first_draw = true;
                break;
            case RawKey::key_q:
            case RawKey::escape:
                return ChecklistOutcome::quit;
            case RawKey::enter: {
                if (compute_selected_totals(items).selected_count == 0) {
                    notice = s.no_items_selected_warning;
                    break;
                }

                if (has_checked_admin_items(items) && !elevated) {
                    const UacChoice choice = prompt_uac_screen(session, lang, elevated);
                    first_draw = true;
                    if (choice == UacChoice::back) {
                        break;
                    }
                    if (choice == UacChoice::skip_admin) {
                        strip_admin_items(items);
                        if (compute_selected_totals(items).selected_count == 0) {
                            notice = get_strings(lang).no_items_selected_warning;
                            break;
                        }
                    } else if (choice == UacChoice::relaunch_admin) {
                        CliOptions handoff;
                        handoff.has_lang = true;
                        handoff.lang = lang;
                        handoff.preselected_drives = selected_drives;
                        handoff.preselected_item_ids = collect_checked_item_ids(items);
                        handoff.auto_confirm_uac = true;
                        handoff.user_paths_override.local_appdata = user_paths.local_appdata;
                        handoff.user_paths_override.roaming_appdata = user_paths.roaming_appdata;
                        handoff.user_paths_override.temp_dir = user_paths.temp_dir;
                        handoff.user_paths_override.downloads_dir = user_paths.downloads_dir;

                        DWORD uac_err = 0;
                        if (relaunch_as_admin(handoff, uac_err)) {
                            return ChecklistOutcome::relaunch_uac;
                        }
                        const Strings& cur_s = get_strings(lang);
                        notice = (uac_err == ERROR_CANCELLED)
                                     ? cur_s.uac_cancelled_notice
                                     : (cur_s.uac_failed_notice + " (" + std::to_string(uac_err) + ")");
                        break;
                    }
                }

                if (prompt_final_confirmation(session, lang, elevated, items)) {
                    return ChecklistOutcome::proceed_clean;
                }
                first_draw = true;
                break;
            }
            default:
                break;
        }
    }
}

void render_cleaning_progress(const ConsoleSession& session,
                              Language lang,
                              bool elevated,
                              std::size_t index,
                              std::size_t total,
                              const CleanupItem& item,
                              bool first_draw) {
    const ConsoleTheme theme = detect_console_theme(session);
    const Strings& s = get_strings(lang);

    FrameBuilder fb(theme);
    add_app_header(fb, theme, s, elevated);
    fb.add_sep(s.cleaning_title);
    fb.add_row("");
    const std::string step = "[" + std::to_string(index + 1U) + "/" + std::to_string(total) + "] " +
                             s.cleaning_item_prefix + localized_item_title(item, lang);
    fb.add_wrapped_row(step, kAnsiBrightCyan);
    fb.add_row("");
    fb.add_bottom();
    render_screen(theme, fb.take(), first_draw);
}

void show_summary_screen(const ConsoleSession& session,
                         Language& lang,
                         bool elevated,
                         const CleanSummary& summary,
                         const std::vector<DriveDelta>& deltas,
                         bool show_cleanmgr_note) {
    bool first_draw = true;
    for (;;) {
        const ConsoleTheme theme = detect_console_theme(session);
        const Strings& s = get_strings(lang);

        FrameBuilder fb(theme);
        add_app_header(fb, theme, s, elevated);
        fb.add_sep(s.summary_title);
        fb.add_row(pad_or_truncate_utf8(s.summary_freed_label, 38) + " " +
                   theme.color(kAnsiBrightGreen, format_bytes(summary.bytes_freed)));
        fb.add_row(pad_or_truncate_utf8(s.summary_deleted_label, 38) + " " +
                   theme.color(kAnsiBrightWhite, std::to_string(summary.files_deleted)));
        fb.add_row(pad_or_truncate_utf8(s.summary_skipped_label, 38) + " " +
                   theme.color(summary.files_skipped > 0 ? kAnsiYellow : kAnsiDim,
                               std::to_string(summary.files_skipped)));

        if (show_cleanmgr_note) {
            fb.add_wrapped_row(s.cleanmgr_launched_note, kAnsiCyan);
        }

        if (!deltas.empty()) {
            fb.add_sep(s.summary_before_after_title);
            const std::string hdr =
                pad_or_truncate_utf8(s.col_drive, 6) + " " +
                pad_or_truncate_utf8(s.summary_before_label, 14, true) + " " +
                pad_or_truncate_utf8(s.summary_after_label, 14, true) + " " +
                pad_or_truncate_utf8(s.summary_reclaimed_label, 16, true);
            fb.add_row(theme.color(kAnsiBold, hdr));

            for (const DriveDelta& delta : deltas) {
                const char* delta_color = (delta.reclaimed_bytes > 0) ? kAnsiBrightGreen : kAnsiDim;
                const std::string drv = std::string(1, static_cast<char>(delta.letter)) + ":";
                const std::string row =
                    pad_or_truncate_utf8(drv, 6) + " " +
                    pad_or_truncate_utf8(format_bytes(delta.before_free), 14, true) + " " +
                    pad_or_truncate_utf8(format_bytes(delta.after_free), 14, true) + " " +
                    theme.color(delta_color, pad_or_truncate_utf8(format_signed_bytes(delta.reclaimed_bytes), 16, true));
                fb.add_row(row);
            }
        }

        if (!summary.warnings.empty()) {
            fb.add_sep(s.summary_warnings_title);
            const std::size_t max_warnings = std::min<std::size_t>(summary.warnings.size(), 6U);
            for (std::size_t i = 0; i < max_warnings; ++i) {
                fb.add_wrapped_row("  - " + summary.warnings[i], kAnsiYellow);
            }
            if (summary.warnings.size() > max_warnings) {
                fb.add_row(theme.color(kAnsiDim,
                                       "  ... (+" + std::to_string(summary.warnings.size() - max_warnings) + ")"));
            }
        }

        fb.add_sep();
        fb.add_wrapped_row(s.press_enter_exit, kAnsiDim);
        fb.add_bottom();

        render_screen(theme, fb.take(), first_draw);
        first_draw = false;

        switch (read_raw_key()) {
            case RawKey::enter:
            case RawKey::key_q:
            case RawKey::escape:
                return;
            case RawKey::key_l:
                lang = (lang == Language::en) ? Language::vi : Language::en;
                break;
            default:
                break;
        }
    }
}

bool wait_empty_scan_prompt(const ConsoleSession& session, Language& lang, bool elevated, bool exit_on_enter) {
    bool first_draw = true;
    for (;;) {
        const ConsoleTheme theme = detect_console_theme(session);
        const Strings& s = get_strings(lang);
        FrameBuilder fb(theme);
        add_app_header(fb, theme, s, elevated);
        fb.add_sep(s.scanning_title);
        fb.add_row("");
        fb.add_wrapped_row(s.scan_complete_empty, kAnsiGreen);
        fb.add_row("");
        fb.add_sep();
        fb.add_wrapped_row(exit_on_enter ? s.press_enter_exit : s.press_enter_continue, kAnsiDim);
        fb.add_bottom();
        render_screen(theme, fb.take(), first_draw);
        first_draw = false;

        switch (read_raw_key()) {
            case RawKey::enter:
                return true;
            case RawKey::key_q:
            case RawKey::escape:
                return false;
            case RawKey::key_l:
                lang = (lang == Language::en) ? Language::vi : Language::en;
                break;
            default:
                break;
        }
    }
}

RawKey translate_unicode_char(wchar_t ch) noexcept {
    switch (ch) {
        case L' ':
            return RawKey::space;
        case L'\r':
        case L'\n':
            return RawKey::enter;
        case 27:
        case 3:
            return RawKey::escape;
        case L'a':
        case L'A':
            return RawKey::key_a;
        case L'd':
        case L'D':
            return RawKey::key_d;
        case L'j':
        case L'J':
            return RawKey::key_j;
        case L'k':
        case L'K':
            return RawKey::key_k;
        case L'l':
        case L'L':
            return RawKey::key_l;
        case L'n':
        case L'N':
            return RawKey::key_n;
        case L'q':
        case L'Q':
            return RawKey::key_q;
        case L'y':
        case L'Y':
            return RawKey::key_y;
        case L'1':
            return RawKey::digit_1;
        case L'2':
            return RawKey::digit_2;
        default:
            return RawKey::none;
    }
}

}  // namespace

int clamp_console_width(int raw_columns) noexcept {
    return std::clamp(raw_columns, kMinConsoleWidth, kMaxConsoleWidth);
}

int clamp_console_rows(int raw_rows) noexcept {
    return std::clamp(raw_rows, kMinConsoleRows, kMaxConsoleRows);
}

std::size_t utf8_display_width(std::string_view text) noexcept {
    std::size_t width = 0;
    std::size_t pos = 0;
    while (pos < text.size()) {
        if (skip_ansi_csi(text, pos)) {
            continue;
        }
        uint32_t cp = 0;
        std::size_t bytes = 0;
        decode_utf8_step(text, pos, cp, bytes);
        width += codepoint_width(cp);
    }
    return width;
}

std::string truncate_utf8_no_pad(std::string_view text, std::size_t max_width) {
    if (max_width == 0) {
        return {};
    }
    if (utf8_display_width(text) <= max_width) {
        return std::string(text);
    }
    if (max_width <= 3U) {
        return std::string(max_width, '.');
    }

    const std::size_t target = max_width - 3U;
    std::string out;
    std::size_t acc = 0;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t start = pos;
        uint32_t cp = 0;
        std::size_t bytes = 0;
        decode_utf8_step(text, pos, cp, bytes);
        const std::size_t cw = codepoint_width(cp);
        if (acc + cw > target) {
            break;
        }
        out.append(text.substr(start, bytes));
        acc += cw;
    }
    out.append("...");
    return out;
}

std::string pad_or_truncate_utf8(std::string_view text, std::size_t width, bool right_align) {
    if (width == 0) {
        return {};
    }
    const std::size_t vis = utf8_display_width(text);
    if (vis <= width) {
        const std::size_t pad = width - vis;
        if (right_align) {
            return std::string(pad, ' ') + std::string(text);
        }
        return std::string(text) + std::string(pad, ' ');
    }

    std::string out = truncate_utf8_no_pad(text, width);
    const std::size_t final_vis = utf8_display_width(out);
    if (final_vis < width) {
        out.append(width - final_vis, ' ');
    }
    return out;
}

std::string format_titled_border_line(std::string_view title, int console_width, bool unicode) {
    const std::string left = unicode ? "\xE2\x95\xAD" : "+";
    const std::string right = unicode ? "\xE2\x95\xAE" : "+";
    const std::string h_unit = unicode ? "\xE2\x94\x80" : "-";
    const TitledBorderParts parts = build_titled_border_parts(h_unit, title, console_width);
    return left + parts.left_dashes + parts.label + parts.right_dashes + right;
}

ChecklistColumnWidths compute_checklist_columns(int console_width) noexcept {
    const std::size_t inner = static_cast<std::size_t>(clamp_console_width(console_width)) - 4U;
    ChecklistColumnWidths cols;
    cols.inner_width = inner;
    cols.prefix_width = 6U;
    cols.drive_width = 5U;
    cols.safety_width = 11U;
    cols.size_width = 10U;
    constexpr std::size_t kInterColSpaces = 3U;
    const std::size_t fixed =
        cols.prefix_width + kInterColSpaces + cols.drive_width + cols.safety_width + cols.size_width;
    cols.category_width = (inner > fixed + 12U) ? (inner - fixed) : 12U;
    return cols;
}

std::string format_checklist_header(Language lang, int console_width) {
    const Strings& s = get_strings(lang);
    const ChecklistColumnWidths cols = compute_checklist_columns(console_width);
    return std::string(cols.prefix_width, ' ') +
           pad_or_truncate_utf8(s.col_category, cols.category_width) + " " +
           pad_or_truncate_utf8(s.col_drive, cols.drive_width) + " " +
           pad_or_truncate_utf8(s.col_safety, cols.safety_width) + " " +
           pad_or_truncate_utf8(s.col_size, cols.size_width, true);
}

std::string format_checklist_row(const CleanupItem& item,
                                 Language lang,
                                 int console_width,
                                 bool active,
                                 bool ansi) {
    const Strings& s = get_strings(lang);
    const ChecklistColumnWidths cols = compute_checklist_columns(console_width);
    const std::string ptr = active ? colorize_if(ansi, kAnsiBrightCyan, "> ") : "  ";
    const std::string chk =
        item.checked ? colorize_if(ansi, kAnsiBrightGreen, "[x]") : colorize_if(ansi, kAnsiDim, "[ ]");

    const std::size_t admin_w = item.requires_admin ? (utf8_display_width(s.tag_admin) + 1U) : 0U;
    const bool show_admin = item.requires_admin && (cols.category_width > admin_w + 4U);
    const std::size_t title_w = show_admin ? (cols.category_width - admin_w) : cols.category_width;
    const std::string raw_title = pad_or_truncate_utf8(localized_item_title(item, lang), title_w);
    std::string cat_cell = active ? colorize_if(ansi, kAnsiBrightWhite, raw_title) : raw_title;
    if (show_admin) {
        cat_cell += " " + colorize_if(ansi, kAnsiMagenta, s.tag_admin);
    }

    std::string drive_text = "-";
    if (item.drive_letter == L'*') {
        drive_text = (lang == Language::vi) ? "M\xE1\xBB\x8Di \xE1\xBB\x95" : "All";
    } else if (item.drive_letter != L'\0') {
        drive_text = std::string(1, static_cast<char>(item.drive_letter)) + ":";
    }
    const std::string drv_cell = pad_or_truncate_utf8(drive_text, cols.drive_width);
    const std::string tag_cell = colored_safety_tag(ansi, s, item.tier);
    const std::string size_cell = pad_or_truncate_utf8(format_bytes(item.size_bytes), cols.size_width, true);

    return ptr + chk + " " + cat_cell + " " + drv_cell + " " + tag_cell + " " + size_cell;
}

UsageLevel classify_usage_ratio(double used_ratio) noexcept {
    if (!std::isfinite(used_ratio)) {
        return UsageLevel::low;
    }
    const double clamped = std::clamp(used_ratio, 0.0, 1.0);
    if (clamped > 0.90) {
        return UsageLevel::critical;
    }
    if (clamped >= 0.75) {
        return UsageLevel::medium;
    }
    return UsageLevel::low;
}

std::string build_usage_bar(double used_ratio, int bar_width, bool unicode) {
    if (bar_width <= 0) {
        return {};
    }
    const double safe_ratio = std::isfinite(used_ratio) ? std::clamp(used_ratio, 0.0, 1.0) : 0.0;
    const int filled = std::clamp(static_cast<int>(std::llround(safe_ratio * static_cast<double>(bar_width))),
                                  0, bar_width);
    const int empty = bar_width - filled;
    const std::string full_ch = unicode ? "\xE2\x96\x88" : "#";
    const std::string empty_ch = unicode ? "\xE2\x96\x91" : ".";
    return repeat_str(full_ch, static_cast<std::size_t>(filled)) +
           repeat_str(empty_ch, static_cast<std::size_t>(empty));
}

std::vector<bool> build_initial_drive_selection(const std::vector<DriveInfo>& drives,
                                                const std::vector<wchar_t>& preselected_drives) {
    std::vector<bool> selected(drives.size(), false);
    if (drives.empty()) {
        return selected;
    }

    if (!preselected_drives.empty()) {
        bool any_matched = false;
        for (std::size_t i = 0; i < drives.size(); ++i) {
            const wchar_t drive_letter = to_upper_ascii(drives[i].letter);
            for (wchar_t pre : preselected_drives) {
                if (drive_letter != L'\0' && drive_letter == to_upper_ascii(pre)) {
                    selected[i] = true;
                    any_matched = true;
                    break;
                }
            }
        }
        if (any_matched) {
            return selected;
        }
    }

    for (std::size_t i = 0; i < drives.size(); ++i) {
        if (to_upper_ascii(drives[i].letter) == L'C') {
            selected[i] = true;
            return selected;
        }
    }
    for (std::size_t i = 0; i < drives.size(); ++i) {
        if (!drives[i].removable) {
            selected[i] = true;
            return selected;
        }
    }
    selected[0] = true;
    return selected;
}

std::vector<wchar_t> collect_selected_drive_letters(const std::vector<DriveInfo>& drives,
                                                    const std::vector<bool>& selected) {
    std::vector<wchar_t> letters;
    const std::size_t count = std::min(drives.size(), selected.size());
    for (std::size_t i = 0; i < count; ++i) {
        if (selected[i]) {
            const wchar_t upper = to_upper_ascii(drives[i].letter);
            if (upper != L'\0') {
                letters.push_back(upper);
            }
        }
    }
    return letters;
}

void apply_preselected_ids(std::vector<CleanupItem>& items, const std::vector<std::string>& preselected_ids) {
    if (preselected_ids.empty()) {
        return;
    }
    std::unordered_set<std::string> id_set(preselected_ids.begin(), preselected_ids.end());
    for (CleanupItem& item : items) {
        item.checked = (id_set.find(item.id) != id_set.end());
    }
}

void select_all_safe_items(std::vector<CleanupItem>& items) noexcept {
    for (CleanupItem& item : items) {
        if (item.tier == SafetyTier::safe) {
            item.checked = true;
        }
    }
}

void unselect_all_items(std::vector<CleanupItem>& items) noexcept {
    for (CleanupItem& item : items) {
        item.checked = false;
    }
}

bool has_checked_admin_items(const std::vector<CleanupItem>& items) noexcept {
    return std::any_of(items.begin(), items.end(), [](const CleanupItem& item) {
        return item.checked && item.requires_admin;
    });
}

std::size_t strip_admin_items(std::vector<CleanupItem>& items) noexcept {
    std::size_t stripped = 0;
    for (CleanupItem& item : items) {
        if (item.checked && item.requires_admin) {
            item.checked = false;
            ++stripped;
        }
    }
    return stripped;
}

std::vector<std::string> collect_checked_item_ids(const std::vector<CleanupItem>& items) {
    std::vector<std::string> ids;
    for (const CleanupItem& item : items) {
        if (item.checked && !item.id.empty()) {
            ids.push_back(item.id);
        }
    }
    return ids;
}

SelectionTotals compute_selected_totals(const std::vector<CleanupItem>& items) noexcept {
    SelectionTotals totals;
    for (const CleanupItem& item : items) {
        if (!item.checked) {
            continue;
        }
        ++totals.selected_count;
        totals.total_bytes += item.size_bytes;
        if (item.requires_admin) {
            ++totals.admin_count;
        }
        if (item.method == CleanMethod::open_cleanmgr) {
            ++totals.cleanmgr_count;
        }
    }
    return totals;
}

std::size_t compute_detail_path_limit(int console_rows) noexcept {
    const int clamped = clamp_console_rows(console_rows);
    return (clamped > 17) ? static_cast<std::size_t>(clamped - 17) : 1U;
}

std::string format_detail_file_count(const CleanupItem& item) {
    if (item.method == CleanMethod::empty_recycle_bin && item.file_count == 0) {
        return "-";
    }
    return std::to_string(item.file_count);
}

std::vector<std::string> format_detail_paths(const CleanupItem& item, std::size_t max_items, Language lang) {
    const Strings& s = get_strings(lang);
    if (item.target_paths.empty()) {
        if (item.method == CleanMethod::empty_recycle_bin) {
            if (item.drive_letter == L'*') {
                return {(lang == Language::vi) ? "$RECYCLE.BIN (T\xE1\xBA\xA5t c\xE1\xBA\xA3 \xE1\xBB\x95 \xC4\x91\xC4\xA9" "a)"
                                               : "$RECYCLE.BIN (All drives)"};
            }
            const wchar_t upper = to_upper_ascii(item.drive_letter);
            if (upper != L'\0') {
                return {std::string(1, static_cast<char>(upper)) + ":\\$RECYCLE.BIN"};
            }
        }
        return {s.details_no_paths};
    }

    std::vector<std::string> lines;
    const std::size_t shown = std::min(max_items, item.target_paths.size());
    lines.reserve(shown + 1U);
    for (std::size_t i = 0; i < shown; ++i) {
        lines.push_back(wide_to_utf8(item.target_paths[i]));
    }
    if (item.target_paths.size() > shown) {
        lines.push_back(format_more_paths_line(item.target_paths.size() - shown, lang));
    }
    return lines;
}

RawKey translate_console_key_event(std::uint16_t virtual_key, wchar_t unicode_char) noexcept {
    switch (virtual_key) {
        case VK_UP:
            return RawKey::up;
        case VK_DOWN:
            return RawKey::down;
        case VK_PRIOR:
            return RawKey::page_up;
        case VK_NEXT:
            return RawKey::page_down;
        case VK_ESCAPE:
            return RawKey::escape;
        case VK_RETURN:
            return RawKey::enter;
        case VK_SPACE:
            return RawKey::space;
        default:
            break;
    }
    return translate_unicode_char(unicode_char);
}

RawKey translate_wch_pair(std::wint_t first, std::wint_t second) noexcept {
    if (first == static_cast<std::wint_t>(WEOF)) {
        return RawKey::none;
    }
    if (first == 0 || first == 0xE0) {
        switch (second) {
            case 72:
                return RawKey::up;
            case 80:
                return RawKey::down;
            case 73:
                return RawKey::page_up;
            case 81:
                return RawKey::page_down;
            default:
                return RawKey::none;
        }
    }

    return translate_unicode_char(static_cast<wchar_t>(first));
}

AppCommand detect_app_command(const std::vector<std::wstring>& args) noexcept {
    bool saw_version = false;
    for (const std::wstring& arg : args) {
        if (equals_ascii_ci(arg, L"--help") || equals_ascii_ci(arg, L"-h") || arg == L"/?") {
            return AppCommand::show_help;
        }
        if (equals_ascii_ci(arg, L"--version") || equals_ascii_ci(arg, L"-V")) {
            saw_version = true;
        }
    }
    return saw_version ? AppCommand::show_version : AppCommand::run_tui;
}

std::string format_help_text(Language lang) {
    if (lang == Language::vi) {
        return "DiskSweep " + std::string(kAppVersion) + " - Trinh don dep o dia Windows (EN/VI)\n\n"
               "Cach dung:\n"
               "  DiskSweep.exe [tuy chon]\n\n"
               "Tuy chon:\n"
               "  -h, --help                 Hien thi huong dan nay va thoat\n"
               "  -V, --version              Hien thi phien ban va thoat\n"
               "  --lang=en|vi               Chon ngon ngu mac dinh khi khoi dong\n"
               "  --drives=C,D               Quet truoc cac o dia chi dinh\n";
    }
    return "DiskSweep " + std::string(kAppVersion) + " - Interactive Windows Terminal Disk Cleaner (EN/VI)\n\n"
           "Usage:\n"
           "  DiskSweep.exe [options]\n\n"
           "Options:\n"
           "  -h, --help                 Show this help message and exit\n"
           "  -V, --version              Show version information and exit\n"
           "  --lang=en|vi               Start with English or Vietnamese UI\n"
           "  --drives=C,D               Preselect drives to scan immediately\n";
}

std::string format_version_text() {
    return std::string("DiskSweep ") + kAppVersion;
}

int run_tui(const CliOptions& opts) {
    ConsoleSession session;
    if (!session.is_interactive_console()) {
        std::cerr << "DiskSweep requires an interactive Windows Console or Windows Terminal.\n"
                  << "Run `DiskSweep.exe --help` for command-line options.\n";
        return 1;
    }

    const ConsoleCursorGuard cursor_guard;
    const bool elevated = is_process_elevated();
    Language lang = opts.has_lang ? opts.lang : detect_default_language();
    const UserPaths user_paths = resolve_user_paths(opts.user_paths_override);

    if (!opts.has_lang) {
        bool quit = false;
        lang = prompt_language_screen(session, lang, quit);
        if (quit) {
            return 0;
        }
    }

    const std::vector<DriveInfo> before_drives = enumerate_drives();
    if (before_drives.empty()) {
        bool first_draw = true;
        for (;;) {
            const ConsoleTheme theme = detect_console_theme(session);
            const Strings& s = get_strings(lang);
            FrameBuilder fb(theme);
            add_app_header(fb, theme, s, elevated);
            fb.add_sep(s.drives_overview_title);
            fb.add_wrapped_row(s.no_drives_found, kAnsiYellow);
            fb.add_sep();
            fb.add_wrapped_row(s.press_enter_exit, kAnsiDim);
            fb.add_bottom();
            render_screen(theme, fb.take(), first_draw);
            first_draw = false;
            const RawKey key = read_raw_key();
            if (key == RawKey::enter || key == RawKey::key_q || key == RawKey::escape) {
                return 0;
            }
            if (key == RawKey::key_l) {
                lang = (lang == Language::en) ? Language::vi : Language::en;
            }
        }
    }

    std::vector<bool> drive_selected = build_initial_drive_selection(before_drives, opts.preselected_drives);
    bool any_cli_drive_matched = false;
    if (!opts.preselected_drives.empty()) {
        for (const DriveInfo& d : before_drives) {
            const wchar_t upper = to_upper_ascii(d.letter);
            for (wchar_t pre : opts.preselected_drives) {
                if (upper != L'\0' && upper == to_upper_ascii(pre)) {
                    any_cli_drive_matched = true;
                    break;
                }
            }
            if (any_cli_drive_matched) {
                break;
            }
        }
    }
    const bool skip_drive_picker = any_cli_drive_matched;

    std::vector<wchar_t> selected_letters;
    std::vector<CleanupItem> items;

    for (;;) {
        if (!skip_drive_picker) {
            if (!prompt_drive_selection_screen(session, lang, elevated, before_drives, drive_selected)) {
                return 0;
            }
        }
        selected_letters = collect_selected_drive_letters(before_drives, drive_selected);

        ScanConfig scan_cfg;
        scan_cfg.selected_drives = selected_letters;
        scan_cfg.user_paths = user_paths;
        scan_cfg.running_as_admin = elevated;
        scan_cfg.always_include_recycle_bin = true;
        scan_cfg.include_global_recycle_bin = true;

        bool first_scan_draw = true;
        items = scan_cleanup_targets(scan_cfg, [&](const std::string& target) {
            render_scanning_progress(session, lang, elevated, target, first_scan_draw);
            first_scan_draw = false;
        });

        apply_preselected_ids(items, opts.preselected_item_ids);

        if (items.empty()) {
            const bool retry = wait_empty_scan_prompt(session, lang, elevated, skip_drive_picker);
            if (!retry || skip_drive_picker) {
                return 0;
            }
            continue;
        }
        break;
    }

    const ChecklistOutcome outcome = run_checklist_loop(
        session, lang, elevated, selected_letters, user_paths, items, opts.auto_confirm_uac);
    if (outcome != ChecklistOutcome::proceed_clean) {
        return 0;
    }

    const SelectionTotals chosen = compute_selected_totals(items);
    const bool had_cleanmgr = (chosen.cleanmgr_count > 0);

    bool first_clean_draw = true;
    const CleanSummary summary = clean_selected_items(
        items, CleanHooks{}, [&](std::size_t index, std::size_t total, const CleanupItem& item) {
            render_cleaning_progress(session, lang, elevated, index, total, item, first_clean_draw);
            first_clean_draw = false;
        });

    bool cleanmgr_failed = false;
    for (const std::string& warn : summary.warnings) {
        if (warn.find("cleanmgr.exe") != std::string::npos) {
            cleanmgr_failed = true;
            break;
        }
    }

    const std::vector<DriveInfo> after_drives = enumerate_drives();
    const std::vector<DriveDelta> deltas = compute_drive_deltas(before_drives, after_drives);

    show_summary_screen(session, lang, elevated, summary, deltas, had_cleanmgr && !cleanmgr_failed);
    return 0;
}
