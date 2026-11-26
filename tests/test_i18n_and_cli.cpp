#include "test_framework.hpp"
#include "types.hpp"
#include "i18n.hpp"
#include "win_utils.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <limits>
#include <string>
#include <vector>

namespace {

std::vector<std::wstring> split_windows_cmdline(const std::wstring& cmdline) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(cmdline.c_str(), &argc);
    if (argv == nullptr) {
        return {};
    }
    std::vector<std::wstring> result;
    result.reserve(static_cast<std::size_t>(argc));
    for (int i = 0; i < argc; ++i) {
        result.emplace_back(argv[i]);
    }
    LocalFree(argv);
    return result;
}

void expect_all_strings_populated(const Strings& s) {
    EXPECT_FALSE(s.app_title.empty());
    EXPECT_FALSE(s.app_subtitle.empty());
    EXPECT_FALSE(s.admin_badge.empty());
    EXPECT_FALSE(s.standard_user_badge.empty());
    EXPECT_FALSE(s.press_enter_exit.empty());
    EXPECT_FALSE(s.press_enter_continue.empty());
    EXPECT_FALSE(s.error_prefix.empty());
    EXPECT_FALSE(s.warning_prefix.empty());

    EXPECT_FALSE(s.language_prompt_title.empty());
    EXPECT_FALSE(s.language_option_en.empty());
    EXPECT_FALSE(s.language_option_vi.empty());
    EXPECT_FALSE(s.language_prompt_hint.empty());

    EXPECT_FALSE(s.drives_overview_title.empty());
    EXPECT_FALSE(s.col_drive.empty());
    EXPECT_FALSE(s.col_label.empty());
    EXPECT_FALSE(s.col_total.empty());
    EXPECT_FALSE(s.col_used.empty());
    EXPECT_FALSE(s.col_free.empty());
    EXPECT_FALSE(s.col_usage.empty());
    EXPECT_FALSE(s.no_drives_found.empty());
    EXPECT_FALSE(s.drive_unnamed_label.empty());
    EXPECT_FALSE(s.drive_removable_tag.empty());

    EXPECT_FALSE(s.select_drives_title.empty());
    EXPECT_FALSE(s.select_drives_hint.empty());
    EXPECT_FALSE(s.no_drive_selected_warning.empty());

    EXPECT_FALSE(s.scanning_title.empty());
    EXPECT_FALSE(s.scanning_target_prefix.empty());
    EXPECT_FALSE(s.scan_complete_empty.empty());

    EXPECT_FALSE(s.checklist_title.empty());
    EXPECT_FALSE(s.col_category.empty());
    EXPECT_FALSE(s.col_safety.empty());
    EXPECT_FALSE(s.col_size.empty());
    EXPECT_FALSE(s.tag_safe.empty());
    EXPECT_FALSE(s.tag_review.empty());
    EXPECT_FALSE(s.tag_admin.empty());
    EXPECT_FALSE(s.tag_info.empty());
    EXPECT_FALSE(s.checklist_selected_summary.empty());
    EXPECT_FALSE(s.checklist_items_unit.empty());
    EXPECT_FALSE(s.checklist_est_space.empty());
    EXPECT_FALSE(s.checklist_hint.empty());
    EXPECT_FALSE(s.no_items_selected_warning.empty());

    EXPECT_FALSE(s.details_title.empty());
    EXPECT_FALSE(s.details_drive_label.empty());
    EXPECT_FALSE(s.details_tier_label.empty());
    EXPECT_FALSE(s.details_files_label.empty());
    EXPECT_FALSE(s.details_size_label.empty());
    EXPECT_FALSE(s.details_paths_label.empty());
    EXPECT_FALSE(s.details_no_paths.empty());
    EXPECT_FALSE(s.details_back_hint.empty());

    EXPECT_FALSE(s.confirm_title.empty());
    EXPECT_FALSE(s.confirm_prompt.empty());
    EXPECT_FALSE(s.confirm_choices_hint.empty());

    EXPECT_FALSE(s.uac_title.empty());
    EXPECT_FALSE(s.uac_message.empty());
    EXPECT_FALSE(s.uac_option_skip.empty());
    EXPECT_FALSE(s.uac_option_relaunch.empty());
    EXPECT_FALSE(s.uac_option_back.empty());
    EXPECT_FALSE(s.uac_cancelled_notice.empty());
    EXPECT_FALSE(s.uac_failed_notice.empty());

    EXPECT_FALSE(s.cleaning_title.empty());
    EXPECT_FALSE(s.cleaning_item_prefix.empty());
    EXPECT_FALSE(s.summary_title.empty());
    EXPECT_FALSE(s.summary_freed_label.empty());
    EXPECT_FALSE(s.summary_deleted_label.empty());
    EXPECT_FALSE(s.summary_skipped_label.empty());
    EXPECT_FALSE(s.summary_before_after_title.empty());
    EXPECT_FALSE(s.summary_before_label.empty());
    EXPECT_FALSE(s.summary_after_label.empty());
    EXPECT_FALSE(s.summary_reclaimed_label.empty());
    EXPECT_FALSE(s.summary_warnings_title.empty());
    EXPECT_FALSE(s.cleanmgr_launched_note.empty());
}

}  // namespace

