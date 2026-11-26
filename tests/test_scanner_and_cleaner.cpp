#include "test_framework.hpp"
#include "cleaner.hpp"
#include "scanner.hpp"
#include "types.hpp"
#include "win_utils.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr uint64_t kTicksPerSecond = 10'000'000ULL;
constexpr uint64_t kTicksPerMinute = 60ULL * kTicksPerSecond;
constexpr uint64_t kTicksPerHour = 3600ULL * kTicksPerSecond;
constexpr uint64_t kTicksPerDay = 24ULL * kTicksPerHour;
constexpr uint64_t kMiB = 1024ULL * 1024ULL;

struct ReparseDataMountPointHeader {
    ULONG ReparseTag;
    USHORT ReparseDataLength;
    USHORT Reserved;
    USHORT SubstituteNameOffset;
    USHORT SubstituteNameLength;
    USHORT PrintNameOffset;
    USHORT PrintNameLength;
    WCHAR PathBuffer[1];
};

std::wstring join_path(const std::wstring& base, const std::wstring& rel) {
    if (base.empty()) {
        return rel;
    }
    if (rel.empty()) {
        return base;
    }
    if (base.back() == L'\\' || base.back() == L'/') {
        return base + rel;
    }
    return base + L"\\" + rel;
}

bool create_directories_recursive(const std::wstring& path) {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) {
        return (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
    }
    const std::size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 2) {
        if (!create_directories_recursive(path.substr(0, slash))) {
            return false;
        }
    }
    if (CreateDirectoryW(path.c_str(), nullptr) != 0) {
        return true;
    }
    return GetLastError() == ERROR_ALREADY_EXISTS;
}

uint64_t get_current_filetime_100ns() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | static_cast<uint64_t>(ft.dwLowDateTime);
}

bool set_file_mtime(HANDLE handle, uint64_t mtime_100ns) {
    FILETIME ft{};
    ft.dwLowDateTime = static_cast<DWORD>(mtime_100ns & 0xFFFFFFFFULL);
    ft.dwHighDateTime = static_cast<DWORD>((mtime_100ns >> 32) & 0xFFFFFFFFULL);
    return SetFileTime(handle, nullptr, nullptr, &ft) != 0;
}

bool create_sized_file(const std::wstring& path, uint64_t size_bytes, uint64_t mtime_100ns, bool sparse) {
    const std::size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        if (!create_directories_recursive(path.substr(0, slash))) {
            return false;
        }
    }

    HANDLE handle = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }

    bool ok = true;
    if (sparse) {
        DWORD bytes_returned = 0;
        if (DeviceIoControl(handle, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &bytes_returned, nullptr) == 0) {
            ok = false;
        }
        if (ok && size_bytes > 0) {
            LARGE_INTEGER distance{};
            distance.QuadPart = static_cast<LONGLONG>(size_bytes);
            if (SetFilePointerEx(handle, distance, nullptr, FILE_BEGIN) == 0 || SetEndOfFile(handle) == 0) {
                ok = false;
            }
        }
    } else if (size_bytes > 0) {
        const std::vector<char> chunk(static_cast<std::size_t>(std::min<uint64_t>(size_bytes, 65536ULL)), 'X');
        uint64_t remaining = size_bytes;
        while (remaining > 0) {
            const DWORD to_write = static_cast<DWORD>(std::min<uint64_t>(remaining, chunk.size()));
            DWORD written = 0;
            if (WriteFile(handle, chunk.data(), to_write, &written, nullptr) == 0 || written != to_write) {
                ok = false;
                break;
            }
            remaining -= to_write;
        }
    }

    if (ok && mtime_100ns != 0) {
        ok = set_file_mtime(handle, mtime_100ns);
    }

    CloseHandle(handle);
    return ok;
}

bool create_directory_junction(const std::wstring& junction_path, const std::wstring& target_path) {
    const std::size_t slash = junction_path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        if (!create_directories_recursive(junction_path.substr(0, slash))) {
            return false;
        }
    }

    if (CreateDirectoryW(junction_path.c_str(), nullptr) == 0 && GetLastError() != ERROR_ALREADY_EXISTS) {
        return false;
    }

    HANDLE dir_handle = CreateFileW(
        junction_path.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
        nullptr);
    if (dir_handle == INVALID_HANDLE_VALUE) {
        return false;
    }

    const std::wstring substitute_name = L"\\??\\" + target_path;
    const std::wstring& print_name = target_path;

    const USHORT sub_bytes = static_cast<USHORT>(substitute_name.size() * sizeof(wchar_t));
    const USHORT print_bytes = static_cast<USHORT>(print_name.size() * sizeof(wchar_t));
    const USHORT reparse_data_len = static_cast<USHORT>(8U + sub_bytes + sizeof(wchar_t) + print_bytes + sizeof(wchar_t));
    const DWORD total_bytes = static_cast<DWORD>(8U + reparse_data_len);

    std::vector<unsigned char> buffer(total_bytes, 0);
    auto* data = reinterpret_cast<ReparseDataMountPointHeader*>(buffer.data());
    data->ReparseTag = IO_REPARSE_TAG_MOUNT_POINT;
    data->ReparseDataLength = reparse_data_len;
    data->Reserved = 0;
    data->SubstituteNameOffset = 0;
    data->SubstituteNameLength = sub_bytes;
    data->PrintNameOffset = static_cast<USHORT>(sub_bytes + sizeof(wchar_t));
    data->PrintNameLength = print_bytes;

    std::memcpy(data->PathBuffer, substitute_name.data(), sub_bytes);
    std::memcpy(reinterpret_cast<unsigned char*>(data->PathBuffer) + data->PrintNameOffset,
                print_name.data(), print_bytes);

    DWORD bytes_returned = 0;
    const BOOL ok = DeviceIoControl(dir_handle, FSCTL_SET_REPARSE_POINT, buffer.data(), total_bytes,
                                    nullptr, 0, &bytes_returned, nullptr);
    CloseHandle(dir_handle);

    if (ok == 0) {
        RemoveDirectoryW(junction_path.c_str());
        return false;
    }
    return true;
}

void cleanup_sandbox_tree(const std::wstring& dir) {
    const DWORD attrs = GetFileAttributesW(dir.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        return;
    }
    if (is_reparse_point(attrs)) {
        RemoveDirectoryW(dir.c_str());
        return;
    }
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        SetFileAttributesW(dir.c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(dir.c_str());
        return;
    }

    WIN32_FIND_DATAW find_data{};
    const std::wstring pattern = join_path(dir, L"*");
    HANDLE find_handle = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &find_data,
                                          FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (find_handle != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring name(find_data.cFileName);
            if (name == L"." || name == L"..") {
                continue;
            }
            const std::wstring child = join_path(dir, name);
            if (is_reparse_point(find_data.dwFileAttributes)) {
                if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                    RemoveDirectoryW(child.c_str());
                } else {
                    DeleteFileW(child.c_str());
                }
            } else if ((find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                cleanup_sandbox_tree(child);
            } else {
                SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(child.c_str());
            }
        } while (FindNextFileW(find_handle, &find_data) != 0);
        FindClose(find_handle);
    }

    SetFileAttributesW(dir.c_str(), FILE_ATTRIBUTE_NORMAL);
    RemoveDirectoryW(dir.c_str());
}

class SandboxDir {
public:
    explicit SandboxDir(const std::wstring& label) {
        static std::atomic<uint64_t> counter{0};
        std::vector<wchar_t> tmp(512, L'\0');
        DWORD len = GetTempPathW(static_cast<DWORD>(tmp.size()), tmp.data());
        if (len > tmp.size()) {
            tmp.assign(static_cast<std::size_t>(len), L'\0');
            len = GetTempPathW(static_cast<DWORD>(tmp.size()), tmp.data());
        }
        std::wstring base(tmp.data(), len);
        while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) {
            base.pop_back();
        }
        const uint64_t id = ++counter;
        path_ = base + L"\\disksweep_test_" + label + L"_" + std::to_wstring(GetCurrentProcessId()) +
                L"_" + std::to_wstring(id);
        create_directories_recursive(path_);
    }

    ~SandboxDir() {
        cleanup_sandbox_tree(path_);
    }

    SandboxDir(const SandboxDir&) = delete;
    SandboxDir& operator=(const SandboxDir&) = delete;

    const std::wstring& path() const noexcept { return path_; }

