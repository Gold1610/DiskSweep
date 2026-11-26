#pragma once

#include "types.hpp"

#include <cstddef>
#include <cstdint>
#include <cwchar>
#include <string>
#include <string_view>
#include <vector>

enum class AppCommand {
    run_tui,
    show_help,
    show_version
};

enum class UsageLevel {
    low,
    medium,
    critical
};

enum class RawKey {
    none,
    up,
    down,
    page_up,
    page_down,
    space,
    enter,
    escape,
    key_a,
    key_d,
    key_j,
    key_k,
    key_l,
    key_n,
    key_q,
    key_y,
    digit_1,
    digit_2
};

struct SelectionTotals {
    std::size_t selected_count = 0;
    uint64_t total_bytes = 0;
    std::size_t admin_count = 0;
    std::size_t cleanmgr_count = 0;
};

int clamp_console_width(int raw_columns) noexcept;
int clamp_console_rows(int raw_rows) noexcept;

std::size_t utf8_display_width(std::string_view text) noexcept;
std::string pad_or_truncate_utf8(std::string_view text, std::size_t width, bool right_align = false);

UsageLevel classify_usage_ratio(double used_ratio) noexcept;
std::string build_usage_bar(double used_ratio, int bar_width, bool unicode);

std::vector<bool> build_initial_drive_selection(const std::vector<DriveInfo>& drives,
                                                const std::vector<wchar_t>& preselected_drives);
std::vector<wchar_t> collect_selected_drive_letters(const std::vector<DriveInfo>& drives,
                                                    const std::vector<bool>& selected);

void apply_preselected_ids(std::vector<CleanupItem>& items, const std::vector<std::string>& preselected_ids);
void select_all_safe_items(std::vector<CleanupItem>& items) noexcept;
void unselect_all_items(std::vector<CleanupItem>& items) noexcept;
bool has_checked_admin_items(const std::vector<CleanupItem>& items) noexcept;
std::size_t strip_admin_items(std::vector<CleanupItem>& items) noexcept;
std::vector<std::string> collect_checked_item_ids(const std::vector<CleanupItem>& items);
SelectionTotals compute_selected_totals(const std::vector<CleanupItem>& items) noexcept;

std::vector<std::string> format_detail_paths(const CleanupItem& item, std::size_t max_items, Language lang);

RawKey translate_wch_pair(std::wint_t first, std::wint_t second = 0) noexcept;
AppCommand detect_app_command(const std::vector<std::wstring>& args) noexcept;
std::string format_help_text(Language lang);
std::string format_version_text();

int run_tui(const CliOptions& opts);