TEST(I18nFormatBytes, FormatsUnitsAndPrecision) {
    EXPECT_EQ(format_bytes(0ULL), std::string("0 B"));
    EXPECT_EQ(format_bytes(512ULL), std::string("512 B"));
    EXPECT_EQ(format_bytes(1023ULL), std::string("1023 B"));
    EXPECT_EQ(format_bytes(1024ULL), std::string("1.0 KB"));
    EXPECT_EQ(format_bytes(1536ULL), std::string("1.5 KB"));
    EXPECT_EQ(format_bytes(1572864ULL), std::string("1.50 MB"));
    EXPECT_EQ(format_bytes(2684354560ULL), std::string("2.50 GB"));
    EXPECT_EQ(format_bytes(1099511627776ULL), std::string("1.00 TB"));
}

TEST(I18nFormatBytes, FormatsSignedDeltasSafely) {
    EXPECT_EQ(format_signed_bytes(0), std::string("0 B"));
    EXPECT_EQ(format_signed_bytes(1024), std::string("+1.0 KB"));
    EXPECT_EQ(format_signed_bytes(2576980378LL), std::string("+2.40 GB"));
    EXPECT_EQ(format_signed_bytes(-1572864LL), std::string("-1.50 MB"));

    const std::string min_formatted = format_signed_bytes(std::numeric_limits<int64_t>::min());
    ASSERT_FALSE(min_formatted.empty());
    EXPECT_EQ(min_formatted[0], '-');
}

TEST(I18nStrings, BilingualTablesCompleteAndDistinct) {
    const Strings& en = get_strings(Language::en);
    const Strings& vi = get_strings(Language::vi);

    expect_all_strings_populated(en);
    expect_all_strings_populated(vi);

    EXPECT_EQ(en.tag_safe, std::string("[Safe]"));
    EXPECT_EQ(vi.tag_safe, std::string("[An toàn]"));
    EXPECT_EQ(en.tag_review, std::string("[Review]"));
    EXPECT_EQ(vi.tag_review, std::string("[Cân nhắc]"));
    EXPECT_EQ(en.tag_admin, std::string("[Admin]"));
    EXPECT_EQ(vi.tag_admin, std::string("[Cần Admin]"));
    EXPECT_EQ(en.tag_info, std::string("[Info]"));
    EXPECT_EQ(vi.tag_info, std::string("[Thông tin]"));

    EXPECT_TRUE(en.drives_overview_title != vi.drives_overview_title);
    EXPECT_TRUE(en.checklist_title != vi.checklist_title);
    EXPECT_TRUE(en.confirm_prompt != vi.confirm_prompt);
    EXPECT_TRUE(en.summary_title != vi.summary_title);

    // Action hints should retain documented key tokens.
    EXPECT_TRUE(en.checklist_hint.find("Space") != std::string::npos);
    EXPECT_TRUE(en.checklist_hint.find("Enter") != std::string::npos);
    EXPECT_TRUE(vi.checklist_hint.find("Space") != std::string::npos);
    EXPECT_TRUE(vi.checklist_hint.find("Enter") != std::string::npos);
}

TEST(WinUtilsEncoding, Utf8WideRoundtripPreservesVietnameseAndSpaces) {
    EXPECT_EQ(wide_to_utf8(L""), std::string(""));
    EXPECT_EQ(utf8_to_wide(""), std::wstring(L""));

    const std::wstring vietnamese_path = L"C:\\Users\\Nguyễn Văn A\\Tải xuống\\Báo cáo (2026).tmp";
    const std::string utf8 = wide_to_utf8(vietnamese_path);
    EXPECT_GT(utf8.size(), vietnamese_path.size());
    EXPECT_EQ(utf8_to_wide(utf8), vietnamese_path);
}