private:
    std::wstring path_;
};

const CleanupItem* find_item_by_id(const std::vector<CleanupItem>& items, const std::string& id) {
    const auto it = std::find_if(items.begin(), items.end(), [&](const CleanupItem& item) {
        return item.id == id;
    });
    return (it == items.end()) ? nullptr : &(*it);
}

bool contains_path_substring(const std::vector<std::wstring>& paths, const std::wstring& needle) {
    return std::any_of(paths.begin(), paths.end(), [&](const std::wstring& p) {
        return p.find(needle) != std::wstring::npos;
    });
}

}  // namespace

TEST(ScannerSafety, SkipsDirectoryJunctionsAndNeverCountsProtectedTargets) {
    SandboxDir sandbox(L"junction");
    const uint64_t now = get_current_filetime_100ns();
    const uint64_t stale_mtime = now - (5ULL * kTicksPerHour);

    const std::wstring drive_c = join_path(sandbox.path(), L"DriveC");
    const std::wstring temp_dir = join_path(drive_c, L"Temp");
    const std::wstring protected_dir = join_path(sandbox.path(), L"ProtectedTarget");
    const std::wstring secret_file = join_path(protected_dir, L"secret.bin");
    const std::wstring own_file = join_path(temp_dir, L"own_stale.tmp");
    const std::wstring junction_dir = join_path(temp_dir, L"linked_folder");

    ASSERT_TRUE(create_sized_file(secret_file, 10240ULL, stale_mtime, false));
    ASSERT_TRUE(create_sized_file(own_file, 512ULL, stale_mtime, false));
    ASSERT_TRUE(create_directory_junction(junction_dir, protected_dir));
    ASSERT_TRUE(is_reparse_point(GetFileAttributesW(junction_dir.c_str())));

    // Also verify a junction placed directly at a cache root (Chrome\...\Cache -> ProtectedTarget) is skipped.
    const std::wstring chrome_cache_junction =
        join_path(drive_c, L"LocalAppData\\Google\\Chrome\\User Data\\Default\\Cache");
    ASSERT_TRUE(create_directory_junction(chrome_cache_junction, protected_dir));

    ScanConfig cfg;
    cfg.selected_drives = {L'C'};
    cfg.drive_roots_override = {drive_c};
    cfg.user_paths.temp_dir = temp_dir;
    cfg.user_paths.local_appdata = join_path(drive_c, L"LocalAppData");
    cfg.now_filetime_100ns = now;
    cfg.recycle_query = [](wchar_t) -> uint64_t { return 0ULL; };

    const std::vector<CleanupItem> items = scan_cleanup_targets(cfg);
    const CleanupItem* user_temp = find_item_by_id(items, "user_temp_C");
    ASSERT_TRUE(user_temp != nullptr);
    EXPECT_EQ(user_temp->size_bytes, 512ULL);
    EXPECT_EQ(user_temp->file_count, 1ULL);
    EXPECT_TRUE(find_item_by_id(items, "browser_cache_C") == nullptr);
    EXPECT_TRUE(GetFileAttributesW(secret_file.c_str()) != INVALID_FILE_ATTRIBUTES);

    // Smoke-check query_recycle_bin_bytes handles invalid drive letters safely without throwing.
    EXPECT_EQ(query_recycle_bin_bytes(L'\0'), 0ULL);
    EXPECT_EQ(query_recycle_bin_bytes(L'1'), 0ULL);
    (void)query_recycle_bin_bytes(L'C');
}

TEST(ScannerSafety, SkipsIntermediateDirectoryJunctionsInMultiSegmentPaths) {
    SandboxDir sandbox(L"intermediate_junction");
    const uint64_t now = get_current_filetime_100ns();
    const uint64_t mtime = now - (5ULL * kTicksPerHour);

    const std::wstring drive_c = join_path(sandbox.path(), L"DriveC");
    const std::wstring local_app = join_path(drive_c, L"LocalAppData");
    const std::wstring win_dir = join_path(drive_c, L"Windows");
    const std::wstring protected_dir = join_path(sandbox.path(), L"ProtectedTarget");

    // Populate ProtectedTarget with layouts matching Edge (under User Data), Steam htmlcache, and Windows Update cache.
    ASSERT_TRUE(create_sized_file(join_path(protected_dir, L"User Data\\Default\\Cache\\secret_edge.bin"), 8192ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(protected_dir, L"htmlcache\\secret_steam.bin"), 6144ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(protected_dir, L"Download\\secret_wu.bin"), 5120ULL, mtime, false));

    // Place junctions at INTERMEDIATE segments (not the final leaf or User Data directories).
    const std::wstring edge_root = join_path(local_app, L"Microsoft\\Edge");
    const std::wstring steam_root = join_path(drive_c, L"Program Files (x86)\\Steam");
    const std::wstring soft_dist = join_path(win_dir, L"SoftwareDistribution");

    ASSERT_TRUE(create_directory_junction(edge_root, protected_dir));
    ASSERT_TRUE(create_directory_junction(steam_root, protected_dir));
    ASSERT_TRUE(create_directory_junction(soft_dist, protected_dir));
    ASSERT_TRUE(is_reparse_point(GetFileAttributesW(edge_root.c_str())));
    ASSERT_TRUE(is_reparse_point(GetFileAttributesW(steam_root.c_str())));
    ASSERT_TRUE(is_reparse_point(GetFileAttributesW(soft_dist.c_str())));

    ScanConfig cfg;
    cfg.selected_drives = {L'C'};
    cfg.drive_roots_override = {drive_c};
    cfg.user_paths.local_appdata = local_app;
    cfg.user_paths.windows_dir = win_dir;
    cfg.now_filetime_100ns = now;
    cfg.recycle_query = [](wchar_t) -> uint64_t { return 0ULL; };

    const std::vector<CleanupItem> items = scan_cleanup_targets(cfg);
    EXPECT_TRUE(find_item_by_id(items, "browser_cache_C") == nullptr);
    EXPECT_TRUE(find_item_by_id(items, "app_cache_C") == nullptr);
    EXPECT_TRUE(find_item_by_id(items, "win_update_cache_C") == nullptr);
    EXPECT_TRUE(GetFileAttributesW(join_path(protected_dir, L"User Data\\Default\\Cache\\secret_edge.bin").c_str()) != INVALID_FILE_ATTRIBUTES);
}

TEST(ScannerAgeAndDedup, EnforcesTwoHourAgeFilterAndDeduplicatesOverlappingTempPaths) {
    SandboxDir sandbox(L"temp_age");
    const uint64_t now = get_current_filetime_100ns();

    const std::wstring drive_c = join_path(sandbox.path(), L"DriveC");
    const std::wstring local_app = join_path(drive_c, L"Users\\Nguyễn Văn A\\AppData\\Local");
    const std::wstring temp_dir = join_path(local_app, L"Temp");
    const std::wstring crash_dir = join_path(local_app, L"CrashDumps");

    ASSERT_TRUE(create_sized_file(join_path(temp_dir, L"recent.tmp"), 2048ULL, now - (10ULL * kTicksPerMinute), false));
    ASSERT_TRUE(create_sized_file(join_path(temp_dir, L"stale.tmp"), 4096ULL, now - (5ULL * kTicksPerHour), false));
    ASSERT_TRUE(create_sized_file(join_path(temp_dir, L"sub\\older.log"), 1024ULL, now - (3ULL * kTicksPerHour), false));
    ASSERT_TRUE(create_sized_file(join_path(crash_dir, L"app.dmp"), 512ULL, now - (4ULL * kTicksPerHour), false));

    ScanConfig cfg;
    cfg.selected_drives = {L'C'};
    cfg.drive_roots_override = {drive_c};
    cfg.user_paths.local_appdata = local_app;
    // Deliberately use trailing slash + lowercase equivalent to verify canonical deduplication with LocalAppData\Temp.
    cfg.user_paths.temp_dir = temp_dir + L"\\";
    cfg.now_filetime_100ns = now;
    cfg.recycle_query = [](wchar_t) -> uint64_t { return 0ULL; };

    const std::vector<CleanupItem> items = scan_cleanup_targets(cfg);
    const CleanupItem* user_temp = find_item_by_id(items, "user_temp_C");
    ASSERT_TRUE(user_temp != nullptr);
    EXPECT_EQ(user_temp->size_bytes, 5632ULL);
    EXPECT_EQ(user_temp->file_count, 3ULL);
    EXPECT_EQ(user_temp->min_age_hours, 2ULL);
    EXPECT_EQ(user_temp->target_paths.size(), 2U);
}

