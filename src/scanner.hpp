#pragma once

#include "types.hpp"
#include "win_utils.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct RecycleBinInfo {
    uint64_t bytes = 0;
    uint64_t item_count = 0;
};

using RecycleQueryFn = std::function<uint64_t(wchar_t drive_letter)>;
using RecycleInfoQueryFn = std::function<RecycleBinInfo(wchar_t drive_letter)>;

struct ScanConfig {
    std::vector<wchar_t> selected_drives;
    UserPaths user_paths;
    bool running_as_admin = false;
    uint64_t now_filetime_100ns = 0;
    std::vector<std::wstring> drive_roots_override;
    RecycleQueryFn recycle_query;
    RecycleInfoQueryFn recycle_info_query;
    bool always_include_recycle_bin = false;
    bool include_global_recycle_bin = false;
};

RecycleBinInfo query_recycle_bin_info(wchar_t drive_letter);
uint64_t query_recycle_bin_bytes(wchar_t drive_letter);

std::vector<CleanupItem> scan_cleanup_targets(
    const ScanConfig& config,
    const std::function<void(const std::string&)>& on_progress = nullptr);

bool is_old_installer_candidate(const std::wstring& filename,
                                uint64_t file_bytes,
                                uint64_t file_mtime_100ns,
                                uint64_t now_100ns);
