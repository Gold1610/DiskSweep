#pragma once

#include "scanner.hpp"
#include "types.hpp"
#include "win_utils.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string_view>
#include <vector>

using RecycleEmptyFn = std::function<bool(wchar_t drive_letter)>;
using LaunchCleanmgrFn = std::function<bool()>;

struct CleanHooks {
    RecycleEmptyFn empty_recycle;
    LaunchCleanmgrFn launch_cleanmgr;
    uint64_t now_filetime_100ns = 0;
};

CleanSummary clean_selected_items(
    const std::vector<CleanupItem>& items,
    const CleanHooks& hooks,
    const std::function<void(size_t index, size_t total, const CleanupItem&)>& on_step = nullptr);

bool empty_drive_recycle_bin(wchar_t drive_letter);
bool launch_windows_cleanmgr();
bool is_drive_root_path(std::wstring_view path) noexcept;