TEST(ScannerIsolation, CountsOnlyAllowlistedCachesAndExcludesCredentialsDownloadingAndZalo) {
    SandboxDir sandbox(L"isolation");
    const uint64_t now = get_current_filetime_100ns();
    const uint64_t mtime = now - (4ULL * kTicksPerHour);

    const std::wstring drive_c = join_path(sandbox.path(), L"DriveC");
    const std::wstring local_app = join_path(drive_c, L"LocalAppData");
    const std::wstring roaming_app = join_path(drive_c, L"RoamingAppData");

    // Chrome profile: allowlisted caches + excluded sensitive files
    const std::wstring chrome_def = join_path(local_app, L"Google\\Chrome\\User Data\\Default");
    ASSERT_TRUE(create_sized_file(join_path(chrome_def, L"Cache\\c.bin"), 1000ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(chrome_def, L"Code Cache\\js\\j.bin"), 500ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(chrome_def, L"GPUCache\\g.bin"), 2000ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(chrome_def, L"DawnGraphiteCache\\d1.bin"), 100ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(chrome_def, L"DawnWebGPUCache\\d2.bin"), 100ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(chrome_def, L"GrShaderCache\\s.bin"), 100ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(chrome_def, L"Cookies"), 9000ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(chrome_def, L"Login Data"), 8000ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(chrome_def, L"History"), 7000ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(chrome_def, L"Local Storage\\leveldb\\0001.ldb"), 6000ULL, mtime, false));

    // Opera Stable direct cache + excluded Cookies
    const std::wstring opera_dir = join_path(local_app, L"Opera Software\\Opera Stable");
    ASSERT_TRUE(create_sized_file(join_path(opera_dir, L"Cache\\op.bin"), 300ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(opera_dir, L"Cookies"), 5000ULL, mtime, false));

    // Firefox profile: cache2 + startupCache only
    const std::wstring ff_prof = join_path(local_app, L"Mozilla\\Firefox\\Profiles\\abc.default");
    ASSERT_TRUE(create_sized_file(join_path(ff_prof, L"cache2\\entries\\f1.bin"), 400ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(ff_prof, L"startupCache\\sc.bin"), 200ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(ff_prof, L"places.sqlite"), 12000ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(ff_prof, L"key4.db"), 4000ULL, mtime, false));

    // Windows Explorer thumbcache/iconcache + GPU shader caches + WER
    const std::wstring explorer_dir = join_path(local_app, L"Microsoft\\Windows\\Explorer");
    ASSERT_TRUE(create_sized_file(join_path(explorer_dir, L"thumbcache_32.db"), 128ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(explorer_dir, L"iconcache_16.db"), 64ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(explorer_dir, L"unrelated.db"), 9999ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(local_app, L"D3DSCache\\dx.bin"), 256ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(local_app, L"NVIDIA\\DXCache\\nv.bin"), 100ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(local_app, L"NVIDIA\\GLCache\\gl.bin"), 100ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(local_app, L"AMD\\DxCache\\amd.bin"), 100ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(drive_c, L"ProgramData\\Microsoft\\Windows\\WER\\rep.wer"), 200ULL, mtime, false));

    // App caches + excluded Steam downloading + excluded Zalo
    ASSERT_TRUE(create_sized_file(join_path(roaming_app, L"discord\\Cache\\dc.bin"), 250ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(roaming_app, L"discord\\Local Storage\\chat.ldb"), 8888ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(local_app, L"Spotify\\Storage\\sp.dat"), 350ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(drive_c, L"Program Files (x86)\\Steam\\htmlcache\\sh.bin"), 450ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(drive_c, L"Program Files (x86)\\Steam\\appcache\\httpcache\\hc.bin"), 150ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(drive_c, L"Program Files (x86)\\Steam\\steamapps\\downloading\\game.pak"), 50000ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(roaming_app, L"Code\\Cache\\vc.bin"), 200ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(local_app, L"ZaloData\\zalo.db"), 80000ULL, mtime, false));
    ASSERT_TRUE(create_sized_file(join_path(roaming_app, L"ZaloPC\\cache.bin"), 40000ULL, mtime, false));

    ScanConfig cfg;
    cfg.selected_drives = {L'C'};
    cfg.drive_roots_override = {drive_c};
    cfg.user_paths.local_appdata = local_app;
    cfg.user_paths.roaming_appdata = roaming_app;
    cfg.now_filetime_100ns = now;
    cfg.recycle_query = [](wchar_t) -> uint64_t { return 0ULL; };

    const std::vector<CleanupItem> items = scan_cleanup_targets(cfg);

    const CleanupItem* browser = find_item_by_id(items, "browser_cache_C");
    ASSERT_TRUE(browser != nullptr);
    EXPECT_EQ(browser->size_bytes, 4700ULL);
    EXPECT_EQ(browser->file_count, 9ULL);
    EXPECT_FALSE(contains_path_substring(browser->target_paths, L"Cookies"));
    EXPECT_FALSE(contains_path_substring(browser->target_paths, L"Login Data"));
    EXPECT_FALSE(contains_path_substring(browser->target_paths, L"History"));

    const CleanupItem* win_user = find_item_by_id(items, "win_user_cache_C");
    ASSERT_TRUE(win_user != nullptr);
    EXPECT_EQ(win_user->size_bytes, 948ULL);
    EXPECT_EQ(win_user->file_count, 7ULL);
    EXPECT_TRUE(contains_path_substring(win_user->target_paths, L"thumbcache_32.db"));
    EXPECT_TRUE(contains_path_substring(win_user->target_paths, L"iconcache_16.db"));
    EXPECT_FALSE(contains_path_substring(win_user->target_paths, L"unrelated.db"));

    const CleanupItem* app = find_item_by_id(items, "app_cache_C");
    ASSERT_TRUE(app != nullptr);
    EXPECT_EQ(app->size_bytes, 1400ULL);
    EXPECT_EQ(app->file_count, 5ULL);
    EXPECT_FALSE(contains_path_substring(app->target_paths, L"downloading"));
    EXPECT_FALSE(contains_path_substring(app->target_paths, L"Zalo"));
}

