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

struct ChecklistColumnWidths {
    std::size_t inner_width = 0;
    std::size_t prefix_width = 6;
    std::size_t category_width = 0;
    std::size_t drive_width = 5;
    std::size_t safety_width = 11;
    std::size_t size_width = 10;
};

int clamp_console_width(int raw_columns) noexcept;
int clamp_console_rows(int raw_rows) noexcept;

std::size_t utf8_display_width(std::string_view text) noexcept;
std::string truncate_utf8_no_pad(std::string_view text, std::size_t max_width);
std::string pad_or_truncate_utf8(std::string_view text, std::size_t width, bool right_align = false);
std::string format_titled_border_line(std::string_view title, int console_width, bool unicode);

ChecklistColumnWidths compute_checklist_columns(int console_width) noexcept;
std::string format_checklist_header(Language lang, int console_width);
std::string format_checklist_row(const CleanupItem& item,
                                 Language lang,
                                 int console_width,
                                 bool active,
                                 bool ansi);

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

std::size_t compute_detail_path_limit(int console_rows) noexcept;
std::string format_detail_file_count(const CleanupItem& item);
std::vector<std::string> format_detail_paths(const CleanupItem& item, std::size_t max_items, Language lang);

RawKey translate_console_key_event(std::uint16_t virtual_key, wchar_t unicode_char) noexcept;
RawKey translate_wch_pair(std::wint_t first, std::wint_t second = 0) noexcept;
AppCommand detect_app_command(const std::vector<std::wstring>& args) noexcept;
std::string format_help_text(Language lang);
std::string format_version_text();

int run_tui(const CliOptions& opts);
