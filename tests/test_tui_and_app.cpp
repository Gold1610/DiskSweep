#include "test_framework.hpp"
#include "tui.hpp"
#include "types.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cwchar>
#include <limits>
#include <string>
#include <vector>

namespace {

CleanupItem make_item(const std::string& id,
                      SafetyTier tier,
                      bool checked,
                      uint64_t size_bytes,
                      bool requires_admin = false,
                      CleanMethod method = CleanMethod::delete_contents) {
    CleanupItem item;
    item.id = id;
    item.drive_letter = L'C';
    item.title_en = id;
    item.title_vi = id;
    item.tier = tier;
    item.method = method;
    item.requires_admin = requires_admin;
    item.checked = checked;
    item.size_bytes = size_bytes;
    return item;
}

}  // namespace

TEST(TuiLayout, ClampsConsoleWidthAndRowsSafely) {
    EXPECT_EQ(clamp_console_width(40), 72);
    EXPECT_EQ(clamp_console_width(72), 72);
    EXPECT_EQ(clamp_console_width(86), 86);
    EXPECT_EQ(clamp_console_width(100), 100);
    EXPECT_EQ(clamp_console_width(160), 100);
    EXPECT_EQ(clamp_console_width(-5), 72);

    EXPECT_EQ(clamp_console_rows(10), 18);
    EXPECT_EQ(clamp_console_rows(25), 25);
    EXPECT_EQ(clamp_console_rows(60), 40);
}

TEST(TuiLayout, MeasuresUtf8AndAnsiDisplayWidthAndTruncatesOnCodepoints) {
    EXPECT_EQ(utf8_display_width("DiskSweep"), 9U);
    EXPECT_EQ(utf8_display_width("Ti\xE1\xBA\xBFng Vi\xE1\xBB\x87t"), 10U);
    EXPECT_EQ(utf8_display_width("\x1b[32m[An to\xC3\xA0n]\x1b[0m"), 9U);

    const std::string padded = pad_or_truncate_utf8("Ti\xE1\xBA\xBFng", 8, false);
    EXPECT_EQ(utf8_display_width(padded), 8U);
    EXPECT_EQ(padded, std::string("Ti\xE1\xBA\xBFng   "));

    const std::string right_padded = pad_or_truncate_utf8("1.5 GB", 9, true);
    EXPECT_EQ(utf8_display_width(right_padded), 9U);
    EXPECT_EQ(right_padded, std::string("   1.5 GB"));

    const std::string truncated = pad_or_truncate_utf8("B\xE1\xBB\x99 nh\xE1\xBB\x9B \xC4\x91\xE1\xBB\x87m tr\xC3\xACnh duy\xE1\xBB\x87t", 10, false);
    EXPECT_EQ(utf8_display_width(truncated), 10U);
    EXPECT_TRUE(truncated.ends_with("..."));
}

TEST(TuiUsageBar, BuildsUnicodeAndAsciiBarsAndClassifiesThresholds) {
    EXPECT_EQ(classify_usage_ratio(0.0), UsageLevel::low);
    EXPECT_EQ(classify_usage_ratio(0.749), UsageLevel::low);
    EXPECT_EQ(classify_usage_ratio(0.75), UsageLevel::medium);
    EXPECT_EQ(classify_usage_ratio(0.90), UsageLevel::medium);
    EXPECT_EQ(classify_usage_ratio(0.901), UsageLevel::critical);
    EXPECT_EQ(classify_usage_ratio(1.5), UsageLevel::critical);

    EXPECT_EQ(build_usage_bar(0.5, 10, false), std::string("#####....."));
    EXPECT_EQ(build_usage_bar(-0.5, 6, false), std::string("......"));
    EXPECT_EQ(build_usage_bar(1.5, 6, false), std::string("######"));
    EXPECT_EQ(build_usage_bar(std::numeric_limits<double>::quiet_NaN(), 4, false), std::string("...."));

    const std::string uni_bar = build_usage_bar(0.5, 4, true);
    EXPECT_EQ(utf8_display_width(uni_bar), 4U);
    EXPECT_EQ(uni_bar, std::string("\xE2\x96\x88\xE2\x96\x88\xE2\x96\x91\xE2\x96\x91"));
}