TEST(ScannerDownloads, MatchesOnlyTopLevelOldLargeInstallers) {
    const uint64_t now = get_current_filetime_100ns();
    const uint64_t age_30d_plus_1s = now - (30ULL * kTicksPerDay + kTicksPerSecond);
    const uint64_t age_exact_30d = now - (30ULL * kTicksPerDay);
    const uint64_t age_5d = now - (5ULL * kTicksPerDay);
    const uint64_t age_60d = now - (60ULL * kTicksPerDay);

    EXPECT_TRUE(is_old_installer_candidate(L"setup.exe", 60ULL * kMiB, age_60d, now));
    EXPECT_TRUE(is_old_installer_candidate(L"UPDATE.MSI", 50ULL * kMiB, age_30d_plus_1s, now));
    EXPECT_TRUE(is_old_installer_candidate(L"pkg.msix", 50ULL * kMiB, age_60d, now));
    EXPECT_TRUE(is_old_installer_candidate(L"Win11.ISO", 100ULL * kMiB, age_60d, now));

    EXPECT_FALSE(is_old_installer_candidate(L"exact30d.exe", 60ULL * kMiB, age_exact_30d, now));
    EXPECT_FALSE(is_old_installer_candidate(L"new_setup.exe", 60ULL * kMiB, age_5d, now));
    EXPECT_FALSE(is_old_installer_candidate(L"future.exe", 60ULL * kMiB, now + kTicksPerHour, now));
    EXPECT_FALSE(is_old_installer_candidate(L"almost50mb.exe", 50ULL * kMiB - 1ULL, age_60d, now));
    EXPECT_FALSE(is_old_installer_candidate(L"archive.zip", 100ULL * kMiB, age_60d, now));
    EXPECT_FALSE(is_old_installer_candidate(L"readme.txt", 100ULL * kMiB, age_60d, now));

    SandboxDir sandbox(L"downloads");
    const std::wstring drive_c = join_path(sandbox.path(), L"DriveC");
    const std::wstring downloads_dir = join_path(drive_c, L"Downloads");

    ASSERT_TRUE(create_sized_file(join_path(downloads_dir, L"old_setup.exe"), 60ULL * kMiB, age_60d, true));
    ASSERT_TRUE(create_sized_file(join_path(downloads_dir, L"new_setup.exe"), 60ULL * kMiB, age_5d, true));
    ASSERT_TRUE(create_sized_file(join_path(downloads_dir, L"small.exe"), 1ULL * kMiB, age_60d, false));
    ASSERT_TRUE(create_sized_file(join_path(downloads_dir, L"PortableApp\\big_tool.exe"), 60ULL * kMiB, age_60d, true));
    ASSERT_TRUE(create_sized_file(join_path(downloads_dir, L"archive.zip"), 60ULL * kMiB, age_60d, true));

    ScanConfig cfg;
    cfg.selected_drives = {L'C'};
    cfg.drive_roots_override = {drive_c};
    cfg.user_paths.downloads_dir = downloads_dir;
    cfg.now_filetime_100ns = now;
    cfg.recycle_query = [](wchar_t) -> uint64_t { return 0ULL; };

    const std::vector<CleanupItem> items = scan_cleanup_targets(cfg);
    const CleanupItem* dl = find_item_by_id(items, "downloads_installers_C");
    ASSERT_TRUE(dl != nullptr);
    EXPECT_EQ(dl->tier, SafetyTier::review);
    EXPECT_FALSE(dl->checked);
    EXPECT_TRUE(dl->top_level_only);
    EXPECT_EQ(dl->size_bytes, 60ULL * kMiB);
    EXPECT_EQ(dl->file_count, 1ULL);
}

TEST(ScannerDrivesAndDefaults, AppliesTierDefaultsAdminFlagsWindowsOldAndDriveFiltering) {
    SandboxDir sandbox(L"drives");
    const uint64_t now = get_current_filetime_100ns();

    const std::wstring drive_c = join_path(sandbox.path(), L"DriveC");
    const std::wstring drive_d = join_path(sandbox.path(), L"DriveD");
    const std::wstring local_c = join_path(drive_c, L"LocalAppData");
    const std::wstring downloads_d = join_path(drive_d, L"Downloads");

    // Drive C targets
    ASSERT_TRUE(create_sized_file(join_path(drive_c, L"Windows\\Temp\\wtmp.tmp"), 1000ULL, now - (5ULL * kTicksPerHour), false));
    ASSERT_TRUE(create_sized_file(join_path(drive_c, L"Windows\\Temp\\wrecent.tmp"), 500ULL, now - (10ULL * kTicksPerMinute), false));
    ASSERT_TRUE(create_sized_file(join_path(drive_c, L"Windows\\Logs\\CBS\\old.log"), 2000ULL, now - (10ULL * kTicksPerDay), false));
    ASSERT_TRUE(create_sized_file(join_path(drive_c, L"Windows\\Logs\\CBS\\fresh.log"), 500ULL, now - (1ULL * kTicksPerHour), false));
    ASSERT_TRUE(create_sized_file(join_path(drive_c, L"Windows\\Logs\\CBS\\notes.txt"), 500ULL, now - (10ULL * kTicksPerDay), false));
    ASSERT_TRUE(create_sized_file(join_path(drive_c, L"Windows\\SoftwareDistribution\\Download\\kb.cab"), 3000ULL, now - (1ULL * kTicksPerHour), false));
    ASSERT_TRUE(create_sized_file(join_path(drive_c, L"Windows.old\\Users\\old.dat"), 15000ULL, now - (20ULL * kTicksPerDay), false));
    ASSERT_TRUE(create_sized_file(join_path(local_c, L"pip\\cache\\pkg.whl"), 1200ULL, now - (1ULL * kTicksPerHour), false));

    // Drive D targets
    ASSERT_TRUE(create_sized_file(join_path(drive_d, L"Temp\\d_stale.tmp"), 2500ULL, now - (4ULL * kTicksPerHour), false));
    ASSERT_TRUE(create_sized_file(join_path(drive_d, L"Temp\\d_fresh.tmp"), 700ULL, now - (15ULL * kTicksPerMinute), false));
    ASSERT_TRUE(create_sized_file(join_path(downloads_d, L"d_old.iso"), 60ULL * kMiB, now - (45ULL * kTicksPerDay), true));

    auto recycle_mock = [](wchar_t drive) -> uint64_t {
        if (drive == L'C') return 4096ULL;
        if (drive == L'D') return 8192ULL;
        return 0ULL;
    };

    // Scan C & D together: verify C targets and D targets stay strictly separated by drive override
    {
        ScanConfig cfg_both;
        cfg_both.selected_drives = {L'C', L'D'};
        cfg_both.drive_roots_override = {drive_c, drive_d};
        cfg_both.user_paths.local_appdata = local_c;
        cfg_both.user_paths.downloads_dir = downloads_d;
        cfg_both.now_filetime_100ns = now;
        cfg_both.recycle_query = recycle_mock;

        std::vector<std::string> progress_messages;
        const std::vector<CleanupItem> items_both = scan_cleanup_targets(cfg_both, [&](const std::string& msg) {
            progress_messages.push_back(msg);
        });
        EXPECT_FALSE(progress_messages.empty());

        for (const CleanupItem& item : items_both) {
            EXPECT_GT(item.size_bytes, 0ULL);
            if (item.tier == SafetyTier::safe) {
                EXPECT_TRUE(item.checked);
            } else {
                EXPECT_FALSE(item.checked);
            }
        }

        const CleanupItem* rb_c = find_item_by_id(items_both, "recycle_bin_C");
        ASSERT_TRUE(rb_c != nullptr);
        EXPECT_EQ(rb_c->drive_letter, L'C');
        EXPECT_EQ(rb_c->tier, SafetyTier::safe);
        EXPECT_EQ(rb_c->method, CleanMethod::empty_recycle_bin);
        EXPECT_EQ(rb_c->size_bytes, 4096ULL);

        const CleanupItem* sys_c = find_item_by_id(items_both, "win_sys_temp_C");
        ASSERT_TRUE(sys_c != nullptr);
        EXPECT_EQ(sys_c->drive_letter, L'C');
        EXPECT_EQ(sys_c->tier, SafetyTier::safe);
        EXPECT_TRUE(sys_c->requires_admin);
        EXPECT_TRUE(sys_c->checked);
        EXPECT_EQ(sys_c->size_bytes, 3000ULL);
        EXPECT_EQ(sys_c->file_count, 2ULL);
        EXPECT_TRUE(contains_path_substring(sys_c->target_paths, L"old.log"));
        EXPECT_FALSE(contains_path_substring(sys_c->target_paths, L"fresh.log"));

        const CleanupItem* wu_c = find_item_by_id(items_both, "win_update_cache_C");
        ASSERT_TRUE(wu_c != nullptr);
        EXPECT_EQ(wu_c->drive_letter, L'C');
        EXPECT_TRUE(wu_c->requires_admin);
        EXPECT_EQ(wu_c->size_bytes, 3000ULL);

        const CleanupItem* pkg_c = find_item_by_id(items_both, "dev_pkg_cache_C");
        ASSERT_TRUE(pkg_c != nullptr);
        EXPECT_EQ(pkg_c->drive_letter, L'C');
        EXPECT_EQ(pkg_c->tier, SafetyTier::review);
        EXPECT_FALSE(pkg_c->checked);
        EXPECT_EQ(pkg_c->size_bytes, 1200ULL);

        const CleanupItem* win_old = find_item_by_id(items_both, "windows_old_C");
        ASSERT_TRUE(win_old != nullptr);
        EXPECT_EQ(win_old->drive_letter, L'C');
        EXPECT_EQ(win_old->tier, SafetyTier::info_only);
        EXPECT_EQ(win_old->method, CleanMethod::open_cleanmgr);
        EXPECT_FALSE(win_old->checked);
        EXPECT_EQ(win_old->size_bytes, 15000ULL);

        const CleanupItem* rb_d = find_item_by_id(items_both, "recycle_bin_D");
        ASSERT_TRUE(rb_d != nullptr);
        EXPECT_EQ(rb_d->drive_letter, L'D');
        EXPECT_EQ(rb_d->size_bytes, 8192ULL);

        const CleanupItem* root_tmp_d = find_item_by_id(items_both, "drive_root_temp_D");
        ASSERT_TRUE(root_tmp_d != nullptr);
        EXPECT_EQ(root_tmp_d->drive_letter, L'D');
        EXPECT_EQ(root_tmp_d->size_bytes, 2500ULL);
        EXPECT_EQ(root_tmp_d->file_count, 1ULL);

        const CleanupItem* dl_d = find_item_by_id(items_both, "downloads_installers_D");
        ASSERT_TRUE(dl_d != nullptr);
        EXPECT_EQ(dl_d->drive_letter, L'D');
        EXPECT_EQ(dl_d->size_bytes, 60ULL * kMiB);
        EXPECT_FALSE(dl_d->checked);

        EXPECT_TRUE(find_item_by_id(items_both, "browser_cache_C") == nullptr);
        EXPECT_TRUE(find_item_by_id(items_both, "downloads_installers_C") == nullptr);
    }

    // Scan a single virtual drive distinct from physical sandbox drive to prove unselected drives are excluded
    const wchar_t phys_drive = extract_drive_letter(sandbox.path());
    const wchar_t virt_c = (phys_drive == L'X') ? L'V' : L'X';
    const wchar_t virt_d = (phys_drive == L'Y') ? L'W' : L'Y';
    {
        ScanConfig cfg_only_c;
        cfg_only_c.selected_drives = {virt_c};
        cfg_only_c.drive_roots_override = {drive_c};
        cfg_only_c.user_paths.local_appdata = local_c;
        cfg_only_c.user_paths.downloads_dir = downloads_d;
        cfg_only_c.now_filetime_100ns = now;
        cfg_only_c.recycle_query = [](wchar_t d) -> uint64_t { return static_cast<uint64_t>(d); };

        const std::vector<CleanupItem> items_only_c = scan_cleanup_targets(cfg_only_c);
        for (const CleanupItem& item : items_only_c) {
            EXPECT_EQ(item.drive_letter, virt_c);
        }
        EXPECT_TRUE(find_item_by_id(items_only_c, std::string("windows_old_") + static_cast<char>(virt_c)) != nullptr);
        EXPECT_TRUE(find_item_by_id(items_only_c, std::string("downloads_installers_") + static_cast<char>(virt_d)) == nullptr);
        EXPECT_TRUE(find_item_by_id(items_only_c, std::string("downloads_installers_") + static_cast<char>(virt_c)) == nullptr);
    }
    {
        ScanConfig cfg_only_d;
        cfg_only_d.selected_drives = {virt_d};
        cfg_only_d.drive_roots_override = {drive_d};
        cfg_only_d.user_paths.local_appdata = local_c;
        cfg_only_d.user_paths.downloads_dir = downloads_d;
        cfg_only_d.now_filetime_100ns = now;
        cfg_only_d.recycle_query = [](wchar_t d) -> uint64_t { return static_cast<uint64_t>(d); };

        const std::vector<CleanupItem> items_only_d = scan_cleanup_targets(cfg_only_d);
        for (const CleanupItem& item : items_only_d) {
            EXPECT_EQ(item.drive_letter, virt_d);
        }
        EXPECT_TRUE(find_item_by_id(items_only_d, std::string("drive_root_temp_") + static_cast<char>(virt_d)) != nullptr);
        EXPECT_TRUE(find_item_by_id(items_only_d, std::string("downloads_installers_") + static_cast<char>(virt_d)) != nullptr);
        EXPECT_TRUE(find_item_by_id(items_only_d, std::string("windows_old_") + static_cast<char>(virt_c)) == nullptr);
        EXPECT_TRUE(find_item_by_id(items_only_d, std::string("dev_pkg_cache_") + static_cast<char>(virt_d)) == nullptr);
    }
}