TEST(WinUtilsPathAndAttributes, ExtractDriveLetterAndReparsePoint) {
    EXPECT_EQ(extract_drive_letter(L"D:\\Temp"), L'D');
    EXPECT_EQ(extract_drive_letter(L"c:\\users"), L'C');
    EXPECT_EQ(extract_drive_letter(L"e:"), L'E');
    EXPECT_EQ(extract_drive_letter(L"\\\\?\\f:\\cache"), L'F');
    EXPECT_EQ(extract_drive_letter(L"\\\\server\\share\\file"), L'\0');
    EXPECT_EQ(extract_drive_letter(L"relative\\path"), L'\0');
    EXPECT_EQ(extract_drive_letter(L""), L'\0');
    EXPECT_EQ(extract_drive_letter(L"\x0103:\\non_ascii"), L'\0');

    EXPECT_TRUE(is_reparse_point(FILE_ATTRIBUTE_REPARSE_POINT));
    EXPECT_TRUE(is_reparse_point(FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
    EXPECT_FALSE(is_reparse_point(FILE_ATTRIBUTE_DIRECTORY));
    EXPECT_FALSE(is_reparse_point(FILE_ATTRIBUTE_NORMAL));
    EXPECT_FALSE(is_reparse_point(0));
    EXPECT_FALSE(is_reparse_point(INVALID_FILE_ATTRIBUTES));
}

TEST(WinUtilsCli, BuildUacArgsAndParseCliArgsRoundtrip) {
    CliOptions original;
    original.has_lang = true;
    original.lang = Language::vi;
    original.preselected_drives = {L'C', L'D'};
    original.preselected_item_ids = {"recycle_C", "browser_chrome", "old_installers"};
    original.auto_confirm_uac = true;
    original.user_paths_override.local_appdata = L"C:\\Users\\Nguyễn Văn A\\AppData\\Local";
    original.user_paths_override.roaming_appdata = L"C:\\Users\\Nguyễn Văn A\\AppData\\Roaming";
    original.user_paths_override.temp_dir = L"D:\\Temp Folder\\";
    original.user_paths_override.downloads_dir = L"C:\\Users\\Nguyễn Văn A\\Tải xuống";

    const std::wstring encoded_args = build_uac_args(original);
    EXPECT_TRUE(encoded_args.find(L"--lang=vi") != std::wstring::npos);
    EXPECT_TRUE(encoded_args.find(L"--drives=C,D") != std::wstring::npos);
    EXPECT_TRUE(encoded_args.find(L"--selected=recycle_C,browser_chrome,old_installers") != std::wstring::npos);
    EXPECT_TRUE(encoded_args.find(L"--uac-confirm") != std::wstring::npos);
    EXPECT_TRUE(encoded_args.find(L"--user-localappdata=") != std::wstring::npos);
    EXPECT_TRUE(encoded_args.find(L"--user-roamingappdata=") != std::wstring::npos);
    EXPECT_TRUE(encoded_args.find(L"--user-temp=") != std::wstring::npos);
    EXPECT_TRUE(encoded_args.find(L"--user-downloads=") != std::wstring::npos);

    const std::vector<std::wstring> argv = split_windows_cmdline(L"\"C:\\Tools\\DiskSweep.exe\" " + encoded_args);
    ASSERT_TRUE(argv.size() > 1U);

    const CliOptions parsed = parse_cli_args(argv);
    EXPECT_TRUE(parsed.has_lang);
    EXPECT_EQ(parsed.lang, Language::vi);
    ASSERT_EQ(parsed.preselected_drives.size(), 2U);
    EXPECT_EQ(parsed.preselected_drives[0], L'C');
    EXPECT_EQ(parsed.preselected_drives[1], L'D');
    ASSERT_EQ(parsed.preselected_item_ids.size(), 3U);
    EXPECT_EQ(parsed.preselected_item_ids[0], std::string("recycle_C"));
    EXPECT_EQ(parsed.preselected_item_ids[1], std::string("browser_chrome"));
    EXPECT_EQ(parsed.preselected_item_ids[2], std::string("old_installers"));
    EXPECT_TRUE(parsed.auto_confirm_uac);
    EXPECT_EQ(parsed.user_paths_override.local_appdata, original.user_paths_override.local_appdata);
    EXPECT_EQ(parsed.user_paths_override.roaming_appdata, original.user_paths_override.roaming_appdata);
    EXPECT_EQ(parsed.user_paths_override.temp_dir, original.user_paths_override.temp_dir);
    EXPECT_EQ(parsed.user_paths_override.downloads_dir, original.user_paths_override.downloads_dir);
}

TEST(WinUtilsCli, ParseHandlesDirectFlagsNormalizationAndEmptyArgs) {
    const CliOptions empty_parsed = parse_cli_args({});
    EXPECT_FALSE(empty_parsed.has_lang);
    EXPECT_EQ(empty_parsed.lang, Language::en);
    EXPECT_TRUE(empty_parsed.preselected_drives.empty());
    EXPECT_TRUE(empty_parsed.preselected_item_ids.empty());
    EXPECT_FALSE(empty_parsed.auto_confirm_uac);

    const std::vector<std::wstring> direct_args = {
        L"--lang=en",
        L"--drives=d,c,d",
        L"--selected=win_temp,,wer",
        L"--unknown-flag=ignored"
    };
    const CliOptions parsed = parse_cli_args(direct_args);
    EXPECT_TRUE(parsed.has_lang);
    EXPECT_EQ(parsed.lang, Language::en);
    ASSERT_EQ(parsed.preselected_drives.size(), 2U);
    EXPECT_EQ(parsed.preselected_drives[0], L'D');
    EXPECT_EQ(parsed.preselected_drives[1], L'C');
    ASSERT_EQ(parsed.preselected_item_ids.size(), 2U);
    EXPECT_EQ(parsed.preselected_item_ids[0], std::string("win_temp"));
    EXPECT_EQ(parsed.preselected_item_ids[1], std::string("wer"));
    EXPECT_FALSE(parsed.auto_confirm_uac);
}

TEST(WinUtilsEnvironment, ResolvesUserPathsAndRestoresConsoleSession) {
    const Language detected = detect_default_language();
    EXPECT_TRUE(detected == Language::en || detected == Language::vi);

    // Elevation check should succeed without throwing or crashing.
    (void)is_process_elevated();

    const UserPaths resolved = resolve_user_paths(UserPaths{});
    EXPECT_FALSE(resolved.local_appdata.empty());
    EXPECT_FALSE(resolved.roaming_appdata.empty());
    EXPECT_FALSE(resolved.temp_dir.empty());
    EXPECT_FALSE(resolved.program_data.empty());
    EXPECT_FALSE(resolved.windows_dir.empty());

    UserPaths partial_overrides;
    partial_overrides.local_appdata = L"C:\\Custom\\Local";
    partial_overrides.downloads_dir = L"D:\\Custom\\Tải xuống";
    const UserPaths partial_merged = resolve_user_paths(partial_overrides);
    EXPECT_EQ(partial_merged.local_appdata, partial_overrides.local_appdata);
    EXPECT_EQ(partial_merged.downloads_dir, partial_overrides.downloads_dir);
    EXPECT_FALSE(partial_merged.roaming_appdata.empty());
    EXPECT_FALSE(partial_merged.temp_dir.empty());
    EXPECT_FALSE(partial_merged.program_data.empty());
    EXPECT_FALSE(partial_merged.windows_dir.empty());

    UserPaths overrides;
    overrides.local_appdata = L"C:\\Custom\\Local\\";
    overrides.roaming_appdata = L"C:\\Custom\\Roaming///";
    overrides.temp_dir = L"D:\\Temp Folder\\";
    overrides.downloads_dir = L"D:\\";
    overrides.program_data = L"E:\\ProgramData\\";
    overrides.windows_dir = L"C:\\Windows\\";
    const UserPaths merged = resolve_user_paths(overrides);
    EXPECT_EQ(merged.local_appdata, std::wstring(L"C:\\Custom\\Local"));
    EXPECT_EQ(merged.roaming_appdata, std::wstring(L"C:\\Custom\\Roaming"));
    EXPECT_EQ(merged.temp_dir, std::wstring(L"D:\\Temp Folder"));
    EXPECT_EQ(merged.downloads_dir, std::wstring(L"D:\\"));
    EXPECT_EQ(merged.program_data, std::wstring(L"E:\\ProgramData"));
    EXPECT_EQ(merged.windows_dir, std::wstring(L"C:\\Windows"));

    const UINT before_out_cp = GetConsoleOutputCP();
    const UINT before_in_cp = GetConsoleCP();
    {
        ConsoleSession session;
        (void)session.vt_enabled();
        (void)session.is_interactive_console();
        if (before_out_cp != 0) {
            EXPECT_EQ(GetConsoleOutputCP(), static_cast<UINT>(CP_UTF8));
        }
        if (before_in_cp != 0) {
            EXPECT_EQ(GetConsoleCP(), static_cast<UINT>(CP_UTF8));
        }
    }
    EXPECT_EQ(GetConsoleOutputCP(), before_out_cp);
    EXPECT_EQ(GetConsoleCP(), before_in_cp);
}