TEST(TuiState, BuildsInitialDriveSelectionAndCollectsLetters) {
    DriveInfo c_drive;
    c_drive.letter = L'C';
    c_drive.root = L"C:\\";
    DriveInfo d_drive;
    d_drive.letter = L'D';
    d_drive.root = L"D:\\";
    DriveInfo e_usb;
    e_usb.letter = L'E';
    e_usb.root = L"E:\\";
    e_usb.removable = true;

    const std::vector<DriveInfo> drives = {c_drive, d_drive, e_usb};
    const std::vector<bool> default_sel = build_initial_drive_selection(drives, {});
    ASSERT_EQ(default_sel.size(), 3U);
    EXPECT_TRUE(default_sel[0]);
    EXPECT_FALSE(default_sel[1]);
    EXPECT_FALSE(default_sel[2]);

    const std::vector<bool> cli_sel = build_initial_drive_selection(drives, {L'd', L'E'});
    ASSERT_EQ(cli_sel.size(), 3U);
    EXPECT_FALSE(cli_sel[0]);
    EXPECT_TRUE(cli_sel[1]);
    EXPECT_TRUE(cli_sel[2]);

    const std::vector<wchar_t> letters = collect_selected_drive_letters(drives, cli_sel);
    ASSERT_EQ(letters.size(), 2U);
    EXPECT_EQ(letters[0], L'D');
    EXPECT_EQ(letters[1], L'E');

    // No C: drive: picks first non-removable drive.
    const std::vector<DriveInfo> no_c = {e_usb, d_drive};
    const std::vector<bool> no_c_sel = build_initial_drive_selection(no_c, {});
    ASSERT_EQ(no_c_sel.size(), 2U);
    EXPECT_FALSE(no_c_sel[0]);
    EXPECT_TRUE(no_c_sel[1]);

    // Unmatched preselected drive falls back cleanly to C: (or first fixed drive).
    const std::vector<bool> unmatched_sel = build_initial_drive_selection(drives, {L'Z'});
    ASSERT_EQ(unmatched_sel.size(), 3U);
    EXPECT_TRUE(unmatched_sel[0]);
    EXPECT_FALSE(unmatched_sel[1]);
    EXPECT_FALSE(unmatched_sel[2]);
}

TEST(TuiState, AppliesPreselectedIdsAndManagesSafeAdminTotals) {
    std::vector<CleanupItem> items = {
        make_item("user_temp_C", SafetyTier::safe, true, 1000, false),
        make_item("win_sys_temp_C", SafetyTier::safe, true, 2500, true),
        make_item("downloads_C", SafetyTier::review, false, 4000, false),
        make_item("windows_old_C", SafetyTier::info_only, false, 9000, false, CleanMethod::open_cleanmgr),
    };

    // Empty preselected_ids preserves existing checked state.
    apply_preselected_ids(items, {});
    EXPECT_TRUE(items[0].checked);
    EXPECT_TRUE(items[1].checked);
    EXPECT_FALSE(items[2].checked);
    EXPECT_FALSE(items[3].checked);

    // Explicit preselected_ids overwrites checked flags to match IDs exactly.
    apply_preselected_ids(items, {"win_sys_temp_C", "downloads_C"});
    EXPECT_FALSE(items[0].checked);
    EXPECT_TRUE(items[1].checked);
    EXPECT_TRUE(items[2].checked);
    EXPECT_FALSE(items[3].checked);

    EXPECT_TRUE(has_checked_admin_items(items));
    const SelectionTotals before_strip = compute_selected_totals(items);
    EXPECT_EQ(before_strip.selected_count, 2U);
    EXPECT_EQ(before_strip.total_bytes, 6500ULL);
    EXPECT_EQ(before_strip.admin_count, 1U);
    EXPECT_EQ(before_strip.cleanmgr_count, 0U);

    const std::vector<std::string> ids = collect_checked_item_ids(items);
    ASSERT_EQ(ids.size(), 2U);
    EXPECT_EQ(ids[0], std::string("win_sys_temp_C"));
    EXPECT_EQ(ids[1], std::string("downloads_C"));

    const std::size_t stripped = strip_admin_items(items);
    EXPECT_EQ(stripped, 1U);
    EXPECT_FALSE(has_checked_admin_items(items));
    EXPECT_FALSE(items[1].checked);
    EXPECT_TRUE(items[2].checked);

    // Select all safe checks SafetyTier::safe only, never checking info_only.
    unselect_all_items(items);
    EXPECT_EQ(compute_selected_totals(items).selected_count, 0U);
    select_all_safe_items(items);
    EXPECT_TRUE(items[0].checked);
    EXPECT_TRUE(items[1].checked);
    EXPECT_FALSE(items[2].checked);
    EXPECT_FALSE(items[3].checked);
}