TEST(ScannerDrivesAndDefaults, DriveRootsOverrideDoesNotLeakSiblingPhysicalPaths) {
    SandboxDir sandbox(L"override_isolation");
    const uint64_t now = get_current_filetime_100ns();
    const wchar_t phys_drive = extract_drive_letter(sandbox.path());
    ASSERT_TRUE(phys_drive != L'\0');
    const std::string phys_suffix(1, static_cast<char>(phys_drive));

    const std::wstring drive_c = join_path(sandbox.path(), L"DriveC");
    const std::wstring drive_d = join_path(sandbox.path(), L"DriveD");
    ASSERT_TRUE(create_directories_recursive(drive_c));

    // Create sibling folders outside drive_c that share the same physical drive letter (phys_drive).
    const std::wstring outside_downloads = join_path(drive_d, L"Downloads");
    const std::wstring outside_local = join_path(drive_d, L"LocalAppData");
    const std::wstring outside_roaming = join_path(drive_d, L"RoamingAppData");
    const std::wstring outside_win = join_path(drive_d, L"Windows");

    ASSERT_TRUE(create_sized_file(join_path(outside_downloads, L"d_old.iso"), 60ULL * kMiB, now - (45ULL * kTicksPerDay), true));
    ASSERT_TRUE(create_sized_file(join_path(outside_local, L"pip\\cache\\pkg.whl"), 1200ULL, now - (5ULL * kTicksPerHour), false));
    ASSERT_TRUE(create_sized_file(join_path(outside_roaming, L"Code\\Cache\\vc.bin"), 500ULL, now - (5ULL * kTicksPerHour), false));
    ASSERT_TRUE(create_sized_file(join_path(outside_win, L"Temp\\wtmp.tmp"), 1000ULL, now - (5ULL * kTicksPerHour), false));

    // Select phys_drive mapped solely to drive_c; outside paths on the same physical drive must be excluded.
    ScanConfig cfg;
    cfg.selected_drives = {phys_drive};
    cfg.drive_roots_override = {drive_c};
    cfg.user_paths.downloads_dir = outside_downloads;
    cfg.user_paths.local_appdata = outside_local;
    cfg.user_paths.roaming_appdata = outside_roaming;
    cfg.user_paths.windows_dir = outside_win;
    cfg.now_filetime_100ns = now;
    cfg.recycle_query = [](wchar_t) -> uint64_t { return 0ULL; };

    const std::vector<CleanupItem> items = scan_cleanup_targets(cfg);
    EXPECT_TRUE(find_item_by_id(items, "downloads_installers_" + phys_suffix) == nullptr);
    EXPECT_TRUE(find_item_by_id(items, "dev_pkg_cache_" + phys_suffix) == nullptr);
    EXPECT_TRUE(find_item_by_id(items, "app_cache_" + phys_suffix) == nullptr);
    EXPECT_TRUE(find_item_by_id(items, "win_sys_temp_" + phys_suffix) == nullptr);
    EXPECT_TRUE(items.empty());
}

