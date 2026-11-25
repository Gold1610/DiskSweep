#pragma once

#include <cstdint>
#include <string>
#include <vector>

enum class Language {
    en,
    vi
};

enum class SafetyTier {
    safe,
    review,
    info_only
};

enum class CleanMethod {
    delete_contents,
    empty_recycle_bin,
    open_cleanmgr
};

struct DriveInfo {
    wchar_t letter = L'\0';
    std::wstring root;
    std::wstring label;
    uint64_t total_bytes = 0;
    uint64_t free_bytes = 0;
    bool removable = false;
};

struct CleanupItem {
    std::string id;
    wchar_t drive_letter = L'\0';
    std::string title_en;
    std::string title_vi;
    std::string desc_en;
    std::string desc_vi;
    SafetyTier tier = SafetyTier::safe;
    CleanMethod method = CleanMethod::delete_contents;
    bool requires_admin = false;
    bool checked = false;
    uint64_t size_bytes = 0;
    uint64_t file_count = 0;
    std::vector<std::wstring> target_paths;
    bool top_level_only = false;
    uint64_t min_age_hours = 0;
    uint64_t min_file_bytes = 0;
    std::vector<std::wstring> allowed_extensions;
};

struct CleanSummary {
    uint64_t bytes_freed = 0;
    uint64_t files_deleted = 0;
    uint64_t files_skipped = 0;
    std::vector<std::string> warnings;
};

struct UserPaths {
    std::wstring local_appdata;
    std::wstring roaming_appdata;
    std::wstring temp_dir;
    std::wstring downloads_dir;
    std::wstring program_data;
    std::wstring windows_dir;
};

struct CliOptions {
    bool has_lang = false;
    Language lang = Language::en;
    std::vector<wchar_t> preselected_drives;
    std::vector<std::string> preselected_item_ids;
    bool auto_confirm_uac = false;
    UserPaths user_paths_override;
};