TEST(TuiDetails, FormatsCappedPathsAndRecycleBinFallback) {
    CleanupItem rb = make_item("recycle_bin_D", SafetyTier::safe, true, 512, false, CleanMethod::empty_recycle_bin);
    rb.drive_letter = L'D';
    const std::vector<std::string> rb_paths = format_detail_paths(rb, 12, Language::en);
    ASSERT_EQ(rb_paths.size(), 1U);
    EXPECT_EQ(rb_paths[0], std::string("D:\\$RECYCLE.BIN"));

    CleanupItem logs = make_item("win_sys_temp_C", SafetyTier::safe, true, 4096, true);
    for (int i = 0; i < 15; ++i) {
        logs.target_paths.push_back(L"C:\\Windows\\Logs\\log_" + std::to_wstring(i) + L".log");
    }
    const std::vector<std::string> capped_en = format_detail_paths(logs, 12, Language::en);
    ASSERT_EQ(capped_en.size(), 13U);
    EXPECT_EQ(capped_en[0], std::string("C:\\Windows\\Logs\\log_0.log"));
    EXPECT_EQ(capped_en[11], std::string("C:\\Windows\\Logs\\log_11.log"));
    EXPECT_EQ(capped_en[12], std::string("... (+3 more)"));

    const std::vector<std::string> capped_vi = format_detail_paths(logs, 12, Language::vi);
    ASSERT_EQ(capped_vi.size(), 13U);
    EXPECT_TRUE(capped_vi[12].find("(+3") != std::string::npos);

    EXPECT_EQ(compute_detail_path_limit(10), 1U);
    EXPECT_EQ(compute_detail_path_limit(18), 1U);
    EXPECT_EQ(compute_detail_path_limit(25), 8U);
    EXPECT_EQ(compute_detail_path_limit(40), 23U);
    EXPECT_EQ(compute_detail_path_limit(80), 23U);

    // Ensure adaptive path limit fits inside 18-row and 25-row consoles cleanly
    // (12 chrome lines max incl. wrapped desc + paths + 1 "... (+N more)" + 3 footer lines <= rows - 1).
    const std::size_t lines_18 = 12U + format_detail_paths(logs, compute_detail_path_limit(18), Language::en).size() + 3U;
    const std::size_t lines_25 = 12U + format_detail_paths(logs, compute_detail_path_limit(25), Language::en).size() + 3U;
    EXPECT_TRUE(lines_18 <= 17U);
    EXPECT_TRUE(lines_25 <= 24U);

    EXPECT_EQ(format_detail_file_count(rb), std::string("-"));
    rb.file_count = 42;
    EXPECT_EQ(format_detail_file_count(rb), std::string("42"));
    logs.file_count = 0;
    EXPECT_EQ(format_detail_file_count(logs), std::string("0"));
}