TEST(CleanerSafety, NeverDeletesUncheckedItems) {
    SandboxDir sandbox(L"cleaner_unchecked");
    const uint64_t now = get_current_filetime_100ns();
    const uint64_t stale_mtime = now - (5ULL * kTicksPerHour);

    const std::wstring temp_dir = join_path(sandbox.path(), L"Temp");
    const std::wstring target_file = join_path(temp_dir, L"keep_me.tmp");
    ASSERT_TRUE(create_sized_file(target_file, 4096ULL, stale_mtime, false));

    CleanupItem unchecked_files;
    unchecked_files.id = "user_temp_C";
    unchecked_files.drive_letter = L'C';
    unchecked_files.method = CleanMethod::delete_contents;
    unchecked_files.checked = false;
    unchecked_files.size_bytes = 4096ULL;
    unchecked_files.file_count = 1ULL;
    unchecked_files.target_paths = {temp_dir};
    unchecked_files.min_age_hours = 2ULL;

    CleanupItem unchecked_rb;
    unchecked_rb.id = "recycle_bin_C";
    unchecked_rb.drive_letter = L'C';
    unchecked_rb.method = CleanMethod::empty_recycle_bin;
    unchecked_rb.checked = false;
    unchecked_rb.size_bytes = 8192ULL;

    CleanupItem unchecked_cm;
    unchecked_cm.id = "windows_old_C";
    unchecked_cm.drive_letter = L'C';
    unchecked_cm.method = CleanMethod::open_cleanmgr;
    unchecked_cm.checked = false;
    unchecked_cm.size_bytes = 16384ULL;

    bool recycle_called = false;
    bool cleanmgr_called = false;
    size_t step_calls = 0;

    CleanHooks hooks;
    hooks.now_filetime_100ns = now;
    hooks.empty_recycle = [&](wchar_t) -> bool {
        recycle_called = true;
        return true;
    };
    hooks.launch_cleanmgr = [&]() -> bool {
        cleanmgr_called = true;
        return true;
    };

    const CleanSummary summary = clean_selected_items(
        {unchecked_files, unchecked_rb, unchecked_cm},
        hooks,
        [&](size_t, size_t, const CleanupItem&) { ++step_calls; });

    EXPECT_EQ(summary.bytes_freed, 0ULL);
    EXPECT_EQ(summary.files_deleted, 0ULL);
    EXPECT_EQ(summary.files_skipped, 0ULL);
    EXPECT_TRUE(summary.warnings.empty());
    EXPECT_FALSE(recycle_called);
    EXPECT_FALSE(cleanmgr_called);
    EXPECT_EQ(step_calls, 0U);
    EXPECT_TRUE(GetFileAttributesW(target_file.c_str()) != INVALID_FILE_ATTRIBUTES);
}

TEST(CleanerSafety, ClearsReadOnlyStaleFilesPreservesRecentAndJunctionTargetsAndHandlesDirectFiles) {
    SandboxDir sandbox(L"cleaner_ro_junction");
    const uint64_t now = get_current_filetime_100ns();
    const uint64_t stale_mtime = now - (5ULL * kTicksPerHour);
    const uint64_t fresh_mtime = now - (15ULL * kTicksPerMinute);

    const std::wstring drive_c = join_path(sandbox.path(), L"DriveC");
    const std::wstring temp_dir = join_path(drive_c, L"Temp");
    const std::wstring protected_dir = join_path(sandbox.path(), L"ProtectedTarget");
    const std::wstring secret_file = join_path(protected_dir, L"secret.bin");

    const std::wstring stale_ro = join_path(temp_dir, L"stale_ro.tmp");
    const std::wstring fresh_ro = join_path(temp_dir, L"fresh_ro.tmp");
    const std::wstring empty_sub_dir = join_path(temp_dir, L"sub_empty");
    const std::wstring empty_sub_file = join_path(empty_sub_dir, L"nested_stale.tmp");
    const std::wstring mixed_sub_dir = join_path(temp_dir, L"sub_mixed");
    const std::wstring mixed_old_file = join_path(mixed_sub_dir, L"old.tmp");
    const std::wstring mixed_fresh_file = join_path(mixed_sub_dir, L"fresh.tmp");
    const std::wstring junction_in_temp = join_path(temp_dir, L"linked_folder");
    const std::wstring cache_junction = join_path(drive_c, L"Chrome\\Default\\Cache");

    ASSERT_TRUE(create_sized_file(secret_file, 10240ULL, stale_mtime, false));
    ASSERT_TRUE(create_sized_file(stale_ro, 1024ULL, stale_mtime, false));
    ASSERT_TRUE(SetFileAttributesW(stale_ro.c_str(), FILE_ATTRIBUTE_READONLY) != 0);
    ASSERT_TRUE(create_sized_file(fresh_ro, 2048ULL, fresh_mtime, false));
    ASSERT_TRUE(SetFileAttributesW(fresh_ro.c_str(), FILE_ATTRIBUTE_READONLY) != 0);
    ASSERT_TRUE(create_sized_file(empty_sub_file, 512ULL, stale_mtime, false));
    ASSERT_TRUE(create_sized_file(mixed_old_file, 256ULL, stale_mtime, false));
    ASSERT_TRUE(create_sized_file(mixed_fresh_file, 768ULL, fresh_mtime, false));
    ASSERT_TRUE(create_directory_junction(junction_in_temp, protected_dir));
    ASSERT_TRUE(create_directory_junction(cache_junction, protected_dir));

    // Direct file targets (matching win_user_cache Explorer files & win_sys_temp old *.log files)
    const std::wstring explorer_dir = join_path(drive_c, L"Explorer");
    const std::wstring thumb_db = join_path(explorer_dir, L"thumbcache_32.db");
    const std::wstring unrelated_db = join_path(explorer_dir, L"unrelated.db");
    const std::wstring old_log = join_path(drive_c, L"Windows\\Logs\\CBS\\old.log");
    const std::wstring fresh_log = join_path(drive_c, L"Windows\\Logs\\CBS\\fresh.log");

    ASSERT_TRUE(create_sized_file(thumb_db, 128ULL, stale_mtime, false));
    ASSERT_TRUE(SetFileAttributesW(thumb_db.c_str(), FILE_ATTRIBUTE_READONLY) != 0);
    ASSERT_TRUE(create_sized_file(unrelated_db, 999ULL, stale_mtime, false));
    ASSERT_TRUE(create_sized_file(old_log, 2000ULL, now - (10ULL * kTicksPerDay), false));
    ASSERT_TRUE(create_sized_file(fresh_log, 500ULL, fresh_mtime, false));

    CleanupItem temp_item;
    temp_item.id = "user_temp_C";
    temp_item.drive_letter = L'C';
    temp_item.method = CleanMethod::delete_contents;
    temp_item.checked = true;
    temp_item.min_age_hours = 2ULL;
    temp_item.target_paths = {temp_dir};

    CleanupItem cache_junction_item;
    cache_junction_item.id = "browser_cache_C";
    cache_junction_item.drive_letter = L'C';
    cache_junction_item.method = CleanMethod::delete_contents;
    cache_junction_item.checked = true;
    cache_junction_item.target_paths = {cache_junction};

    CleanupItem direct_files_item;
    direct_files_item.id = "win_user_cache_C";
    direct_files_item.drive_letter = L'C';
    direct_files_item.method = CleanMethod::delete_contents;
    direct_files_item.checked = true;
    direct_files_item.target_paths = {thumb_db, old_log};

    CleanupItem skipped_unchecked;
    skipped_unchecked.id = "dev_pkg_cache_C";
    skipped_unchecked.checked = false;

    std::vector<std::pair<size_t, size_t>> step_progress;
    CleanHooks hooks;
    hooks.now_filetime_100ns = now;

    const CleanSummary summary = clean_selected_items(
        {temp_item, skipped_unchecked, cache_junction_item, direct_files_item},
        hooks,
        [&](size_t index, size_t total, const CleanupItem&) {
            step_progress.emplace_back(index, total);
        });

    EXPECT_EQ(step_progress.size(), 3U);
    if (step_progress.size() == 3U) {
        EXPECT_EQ(step_progress[0].first, 0U);
        EXPECT_EQ(step_progress[0].second, 3U);
        EXPECT_EQ(step_progress[1].first, 1U);
        EXPECT_EQ(step_progress[1].second, 3U);
        EXPECT_EQ(step_progress[2].first, 2U);
        EXPECT_EQ(step_progress[2].second, 3U);
    }

    EXPECT_EQ(summary.files_deleted, 5ULL);
    EXPECT_EQ(summary.files_skipped, 0ULL);
    EXPECT_EQ(summary.bytes_freed, 1024ULL + 512ULL + 256ULL + 128ULL + 2000ULL);

    EXPECT_TRUE(GetFileAttributesW(stale_ro.c_str()) == INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(empty_sub_file.c_str()) == INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(empty_sub_dir.c_str()) == INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(mixed_old_file.c_str()) == INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(thumb_db.c_str()) == INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(old_log.c_str()) == INVALID_FILE_ATTRIBUTES);

    // Root temp directory, recent files (keeping READONLY), unrelated files, and junction targets must stay intact!
    EXPECT_TRUE(GetFileAttributesW(temp_dir.c_str()) != INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(mixed_sub_dir.c_str()) != INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(mixed_fresh_file.c_str()) != INVALID_FILE_ATTRIBUTES);
    const DWORD fresh_ro_attrs = GetFileAttributesW(fresh_ro.c_str());
    EXPECT_TRUE(fresh_ro_attrs != INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE((fresh_ro_attrs & FILE_ATTRIBUTE_READONLY) != 0);
    EXPECT_TRUE(GetFileAttributesW(unrelated_db.c_str()) != INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(fresh_log.c_str()) != INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(secret_file.c_str()) != INVALID_FILE_ATTRIBUTES);
}

TEST(CleanerDownloads, DeletesOnlyTopLevelMatchingOldInstallers) {
    SandboxDir sandbox(L"cleaner_downloads");
    const uint64_t now = get_current_filetime_100ns();
    const uint64_t age_60d = now - (60ULL * kTicksPerDay);
    const uint64_t age_30d_plus_1s = now - (30ULL * kTicksPerDay + kTicksPerSecond);
    const uint64_t age_exact_30d = now - (30ULL * kTicksPerDay);
    const uint64_t age_5d = now - (5ULL * kTicksPerDay);

    const std::wstring drive_c = join_path(sandbox.path(), L"DriveC");
    const std::wstring downloads_dir = join_path(drive_c, L"Downloads");

    const std::wstring old_exe = join_path(downloads_dir, L"old_setup.exe");
    const std::wstring boundary_msi = join_path(downloads_dir, L"boundary_50m.msi");
    const std::wstring exact_30d_exe = join_path(downloads_dir, L"exact30d.exe");
    const std::wstring new_exe = join_path(downloads_dir, L"new_setup.exe");
    const std::wstring small_exe = join_path(downloads_dir, L"small.exe");
    const std::wstring archive_zip = join_path(downloads_dir, L"archive.zip");
    const std::wstring nested_exe = join_path(downloads_dir, L"PortableApp\\big_tool.exe");
    const std::wstring empty_sub = join_path(downloads_dir, L"EmptySubdir");

    ASSERT_TRUE(create_sized_file(old_exe, 60ULL * kMiB, age_60d, true));
    ASSERT_TRUE(create_sized_file(boundary_msi, 50ULL * kMiB, age_30d_plus_1s, true));
    ASSERT_TRUE(create_sized_file(exact_30d_exe, 60ULL * kMiB, age_exact_30d, true));
    ASSERT_TRUE(create_sized_file(new_exe, 60ULL * kMiB, age_5d, true));
    ASSERT_TRUE(create_sized_file(small_exe, 1ULL * kMiB, age_60d, false));
    ASSERT_TRUE(create_sized_file(archive_zip, 60ULL * kMiB, age_60d, true));
    ASSERT_TRUE(create_sized_file(nested_exe, 60ULL * kMiB, age_60d, true));
    ASSERT_TRUE(create_directories_recursive(empty_sub));

    ScanConfig scan_cfg;
    scan_cfg.selected_drives = {L'C'};
    scan_cfg.drive_roots_override = {drive_c};
    scan_cfg.user_paths.downloads_dir = downloads_dir;
    scan_cfg.now_filetime_100ns = now;
    scan_cfg.recycle_query = [](wchar_t) -> uint64_t { return 0ULL; };

    std::vector<CleanupItem> items = scan_cleanup_targets(scan_cfg);
    CleanupItem* dl = nullptr;
    for (CleanupItem& item : items) {
        if (item.id == "downloads_installers_C") {
            dl = &item;
            break;
        }
    }
    ASSERT_TRUE(dl != nullptr);
    dl->checked = true;

    CleanHooks hooks;
    hooks.now_filetime_100ns = now;
    const CleanSummary summary = clean_selected_items({*dl}, hooks);

    EXPECT_EQ(summary.files_deleted, 2ULL);
    EXPECT_EQ(summary.files_skipped, 0ULL);
    EXPECT_EQ(summary.bytes_freed, 110ULL * kMiB);

    EXPECT_TRUE(GetFileAttributesW(old_exe.c_str()) == INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(boundary_msi.c_str()) == INVALID_FILE_ATTRIBUTES);

    EXPECT_TRUE(GetFileAttributesW(exact_30d_exe.c_str()) != INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(new_exe.c_str()) != INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(small_exe.c_str()) != INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(archive_zip.c_str()) != INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(nested_exe.c_str()) != INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(empty_sub.c_str()) != INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(downloads_dir.c_str()) != INVALID_FILE_ATTRIBUTES);
}

TEST(CleanerResilience, SkipsLockedFilesWithoutAbortingAndDeletesSiblings) {
    SandboxDir sandbox(L"cleaner_locked");
    const uint64_t now = get_current_filetime_100ns();
    const uint64_t stale_mtime = now - (5ULL * kTicksPerHour);

    const std::wstring temp_dir = join_path(sandbox.path(), L"Temp");
    const std::wstring locked_file = join_path(temp_dir, L"in_use.tmp");
    const std::wstring sibling_file = join_path(temp_dir, L"deletable.tmp");

    ASSERT_TRUE(create_sized_file(locked_file, 4096ULL, stale_mtime, false));
    ASSERT_TRUE(create_sized_file(sibling_file, 2048ULL, stale_mtime, false));

    HANDLE lock_handle = CreateFileW(
        locked_file.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        0,  // Exclusive: blocks deletion while open
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    ASSERT_TRUE(lock_handle != INVALID_HANDLE_VALUE);

    CleanupItem item;
    item.id = "user_temp_C";
    item.drive_letter = L'C';
    item.method = CleanMethod::delete_contents;
    item.checked = true;
    item.min_age_hours = 2ULL;
    item.target_paths = {temp_dir};

    CleanHooks hooks;
    hooks.now_filetime_100ns = now;
    const CleanSummary summary = clean_selected_items({item}, hooks);

    CloseHandle(lock_handle);

    EXPECT_EQ(summary.files_skipped, 1ULL);
    EXPECT_EQ(summary.files_deleted, 1ULL);
    EXPECT_EQ(summary.bytes_freed, 2048ULL);
    EXPECT_TRUE(GetFileAttributesW(sibling_file.c_str()) == INVALID_FILE_ATTRIBUTES);
    EXPECT_TRUE(GetFileAttributesW(locked_file.c_str()) != INVALID_FILE_ATTRIBUTES);
}

TEST(CleanerHooks, InvokesRecycleBinAndCleanmgrHooksCleanly) {
    std::vector<wchar_t> emptied_drives;
    int cleanmgr_calls = 0;

    CleanupItem rb_ok;
    rb_ok.id = "recycle_bin_D";
    rb_ok.drive_letter = L'D';
    rb_ok.method = CleanMethod::empty_recycle_bin;
    rb_ok.checked = true;
    rb_ok.size_bytes = 8192ULL;

    CleanupItem rb_fail;
    rb_fail.id = "recycle_bin_E";
    rb_fail.drive_letter = L'E';
    rb_fail.method = CleanMethod::empty_recycle_bin;
    rb_fail.checked = true;
    rb_fail.size_bytes = 4096ULL;

    CleanupItem cm_item;
    cm_item.id = "windows_old_C";
    cm_item.drive_letter = L'C';
    cm_item.method = CleanMethod::open_cleanmgr;
    cm_item.checked = true;
    cm_item.size_bytes = 50000ULL;

    CleanHooks hooks;
    hooks.empty_recycle = [&](wchar_t drive) -> bool {
        emptied_drives.push_back(drive);
        return drive == L'D';
    };
    hooks.launch_cleanmgr = [&]() -> bool {
        ++cleanmgr_calls;
        return true;
    };

    const CleanSummary summary = clean_selected_items({rb_ok, rb_fail, cm_item}, hooks);

    ASSERT_EQ(emptied_drives.size(), 2U);
    EXPECT_EQ(emptied_drives[0], L'D');
    EXPECT_EQ(emptied_drives[1], L'E');
    EXPECT_EQ(cleanmgr_calls, 1);
    EXPECT_EQ(summary.bytes_freed, 8192ULL);
    EXPECT_EQ(summary.files_deleted, 0ULL);
    EXPECT_EQ(summary.warnings.size(), 1U);

    // Boundary checks on empty_drive_recycle_bin without touching real populated drives
    EXPECT_FALSE(empty_drive_recycle_bin(L'\0'));
    EXPECT_FALSE(empty_drive_recycle_bin(L'1'));
    for (wchar_t ch = L'Z'; ch >= L'A'; --ch) {
        const std::wstring root = std::wstring(1, ch) + L":\\";
        if (GetDriveTypeW(root.c_str()) == DRIVE_NO_ROOT_DIR) {
            EXPECT_FALSE(empty_drive_recycle_bin(ch));
            break;
        }
    }
}

TEST(ScannerRecycleBin, SupportsGlobalRecycleBinAndAlwaysIncludeOption) {
    SandboxDir sandbox(L"recycle_bin_options");
    const uint64_t now = get_current_filetime_100ns();
    const wchar_t phys_drive = extract_drive_letter(sandbox.path());
    const wchar_t virt_c = (phys_drive == L'X') ? L'V' : L'X';
    const wchar_t virt_e = (phys_drive == L'Y') ? L'W' : L'Y';
    const std::wstring drive_c = join_path(sandbox.path(), L"DriveC");
    ASSERT_TRUE(create_directories_recursive(drive_c));

    // Case 1: Only C selected (0 B in C), but global Recycle Bin has 117,735,660 B (32 items) from another drive
    {
        ScanConfig cfg;
        cfg.selected_drives = {virt_c};
        cfg.drive_roots_override = {drive_c};
        cfg.now_filetime_100ns = now;
        cfg.always_include_recycle_bin = true;
        cfg.include_global_recycle_bin = true;
        cfg.recycle_info_query = [&](wchar_t d) -> RecycleBinInfo {
            if (d == L'*') {
                return {117735660ULL, 32ULL};
            }
            return {0ULL, 0ULL};
        };

        const std::vector<CleanupItem> items = scan_cleanup_targets(cfg);
        const CleanupItem* rb_all = find_item_by_id(items, "recycle_bin_ALL");
        ASSERT_TRUE(rb_all != nullptr);
        EXPECT_EQ(rb_all->drive_letter, L'*');
        EXPECT_EQ(rb_all->method, CleanMethod::empty_recycle_bin);
        EXPECT_EQ(rb_all->tier, SafetyTier::safe);
        EXPECT_TRUE(rb_all->checked);
        EXPECT_EQ(rb_all->size_bytes, 117735660ULL);
        EXPECT_EQ(rb_all->file_count, 32ULL);
        EXPECT_TRUE(find_item_by_id(items, std::string("recycle_bin_") + static_cast<char>(virt_c)) == nullptr);
    }

    // Case 2: Both C and E selected where E covers all 117,735,660 B -> no duplicate recycle_bin_ALL
    {
        const std::wstring drive_e = join_path(sandbox.path(), L"DriveE");
        ASSERT_TRUE(create_directories_recursive(drive_e));

        ScanConfig cfg;
        cfg.selected_drives = {virt_c, virt_e};
        cfg.drive_roots_override = {drive_c, drive_e};
        cfg.now_filetime_100ns = now;
        cfg.always_include_recycle_bin = true;
        cfg.include_global_recycle_bin = true;
        cfg.recycle_info_query = [&](wchar_t d) -> RecycleBinInfo {
            if (d == L'*' || d == virt_e) {
                return {117735660ULL, 32ULL};
            }
            return {0ULL, 0ULL};
        };

        const std::vector<CleanupItem> items = scan_cleanup_targets(cfg);
        EXPECT_TRUE(find_item_by_id(items, "recycle_bin_ALL") == nullptr);
        const CleanupItem* rb_e = find_item_by_id(items, std::string("recycle_bin_") + static_cast<char>(virt_e));
        ASSERT_TRUE(rb_e != nullptr);
        EXPECT_TRUE(rb_e->checked);
        EXPECT_EQ(rb_e->size_bytes, 117735660ULL);
        EXPECT_EQ(rb_e->file_count, 32ULL);
    }

    // Case 3: Entire system Recycle Bin is empty (0 B, 0 items), always_include_recycle_bin shows unchecked 0 B entry
    {
        ScanConfig cfg;
        cfg.selected_drives = {virt_c};
        cfg.drive_roots_override = {drive_c};
        cfg.now_filetime_100ns = now;
        cfg.always_include_recycle_bin = true;
        cfg.include_global_recycle_bin = true;
        cfg.recycle_info_query = [](wchar_t) -> RecycleBinInfo { return {0ULL, 0ULL}; };

        const std::vector<CleanupItem> items = scan_cleanup_targets(cfg);
        const CleanupItem* rb_c = find_item_by_id(items, std::string("recycle_bin_") + static_cast<char>(virt_c));
        ASSERT_TRUE(rb_c != nullptr);
        EXPECT_FALSE(rb_c->checked);
        EXPECT_EQ(rb_c->size_bytes, 0ULL);
        EXPECT_EQ(rb_c->file_count, 0ULL);
    }
}

TEST(CleanerSafety, RejectsDriveRootsAndBareSlashPaths) {
    EXPECT_TRUE(is_drive_root_path(L"\\"));
    EXPECT_TRUE(is_drive_root_path(L"/"));
    EXPECT_TRUE(is_drive_root_path(L"\\\\"));
    EXPECT_TRUE(is_drive_root_path(L"///"));
    EXPECT_TRUE(is_drive_root_path(L"C:\\"));
    EXPECT_TRUE(is_drive_root_path(L"c:"));
    EXPECT_TRUE(is_drive_root_path(L"\\\\?\\C:\\"));
    EXPECT_TRUE(is_drive_root_path(L"\\\\?\\c:"));

    EXPECT_FALSE(is_drive_root_path(L""));
    EXPECT_FALSE(is_drive_root_path(L"C:\\Temp"));
    EXPECT_FALSE(is_drive_root_path(L"C:\\Temp\\"));
    EXPECT_FALSE(is_drive_root_path(L"\\\\?\\C:\\Temp"));

    CleanupItem dangerous;
    dangerous.id = "dangerous_roots";
    dangerous.drive_letter = L'C';
    dangerous.method = CleanMethod::delete_contents;
    dangerous.checked = true;
    dangerous.target_paths = {L"\\", L"/", L"///", L"C:\\", L"D:", L"\\\\?\\C:\\"};

    const CleanSummary summary = clean_selected_items({dangerous}, CleanHooks{});
    EXPECT_EQ(summary.bytes_freed, 0ULL);
    EXPECT_EQ(summary.files_deleted, 0ULL);
    EXPECT_EQ(summary.files_skipped, 0ULL);
    EXPECT_TRUE(summary.warnings.empty());
}