TEST(TuiInputAndCli, TranslatesExtendedKeysAndDetectsHelpVersionCommands) {
    EXPECT_EQ(translate_wch_pair(0xE0, 72), RawKey::up);
    EXPECT_EQ(translate_wch_pair(0xE0, 80), RawKey::down);
    EXPECT_EQ(translate_wch_pair(0, 72), RawKey::up);
    EXPECT_EQ(translate_wch_pair(0, 80), RawKey::down);
    EXPECT_EQ(translate_wch_pair(0xE0, 73), RawKey::page_up);
    EXPECT_EQ(translate_wch_pair(0xE0, 81), RawKey::page_down);
    EXPECT_EQ(translate_wch_pair(static_cast<std::wint_t>(WEOF), 0), RawKey::none);
    EXPECT_EQ(translate_wch_pair(L' '), RawKey::space);
    EXPECT_EQ(translate_wch_pair(L'\r'), RawKey::enter);
    EXPECT_EQ(translate_wch_pair(27), RawKey::escape);
    EXPECT_EQ(translate_wch_pair(L'j'), RawKey::key_j);
    EXPECT_EQ(translate_wch_pair(L'K'), RawKey::key_k);
    EXPECT_EQ(translate_wch_pair(L'a'), RawKey::key_a);
    EXPECT_EQ(translate_wch_pair(L'N'), RawKey::key_n);
    EXPECT_EQ(translate_wch_pair(L'd'), RawKey::key_d);
    EXPECT_EQ(translate_wch_pair(L'L'), RawKey::key_l);
    EXPECT_EQ(translate_wch_pair(L'q'), RawKey::key_q);
    EXPECT_EQ(translate_wch_pair(L'y'), RawKey::key_y);
    EXPECT_EQ(translate_wch_pair(L'1'), RawKey::digit_1);
    EXPECT_EQ(translate_wch_pair(L'2'), RawKey::digit_2);

    EXPECT_EQ(translate_console_key_event(VK_UP, 0), RawKey::up);
    EXPECT_EQ(translate_console_key_event(VK_DOWN, 0), RawKey::down);
    EXPECT_EQ(translate_console_key_event(VK_PRIOR, 0), RawKey::page_up);
    EXPECT_EQ(translate_console_key_event(VK_NEXT, 0), RawKey::page_down);
    EXPECT_EQ(translate_console_key_event(VK_ESCAPE, 0), RawKey::escape);
    EXPECT_EQ(translate_console_key_event(VK_RETURN, 0), RawKey::enter);
    EXPECT_EQ(translate_console_key_event(VK_SPACE, 0), RawKey::space);
    EXPECT_EQ(translate_console_key_event(0, L'\x00E0'), RawKey::none);
    EXPECT_EQ(translate_console_key_event(VK_PACKET, L'\x00E0'), RawKey::none);
    EXPECT_EQ(translate_console_key_event(VK_SHIFT, 0), RawKey::none);
    EXPECT_EQ(translate_console_key_event('L', L'l'), RawKey::key_l);
    EXPECT_EQ(translate_console_key_event('A', L'A'), RawKey::key_a);
    EXPECT_EQ(translate_console_key_event('1', L'1'), RawKey::digit_1);
    EXPECT_EQ(translate_console_key_event('2', L'2'), RawKey::digit_2);
    EXPECT_EQ(translate_console_key_event('C', 3), RawKey::escape);

    EXPECT_EQ(detect_app_command({}), AppCommand::run_tui);
    EXPECT_EQ(detect_app_command({L"--lang=vi"}), AppCommand::run_tui);
    EXPECT_EQ(detect_app_command({L"--help"}), AppCommand::show_help);
    EXPECT_EQ(detect_app_command({L"-h"}), AppCommand::show_help);
    EXPECT_EQ(detect_app_command({L"--version"}), AppCommand::show_version);
    EXPECT_EQ(detect_app_command({L"--lang=en", L"--version"}), AppCommand::show_version);

    const std::string help = format_help_text(Language::en);
    EXPECT_TRUE(help.find("--help") != std::string::npos);
    EXPECT_TRUE(help.find("--version") != std::string::npos);

    const std::string version = format_version_text();
    EXPECT_TRUE(version.find("DiskSweep") != std::string::npos);
}

TEST(TuiFormatting, ChecklistHeaderAndRowsNeverExceedInnerWidthAndKeepDriveHeaderIntact) {
    const CleanupItem regular = make_item("user_temp_C", SafetyTier::safe, true, 1572864ULL, false);
    const CleanupItem admin_item = make_item("win_sys_temp_C", SafetyTier::safe, true, 2684354560ULL, true);
    CleanupItem vi_long = make_item("win_user_cache_C", SafetyTier::info_only, false, 1024ULL, true);
    vi_long.title_vi = "B\xE1\xBB\x99 nh\xE1\xBB\x9B \xC4\x91\xE1\xBB\x87m Windows & Shader GPU r\xE1\xBA\xA5t d\xC3\xA0i";

    const int widths[] = {72, 80, 100};
    const Language langs[] = {Language::en, Language::vi};

    for (int width : widths) {
        const ChecklistColumnWidths cols = compute_checklist_columns(width);
        EXPECT_EQ(cols.inner_width, static_cast<std::size_t>(width - 4));
        EXPECT_GT(cols.drive_width, 4U);

        for (Language lang : langs) {
            const std::string header = format_checklist_header(lang, width);
            EXPECT_EQ(utf8_display_width(header), cols.inner_width);
            EXPECT_EQ(header.find("..."), std::string::npos);

            const std::string row_plain = format_checklist_row(regular, lang, width, false, false);
            const std::string row_admin = format_checklist_row(admin_item, lang, width, true, true);
            const std::string row_long = format_checklist_row(vi_long, lang, width, true, true);

            EXPECT_EQ(utf8_display_width(row_plain), cols.inner_width);
            EXPECT_EQ(utf8_display_width(row_admin), cols.inner_width);
            EXPECT_EQ(utf8_display_width(row_long), cols.inner_width);
        }
    }
}

TEST(TuiFormatting, TitledBordersUseDashesInsteadOfTrailingSpaces) {
    EXPECT_EQ(truncate_utf8_no_pad("Short", 20), std::string("Short"));
    EXPECT_EQ(truncate_utf8_no_pad("Long Title Text", 10), std::string("Long Ti..."));

    const std::string uni_border = format_titled_border_line("Cleanup Categories", 72, true);
    EXPECT_EQ(utf8_display_width(uni_border), 72U);
    EXPECT_TRUE(uni_border.find("Cleanup Categories \xE2\x94\x80") != std::string::npos);
    EXPECT_EQ(uni_border.find("  \xE2\x94\x80\xE2\x94\x80\xE2\x95\xAE"), std::string::npos);

    const std::string ascii_border = format_titled_border_line("Drive Overview", 80, false);
    EXPECT_EQ(utf8_display_width(ascii_border), 80U);
    EXPECT_TRUE(ascii_border.find("+-- Drive Overview ---") != std::string::npos);
    EXPECT_EQ(ascii_border.find("  --+"), std::string::npos);
}

TEST(TuiFormatting, RendersAllDrivesRecycleBinLabelWithinWidth) {
    CleanupItem rb_all;
    rb_all.id = "recycle_bin_ALL";
    rb_all.drive_letter = L'*';
    rb_all.title_en = "Recycle Bin (All Drives)";
    rb_all.title_vi = "Th\xC3\xB9ng r\xC3\xA1" "c (T\xE1\xBA\xA5t c\xE1\xBA\xA3 \xE1\xBB\x95)";
    rb_all.tier = SafetyTier::safe;
    rb_all.method = CleanMethod::empty_recycle_bin;
    rb_all.checked = true;
    rb_all.size_bytes = 117735660ULL;
    rb_all.file_count = 32ULL;

    for (int width : {72, 80, 100}) {
        const ChecklistColumnWidths cols = compute_checklist_columns(width);
        const std::string row_en = format_checklist_row(rb_all, Language::en, width, false, false);
        const std::string row_vi = format_checklist_row(rb_all, Language::vi, width, true, false);
        EXPECT_EQ(utf8_display_width(row_en), cols.inner_width);
        EXPECT_EQ(utf8_display_width(row_vi), cols.inner_width);
        EXPECT_TRUE(row_en.find("All") != std::string::npos);
        EXPECT_TRUE(row_vi.find("M\xE1\xBB\x8Di \xE1\xBB\x95") != std::string::npos);
    }
    const std::vector<std::string> all_paths_en = format_detail_paths(rb_all, 8, Language::en);
    const std::vector<std::string> all_paths_vi = format_detail_paths(rb_all, 8, Language::vi);
    EXPECT_TRUE(all_paths_en[0].find("All") != std::string::npos);
    EXPECT_TRUE(all_paths_vi[0].find("$RECYCLE.BIN") != std::string::npos);
}

