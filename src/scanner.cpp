#include "scanner.hpp"

#include <shellapi.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

constexpr uint64_t kTicksPerSecond = 10'000'000ULL;
constexpr uint64_t kTicksPerHour = 3600ULL * kTicksPerSecond;
constexpr uint64_t kTicksPerDay = 24ULL * kTicksPerHour;
constexpr uint64_t kInstallerMinBytes = 50ULL * 1024ULL * 1024ULL;
constexpr uint64_t kInstallerMinAgeTicks = 30ULL * kTicksPerDay;
constexpr uint64_t kLogsMinAgeHours = 24ULL * 7ULL;
constexpr uint64_t kTempMinAgeHours = 2ULL;

constexpr std::array<std::wstring_view, 6> kChromiumCacheDirs = {
    L"Cache",
    L"Code Cache",
    L"GPUCache",
    L"DawnGraphiteCache",
    L"DawnWebGPUCache",
    L"GrShaderCache",
};

constexpr std::array<std::wstring_view, 2> kFirefoxCacheDirs = {
    L"cache2",
    L"startupCache",
};

class FindHandle {
public:
    explicit FindHandle(HANDLE handle) noexcept : handle_(handle) {}
    ~FindHandle() {
        if (handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr) {
            FindClose(handle_);
        }
    }

    FindHandle(const FindHandle&) = delete;
    FindHandle& operator=(const FindHandle&) = delete;
    FindHandle(FindHandle&&) = delete;
    FindHandle& operator=(FindHandle&&) = delete;

    HANDLE get() const noexcept { return handle_; }
    bool valid() const noexcept { return handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr; }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

class ScopedThreadErrorMode {
public:
    explicit ScopedThreadErrorMode(DWORD extra_flags) noexcept {
        const DWORD current = GetThreadErrorMode();
        if (SetThreadErrorMode(current | extra_flags, &previous_mode_) != 0) {
            active_ = true;
        }
    }

    ~ScopedThreadErrorMode() {
        if (active_) {
            DWORD ignored = 0;
            SetThreadErrorMode(previous_mode_, &ignored);
        }
    }

    ScopedThreadErrorMode(const ScopedThreadErrorMode&) = delete;
    ScopedThreadErrorMode& operator=(const ScopedThreadErrorMode&) = delete;
    ScopedThreadErrorMode(ScopedThreadErrorMode&&) = delete;
    ScopedThreadErrorMode& operator=(ScopedThreadErrorMode&&) = delete;

private:
    DWORD previous_mode_ = 0;
    bool active_ = false;
};

struct DriveTarget {
    wchar_t letter = L'\0';
    std::wstring root;
    std::wstring norm_root_key;
};

struct DirScanStats {
    uint64_t size_bytes = 0;
    uint64_t file_count = 0;
};

struct ScanContext {
    const ScanConfig& config;
    const std::vector<DriveTarget>& drives;
    bool use_overrides = false;
    uint64_t now_100ns = 0;
    std::wstring host_pf86;
    const std::function<void(const std::string&)>& on_progress;
};

wchar_t to_upper_ascii(wchar_t ch) noexcept {
    if (ch >= L'A' && ch <= L'Z') {
        return ch;
    }
    if (ch >= L'a' && ch <= L'z') {
        return static_cast<wchar_t>(ch - L'a' + L'A');
    }
    return L'\0';
}

wchar_t to_lower_ascii(wchar_t ch) noexcept {
    if (ch >= L'A' && ch <= L'Z') {
        return static_cast<wchar_t>(ch - L'A' + L'a');
    }
    return ch;
}

bool equals_ascii_ci(std::wstring_view a, std::wstring_view b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (to_lower_ascii(a[i]) != to_lower_ascii(b[i])) {
            return false;
        }
    }
    return true;
}

bool starts_with_ascii_ci(std::wstring_view text, std::wstring_view prefix) noexcept {
    return text.size() >= prefix.size() && equals_ascii_ci(text.substr(0, prefix.size()), prefix);
}

bool ends_with_ascii_ci(std::wstring_view text, std::wstring_view suffix) noexcept {
    return text.size() >= suffix.size() &&
           equals_ascii_ci(text.substr(text.size() - suffix.size()), suffix);
}

uint64_t current_filetime_100ns() noexcept {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | static_cast<uint64_t>(ft.dwLowDateTime);
}

uint64_t filetime_to_u64(FILETIME ft) noexcept {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | static_cast<uint64_t>(ft.dwLowDateTime);
}

uint64_t file_size_u64(const WIN32_FIND_DATAW& data) noexcept {
    return (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | static_cast<uint64_t>(data.nFileSizeLow);
}

std::wstring strip_trailing_slashes(std::wstring path) {
    while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) {
        path.pop_back();
    }
    if (path.size() == 3 && to_upper_ascii(path[0]) != L'\0' && path[1] == L':' && path[2] == L'/') {
        path[2] = L'\\';
    }
    return path;
}

std::wstring join_path(std::wstring_view base, std::wstring_view rel) {
    if (base.empty()) {
        return std::wstring(rel);
    }
    if (rel.empty()) {
        return std::wstring(base);
    }
    std::wstring out(base);
    if (out.back() != L'\\' && out.back() != L'/') {
        out.push_back(L'\\');
    }
    while (!rel.empty() && (rel.front() == L'\\' || rel.front() == L'/')) {
        rel.remove_prefix(1);
    }
    out.append(rel);
    return out;
}

std::wstring lowercase_invariant(std::wstring_view input) {
    if (input.empty()) {
        return {};
    }
    if (input.size() <= static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        const int src_len = static_cast<int>(input.size());
        const int needed = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
                                         input.data(), src_len, nullptr, 0, nullptr, nullptr, 0);
        if (needed > 0) {
            std::wstring out(static_cast<std::size_t>(needed), L'\0');
            const int written = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE,
                                              input.data(), src_len, out.data(), needed, nullptr, nullptr, 0);
            if (written > 0) {
                out.resize(static_cast<std::size_t>(written));
                return out;
            }
        }
    }

    std::wstring out(input);
    for (wchar_t& ch : out) {
        ch = to_lower_ascii(ch);
    }
    return out;
}

std::wstring normalize_path_key(std::wstring_view raw_path) {
    std::wstring path(raw_path);
    for (wchar_t& ch : path) {
        if (ch == L'/') {
            ch = L'\\';
        }
    }
    if (path.starts_with(L"\\\\?\\") && path.size() >= 6 && path[5] == L':') {
        path.erase(0, 4);
    }
    path = strip_trailing_slashes(std::move(path));
    if (path.size() == 2 && to_upper_ascii(path[0]) != L'\0' && path[1] == L':') {
        path.push_back(L'\\');
    }
    return lowercase_invariant(path);
}

std::wstring to_win32_scan_path(std::wstring path) {
    for (wchar_t& ch : path) {
        if (ch == L'/') {
            ch = L'\\';
        }
    }
    if (path.size() >= 248 && path.size() >= 3 && to_upper_ascii(path[0]) != L'\0' &&
        path[1] == L':' && path[2] == L'\\' && !path.starts_with(L"\\\\?\\")) {
        return L"\\\\?\\" + path;
    }
    return path;
}

bool is_safe_directory(const std::wstring& path) {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = GetFileAttributesW(to_win32_scan_path(path).c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || is_reparse_point(attrs)) {
        return false;
    }
    return (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

std::wstring safe_subpath(const std::wstring& anchor, std::wstring_view rel) {
    if (!is_safe_directory(anchor)) {
        return {};
    }
    std::wstring current = strip_trailing_slashes(anchor);
    std::size_t pos = 0;
    while (pos < rel.size()) {
        while (pos < rel.size() && (rel[pos] == L'\\' || rel[pos] == L'/')) {
            ++pos;
        }
        if (pos >= rel.size()) {
            break;
        }
        const std::size_t next = rel.find_first_of(L"\\/", pos);
        const std::wstring_view segment =
            (next == std::wstring_view::npos) ? rel.substr(pos) : rel.substr(pos, next - pos);
        if (!segment.empty()) {
            current = join_path(current, segment);
            if (!is_safe_directory(current)) {
                return {};
            }
        }
        if (next == std::wstring_view::npos) {
            break;
        }
        pos = next + 1;
    }
    return current;
}

void append_safe_subpaths(const std::wstring& anchor,
                          std::initializer_list<std::wstring_view> rels,
                          std::vector<std::wstring>& out_dirs) {
    if (!is_safe_directory(anchor)) {
        return;
    }
    for (std::wstring_view rel : rels) {
        std::wstring path = safe_subpath(anchor, rel);
        if (!path.empty()) {
            out_dirs.push_back(std::move(path));
        }
    }
}

bool passes_age_filter(uint64_t file_mtime_100ns, uint64_t now_100ns, uint64_t min_age_hours) noexcept {
    if (min_age_hours == 0) {
        return true;
    }
    if (now_100ns <= file_mtime_100ns) {
        return false;
    }
    if (min_age_hours > std::numeric_limits<uint64_t>::max() / kTicksPerHour) {
        return false;
    }
    return (now_100ns - file_mtime_100ns) >= (min_age_hours * kTicksPerHour);
}

std::wstring get_env_var(const wchar_t* name) {
    const DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) {
        return {};
    }
    std::wstring buf(static_cast<std::size_t>(needed), L'\0');
    const DWORD written = GetEnvironmentVariableW(name, buf.data(), needed);
    if (written == 0 || written >= needed) {
        return {};
    }
    buf.resize(static_cast<std::size_t>(written));
    return strip_trailing_slashes(std::move(buf));
}

template <typename Callback>
void for_each_safe_entry(const std::wstring& dir, Callback&& on_entry) {
    if (!is_safe_directory(dir)) {
        return;
    }
    const std::wstring pattern = to_win32_scan_path(join_path(dir, L"*"));
    WIN32_FIND_DATAW data{};
    FindHandle find(FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                     FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH));
    if (!find.valid()) {
        return;
    }
    do {
        const std::wstring_view name(data.cFileName);
        if (name == L"." || name == L".." || is_reparse_point(data.dwFileAttributes)) {
            continue;
        }
        on_entry(name, data);
    } while (FindNextFileW(find.get(), &data) != 0);
}

template <typename FileCallback>
void walk_safe_files_recursive(const std::wstring& root_dir,
                               uint64_t min_age_hours,
                               uint64_t now_100ns,
                               FileCallback&& on_file) {
    if (!is_safe_directory(root_dir)) {
        return;
    }
    std::vector<std::wstring> stack;
    stack.push_back(root_dir);

    while (!stack.empty()) {
        const std::wstring dir = std::move(stack.back());
        stack.pop_back();

        for_each_safe_entry(dir, [&](std::wstring_view name, const WIN32_FIND_DATAW& data) {
            if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                stack.push_back(join_path(dir, name));
                return;
            }
            if (!passes_age_filter(filetime_to_u64(data.ftLastWriteTime), now_100ns, min_age_hours)) {
                return;
            }
            on_file(dir, name, file_size_u64(data));
        });
    }
}

DirScanStats scan_directory_recursive(const std::wstring& root_dir,
                                      uint64_t min_age_hours,
                                      uint64_t now_100ns) {
    DirScanStats stats;
    walk_safe_files_recursive(root_dir, min_age_hours, now_100ns,
                              [&](const std::wstring&, std::wstring_view, uint64_t size) {
                                  stats.size_bytes += size;
                                  ++stats.file_count;
                              });
    return stats;
}

DirScanStats collect_matching_logs_recursive(const std::wstring& root_dir,
                                             uint64_t min_age_hours,
                                             uint64_t now_100ns,
                                             std::vector<std::wstring>& out_files) {
    DirScanStats stats;
    walk_safe_files_recursive(root_dir, min_age_hours, now_100ns,
                              [&](const std::wstring& dir, std::wstring_view name, uint64_t size) {
                                  if (!ends_with_ascii_ci(name, L".log")) {
                                      return;
                                  }
                                  out_files.push_back(join_path(dir, name));
                                  stats.size_bytes += size;
                                  ++stats.file_count;
                              });
    return stats;
}

DirScanStats collect_explorer_cache_files(const std::wstring& explorer_dir,
                                          std::vector<std::wstring>& out_files) {
    DirScanStats stats;
    for_each_safe_entry(explorer_dir, [&](std::wstring_view name, const WIN32_FIND_DATAW& data) {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            return;
        }
        const bool match =
            (starts_with_ascii_ci(name, L"thumbcache_") || starts_with_ascii_ci(name, L"iconcache_")) &&
            ends_with_ascii_ci(name, L".db");
        if (!match) {
            return;
        }
        out_files.push_back(join_path(explorer_dir, name));
        stats.size_bytes += file_size_u64(data);
        ++stats.file_count;
    });
    return stats;
}

DirScanStats scan_old_installers(const std::wstring& downloads_dir, uint64_t now_100ns) {
    DirScanStats stats;
    for_each_safe_entry(downloads_dir, [&](std::wstring_view name, const WIN32_FIND_DATAW& data) {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            return;
        }
        const uint64_t size = file_size_u64(data);
        const uint64_t mtime = filetime_to_u64(data.ftLastWriteTime);
        if (!is_old_installer_candidate(std::wstring(name), size, mtime, now_100ns)) {
            return;
        }
        stats.size_bytes += size;
        ++stats.file_count;
    });
    return stats;
}

void collect_profile_cache_dirs(const std::wstring& root_dir,
                                std::span<const std::wstring_view> cache_names,
                                bool check_direct,
                                std::vector<std::wstring>& out_dirs) {
    if (!is_safe_directory(root_dir)) {
        return;
    }
    auto append_matching = [&](const std::wstring& parent) {
        for (std::wstring_view cache_name : cache_names) {
            std::wstring candidate = join_path(parent, cache_name);
            if (is_safe_directory(candidate)) {
                out_dirs.push_back(std::move(candidate));
            }
        }
    };

    if (check_direct) {
        append_matching(root_dir);
    }
    for_each_safe_entry(root_dir, [&](std::wstring_view name, const WIN32_FIND_DATAW& data) {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            append_matching(join_path(root_dir, name));
        }
    });
}

void scan_unique_directories(const std::vector<std::wstring>& candidates,
                           uint64_t min_age_hours,
                           uint64_t now_100ns,
                           const std::unordered_set<std::wstring>* exclude_keys,
                           std::unordered_set<std::wstring>* record_keys,
                           CleanupItem& item) {
    std::unordered_set<std::wstring> local_seen;
    for (const std::wstring& raw_path : candidates) {
        if (raw_path.empty()) {
            continue;
        }
        const std::wstring key = normalize_path_key(raw_path);
        if (key.empty() || !local_seen.insert(key).second) {
            continue;
        }
        if (exclude_keys != nullptr && exclude_keys->find(key) != exclude_keys->end()) {
            continue;
        }
        if (record_keys != nullptr) {
            record_keys->insert(key);
        }

        const DirScanStats stats = scan_directory_recursive(raw_path, min_age_hours, now_100ns);
        if (stats.size_bytes == 0) {
            continue;
        }
        item.size_bytes += stats.size_bytes;
        item.file_count += stats.file_count;
        item.target_paths.push_back(strip_trailing_slashes(raw_path));
    }
}

std::vector<DriveTarget> build_drive_targets(const ScanConfig& config, bool& out_use_overrides) {
    out_use_overrides = !config.drive_roots_override.empty() &&
                        config.drive_roots_override.size() == config.selected_drives.size();

    std::vector<DriveTarget> targets;
    targets.reserve(config.selected_drives.size());
    std::array<bool, 26> seen{};

    for (std::size_t i = 0; i < config.selected_drives.size(); ++i) {
        const wchar_t letter = to_upper_ascii(config.selected_drives[i]);
        if (letter == L'\0') {
            continue;
        }
        const std::size_t idx = static_cast<std::size_t>(letter - L'A');
        if (seen[idx]) {
            continue;
        }
        seen[idx] = true;

        std::wstring root = out_use_overrides
                                ? strip_trailing_slashes(config.drive_roots_override[i])
                                : (std::wstring(1, letter) + L":\\");
        if (root.empty()) {
            root = std::wstring(1, letter) + L":\\";
        }
        DriveTarget target;
        target.letter = letter;
        target.norm_root_key = normalize_path_key(root);
        target.root = std::move(root);
        targets.push_back(std::move(target));
    }
    return targets;
}

wchar_t resolve_logical_drive(std::wstring_view path,
                              const std::vector<DriveTarget>& targets,
                              bool use_overrides) {
    if (path.empty()) {
        return L'\0';
    }
    if (use_overrides) {
        const std::wstring norm_path = normalize_path_key(path);
        std::size_t best_len = 0;
        wchar_t best_letter = L'\0';
        for (const DriveTarget& target : targets) {
            const std::wstring& key = target.norm_root_key;
            if (key.empty() || norm_path.size() < key.size() || !norm_path.starts_with(key)) {
                continue;
            }
            const bool boundary_ok = (norm_path.size() == key.size()) ||
                                     (key.back() == L'\\') ||
                                     (norm_path[key.size()] == L'\\');
            if (boundary_ok && key.size() > best_len) {
                best_len = key.size();
                best_letter = target.letter;
            }
        }
        return best_letter;
    }
    return extract_drive_letter(std::wstring(path));
}

bool path_belongs_to_drive(const std::wstring& path, wchar_t drive_letter, const ScanContext& ctx) {
    return !path.empty() && resolve_logical_drive(path, ctx.drives, ctx.use_overrides) == drive_letter;
}

void emit_progress(const std::function<void(const std::string&)>& on_progress,
                   wchar_t drive_letter,
                   std::string_view label) {
    if (!on_progress) {
        return;
    }
    std::string message(1, static_cast<char>(drive_letter));
    message += ":\\ ";
    message.append(label);
    on_progress(message);
}

void append_if_non_empty(std::vector<CleanupItem>& out, CleanupItem&& item) {
    if (item.size_bytes > 0) {
        out.push_back(std::move(item));
    }
}

RecycleBinInfo query_drive_recycle_info(wchar_t letter, const ScanContext& ctx) {
    if (ctx.config.recycle_info_query) {
        return ctx.config.recycle_info_query(letter);
    }
    if (ctx.config.recycle_query) {
        if (letter == L'*') {
            return {};
        }
        return {ctx.config.recycle_query(letter), 0ULL};
    }
    return query_recycle_bin_info(letter);
}

CleanupItem make_recycle_bin_item(wchar_t drive_letter, const RecycleBinInfo& info, bool all_drives) {
    CleanupItem rb;
    if (all_drives) {
        rb.id = "recycle_bin_ALL";
        rb.drive_letter = L'*';
        rb.title_en = "Recycle Bin (All Drives)";
        rb.title_vi = "Th\xC3\xB9ng r\xC3\xA1" "c (T\xE1\xBA\xA5t c\xE1\xBA\xA3 \xE1\xBB\x95)";
        rb.desc_en = "Empty deleted files in the Recycle Bin across all drives on this PC.";
        rb.desc_vi = "D\xE1\xBB\x8Dn s\xE1\xBA\xA1" "ch to\xC3\xA0n b\xE1\xBB\x99 t\xE1\xBB\x87p \xC4\x91\xC3\xA3 x\xC3\xB3" "a trong Th\xC3\xB9ng r\xC3\xA1" "c tr\xC3\xAAn m\xE1\xBB\x8Di \xE1\xBB\x95 \xC4\x91\xC4\xA9" "a c\xE1\xBB\xA7" "a m\xC3\xA1y.";
    } else {
        rb.id = "recycle_bin_" + std::string(1, static_cast<char>(drive_letter));
        rb.drive_letter = drive_letter;
        rb.title_en = "Recycle Bin";
        rb.title_vi = "Th\xC3\xB9ng r\xC3\xA1" "c (Recycle Bin)";
        rb.desc_en = "Empty deleted files in the Recycle Bin on this drive.";
        rb.desc_vi = "D\xE1\xBB\x8Dn s\xE1\xBA\xA1" "ch c\xC3\xA1" "c t\xE1\xBB\x87p \xC4\x91\xC3\xA3 x\xC3\xB3" "a trong Th\xC3\xB9ng r\xC3\xA1" "c tr\xC3\xAAn \xE1\xBB\x95 \xC4\x91\xC4\xA9" "a n\xC3\xA0y.";
    }
    rb.tier = SafetyTier::safe;
    rb.method = CleanMethod::empty_recycle_bin;
    rb.checked = (info.bytes > 0 || info.item_count > 0);
    rb.size_bytes = info.bytes;
    rb.file_count = info.item_count;
    return rb;
}

RecycleBinInfo scan_recycle_bin_target(const DriveTarget& drive,
                                         const ScanContext& ctx,
                                         std::vector<CleanupItem>& items) {
    emit_progress(ctx.on_progress, drive.letter, "Recycle Bin");
    const RecycleBinInfo rb_info = query_drive_recycle_info(drive.letter, ctx);
    if (rb_info.bytes == 0 && rb_info.item_count == 0) {
        return rb_info;
    }
    items.push_back(make_recycle_bin_item(drive.letter, rb_info, false));
    return rb_info;
}

std::unordered_set<std::wstring> scan_user_temp_target(const DriveTarget& drive,
                                                       const ScanContext& ctx,
                                                       std::vector<CleanupItem>& items) {
    emit_progress(ctx.on_progress, drive.letter, "User Temp");
    std::unordered_set<std::wstring> user_temp_keys;
    std::vector<std::wstring> candidates;
    if (path_belongs_to_drive(ctx.config.user_paths.temp_dir, drive.letter, ctx)) {
        append_safe_subpaths(ctx.config.user_paths.temp_dir, {L""}, candidates);
    }
    if (path_belongs_to_drive(ctx.config.user_paths.local_appdata, drive.letter, ctx)) {
        append_safe_subpaths(ctx.config.user_paths.local_appdata, {L"Temp", L"CrashDumps"}, candidates);
    }

    CleanupItem item;
    item.id = "user_temp_" + std::string(1, static_cast<char>(drive.letter));
    item.drive_letter = drive.letter;
    item.title_en = "User Temp & Crash Dumps";
    item.title_vi = "Tệp tạm người dùng & Crash Dumps";
    item.desc_en = "Temporary user files and app crash dumps older than 2 hours.";
    item.desc_vi = "Tệp tạm của người dùng và tệp báo lỗi (CrashDumps) cũ hơn 2 giờ.";
    item.tier = SafetyTier::safe;
    item.method = CleanMethod::delete_contents;
    item.checked = true;
    item.min_age_hours = kTempMinAgeHours;

    scan_unique_directories(candidates, kTempMinAgeHours, ctx.now_100ns, nullptr, &user_temp_keys, item);
    append_if_non_empty(items, std::move(item));
    return user_temp_keys;
}

void scan_browser_cache_target(const DriveTarget& drive,
                               const ScanContext& ctx,
                               std::vector<CleanupItem>& items) {
    emit_progress(ctx.on_progress, drive.letter, "Browser Caches");
    if (!path_belongs_to_drive(ctx.config.user_paths.local_appdata, drive.letter, ctx)) {
        return;
    }

    const std::wstring& la = ctx.config.user_paths.local_appdata;
    std::vector<std::wstring> dirs;
    collect_profile_cache_dirs(safe_subpath(la, L"Google\\Chrome\\User Data"), kChromiumCacheDirs, false, dirs);
    collect_profile_cache_dirs(safe_subpath(la, L"Microsoft\\Edge\\User Data"), kChromiumCacheDirs, false, dirs);
    collect_profile_cache_dirs(safe_subpath(la, L"BraveSoftware\\Brave-Browser\\User Data"),
                               kChromiumCacheDirs, false, dirs);
    collect_profile_cache_dirs(safe_subpath(la, L"CocCoc\\Browser\\User Data"), kChromiumCacheDirs, false, dirs);
    collect_profile_cache_dirs(safe_subpath(la, L"Opera Software\\Opera Stable"), kChromiumCacheDirs, true, dirs);
    collect_profile_cache_dirs(safe_subpath(la, L"Mozilla\\Firefox\\Profiles"), kFirefoxCacheDirs, false, dirs);

    CleanupItem item;
    item.id = "browser_cache_" + std::string(1, static_cast<char>(drive.letter));
    item.drive_letter = drive.letter;
    item.title_en = "Browser Caches";
    item.title_vi = "Bộ nhớ đệm trình duyệt";
    item.desc_en = "Web browser cache folders only (preserves cookies, passwords, history, and sessions).";
    item.desc_vi = "Chỉ xóa bộ nhớ đệm trình duyệt (giữ nguyên cookie, mật khẩu, lịch sử và phiên đăng nhập).";
    item.tier = SafetyTier::safe;
    item.method = CleanMethod::delete_contents;
    item.checked = true;

    scan_unique_directories(dirs, 0, ctx.now_100ns, nullptr, nullptr, item);
    append_if_non_empty(items, std::move(item));
}

void scan_win_user_cache_target(const DriveTarget& drive,
                                const ScanContext& ctx,
                                std::vector<CleanupItem>& items) {
    emit_progress(ctx.on_progress, drive.letter, "Windows & GPU Caches");
    CleanupItem item;
    item.id = "win_user_cache_" + std::string(1, static_cast<char>(drive.letter));
    item.drive_letter = drive.letter;
    item.title_en = "Windows & GPU Shader Caches";
    item.title_vi = "Bộ nhớ đệm Windows & Shader GPU";
    item.desc_en = "Thumbnail/icon caches, DirectX/NVIDIA/AMD shader caches, and Windows Error Reporting.";
    item.desc_vi = "Bộ nhớ đệm ảnh thu nhỏ/biểu tượng, bộ nhớ đệm shader DirectX/NVIDIA/AMD và báo cáo lỗi Windows (WER).";
    item.tier = SafetyTier::safe;
    item.method = CleanMethod::delete_contents;
    item.checked = true;

    std::vector<std::wstring> dirs;
    if (path_belongs_to_drive(ctx.config.user_paths.local_appdata, drive.letter, ctx)) {
        const std::wstring& la = ctx.config.user_paths.local_appdata;
        std::vector<std::wstring> explorer_files;
        const std::wstring explorer_dir = safe_subpath(la, L"Microsoft\\Windows\\Explorer");
        const DirScanStats explorer_stats = collect_explorer_cache_files(explorer_dir, explorer_files);
        if (explorer_stats.size_bytes > 0) {
            item.size_bytes += explorer_stats.size_bytes;
            item.file_count += explorer_stats.file_count;
            item.target_paths.insert(item.target_paths.end(), explorer_files.begin(), explorer_files.end());
        }
        append_safe_subpaths(la, {L"D3DSCache", L"NVIDIA\\DXCache", L"NVIDIA\\GLCache", L"AMD\\DxCache"}, dirs);
    }

    if (path_belongs_to_drive(ctx.config.user_paths.program_data, drive.letter, ctx)) {
        append_safe_subpaths(ctx.config.user_paths.program_data, {L"Microsoft\\Windows\\WER"}, dirs);
    } else if (ctx.use_overrides && ctx.config.user_paths.program_data.empty()) {
        append_safe_subpaths(drive.root, {L"ProgramData\\Microsoft\\Windows\\WER"}, dirs);
    }

    scan_unique_directories(dirs, 0, ctx.now_100ns, nullptr, nullptr, item);
    append_if_non_empty(items, std::move(item));
}

void scan_windows_system_targets(const DriveTarget& drive,
                                 const ScanContext& ctx,
                                 std::vector<CleanupItem>& items) {
    std::wstring win_dir;
    if (!ctx.config.user_paths.windows_dir.empty()) {
        if (path_belongs_to_drive(ctx.config.user_paths.windows_dir, drive.letter, ctx)) {
            win_dir = safe_subpath(ctx.config.user_paths.windows_dir, L"");
        }
    } else if (ctx.use_overrides) {
        win_dir = safe_subpath(drive.root, L"Windows");
    }
    if (win_dir.empty()) {
        return;
    }

    const std::string suffix(1, static_cast<char>(drive.letter));

    emit_progress(ctx.on_progress, drive.letter, "Windows System Temp & Logs");
    {
        CleanupItem sys_temp;
        sys_temp.id = "win_sys_temp_" + suffix;
        sys_temp.drive_letter = drive.letter;
        sys_temp.title_en = "Windows System Temp & Old Logs";
        sys_temp.title_vi = "Tệp tạm hệ thống Windows & Nhật ký cũ";
        sys_temp.desc_en = "Windows temporary files (>2h) and system log files older than 7 days (requires Admin).";
        sys_temp.desc_vi = "Tệp tạm Windows (>2 giờ) và tệp nhật ký (.log) cũ hơn 7 ngày (cần quyền Admin).";
        sys_temp.tier = SafetyTier::safe;
        sys_temp.method = CleanMethod::delete_contents;
        sys_temp.requires_admin = true;
        sys_temp.checked = true;
        sys_temp.min_age_hours = kTempMinAgeHours;

        std::vector<std::wstring> dirs;
        append_safe_subpaths(win_dir, {L"Temp"}, dirs);
        scan_unique_directories(dirs, kTempMinAgeHours, ctx.now_100ns, nullptr, nullptr, sys_temp);

        // Emit explicit matched *.log file paths (>= 7d) so cleaner never removes fresh/non-.log files.
        std::vector<std::wstring> old_logs;
        const std::wstring logs_dir = safe_subpath(win_dir, L"Logs");
        const DirScanStats log_stats =
            collect_matching_logs_recursive(logs_dir, kLogsMinAgeHours, ctx.now_100ns, old_logs);
        if (log_stats.size_bytes > 0) {
            sys_temp.size_bytes += log_stats.size_bytes;
            sys_temp.file_count += log_stats.file_count;
            sys_temp.target_paths.insert(sys_temp.target_paths.end(), old_logs.begin(), old_logs.end());
        }
        append_if_non_empty(items, std::move(sys_temp));
    }

    emit_progress(ctx.on_progress, drive.letter, "Windows Update Cache");
    {
        CleanupItem wu;
        wu.id = "win_update_cache_" + suffix;
        wu.drive_letter = drive.letter;
        wu.title_en = "Windows Update Download Cache";
        wu.title_vi = "Bộ nhớ đệm tải về Windows Update";
        wu.desc_en = "Downloaded Windows Update installer cache (requires Admin; safe to re-download).";
        wu.desc_vi = "Bộ nhớ đệm tệp cài đặt Windows Update đã tải (cần quyền Admin; an toàn để xóa).";
        wu.tier = SafetyTier::safe;
        wu.method = CleanMethod::delete_contents;
        wu.requires_admin = true;
        wu.checked = true;

        std::vector<std::wstring> dirs;
        append_safe_subpaths(win_dir, {L"SoftwareDistribution\\Download"}, dirs);
        scan_unique_directories(dirs, 0, ctx.now_100ns, nullptr, nullptr, wu);
        append_if_non_empty(items, std::move(wu));
    }
}

void scan_app_cache_target(const DriveTarget& drive,
                           const ScanContext& ctx,
                           std::vector<CleanupItem>& items) {
    emit_progress(ctx.on_progress, drive.letter, "App Caches");
    std::vector<std::wstring> dirs;

    if (path_belongs_to_drive(ctx.config.user_paths.roaming_appdata, drive.letter, ctx)) {
        append_safe_subpaths(
            ctx.config.user_paths.roaming_appdata,
            {L"discord\\Cache", L"discord\\Code Cache", L"discord\\GPUCache",
             L"Code\\Cache", L"Code\\CachedData", L"Code\\CachedExtensions"},
            dirs);
    }
    if (path_belongs_to_drive(ctx.config.user_paths.local_appdata, drive.letter, ctx)) {
        append_safe_subpaths(
            ctx.config.user_paths.local_appdata,
            {L"Spotify\\Storage", L"Spotify\\Data", L"Steam\\htmlcache", L"Steam\\appcache\\httpcache"},
            dirs);
    }

    append_safe_subpaths(
        drive.root,
        {L"Program Files (x86)\\Steam\\htmlcache", L"Program Files (x86)\\Steam\\appcache\\httpcache"},
        dirs);

    if (path_belongs_to_drive(ctx.host_pf86, drive.letter, ctx)) {
        append_safe_subpaths(ctx.host_pf86, {L"Steam\\htmlcache", L"Steam\\appcache\\httpcache"}, dirs);
    }

    CleanupItem item;
    item.id = "app_cache_" + std::string(1, static_cast<char>(drive.letter));
    item.drive_letter = drive.letter;
    item.title_en = "Common App Caches";
    item.title_vi = "Bộ nhớ đệm ứng dụng phổ biến";
    item.desc_en = "Cache-only folders for Discord, Spotify, Steam (excluding downloads), and VS Code.";
    item.desc_vi = "Thư mục cache của Discord, Spotify, Steam (trừ game đang tải) và VS Code.";
    item.tier = SafetyTier::safe;
    item.method = CleanMethod::delete_contents;
    item.checked = true;

    scan_unique_directories(dirs, 0, ctx.now_100ns, nullptr, nullptr, item);
    append_if_non_empty(items, std::move(item));
}

void scan_drive_root_temp_target(const DriveTarget& drive,
                                 const ScanContext& ctx,
                                 const std::unordered_set<std::wstring>& user_temp_keys,
                                 std::vector<CleanupItem>& items) {
    emit_progress(ctx.on_progress, drive.letter, "Drive Root Temp");
    std::vector<std::wstring> dirs;
    append_safe_subpaths(drive.root, {L"Temp", L"tmp"}, dirs);

    CleanupItem item;
    item.id = "drive_root_temp_" + std::string(1, static_cast<char>(drive.letter));
    item.drive_letter = drive.letter;
    item.title_en = "Drive Root Temp";
    item.title_vi = "Thư mục Temp gốc ổ đĩa";
    item.desc_en = "Files older than 2 hours in root Temp / tmp folders on this drive.";
    item.desc_vi = "Các tệp cũ hơn 2 giờ trong thư mục Temp / tmp ở gốc ổ đĩa này.";
    item.tier = SafetyTier::safe;
    item.method = CleanMethod::delete_contents;
    item.checked = true;
    item.min_age_hours = kTempMinAgeHours;

    scan_unique_directories(dirs, kTempMinAgeHours, ctx.now_100ns, &user_temp_keys, nullptr, item);
    append_if_non_empty(items, std::move(item));
}

void scan_downloads_installers_target(const DriveTarget& drive,
                                      const ScanContext& ctx,
                                      std::vector<CleanupItem>& items) {
    emit_progress(ctx.on_progress, drive.letter, "Downloads Old Installers");
    if (!path_belongs_to_drive(ctx.config.user_paths.downloads_dir, drive.letter, ctx)) {
        return;
    }

    const std::wstring dl_dir = safe_subpath(ctx.config.user_paths.downloads_dir, L"");
    if (dl_dir.empty()) {
        return;
    }

    const DirScanStats stats = scan_old_installers(dl_dir, ctx.now_100ns);
    if (stats.size_bytes == 0) {
        return;
    }

    CleanupItem item;
    item.id = "downloads_installers_" + std::string(1, static_cast<char>(drive.letter));
    item.drive_letter = drive.letter;
    item.title_en = "Old Installers in Downloads";
    item.title_vi = "Tệp cài đặt cũ trong Downloads";
    item.desc_en = "Top-level .exe/.msi/.msix/.iso files in Downloads >= 50 MB and older than 30 days.";
    item.desc_vi = "Tệp cài đặt (.exe/.msi/.msix/.iso) >= 50 MB và cũ hơn 30 ngày ở thư mục gốc Downloads.";
    item.tier = SafetyTier::review;
    item.method = CleanMethod::delete_contents;
    item.checked = false;
    item.size_bytes = stats.size_bytes;
    item.file_count = stats.file_count;
    item.target_paths.push_back(dl_dir);
    item.top_level_only = true;
    item.min_age_hours = 24ULL * 30ULL;
    item.min_file_bytes = kInstallerMinBytes;
    item.allowed_extensions = {L".exe", L".msi", L".msix", L".iso"};
    items.push_back(std::move(item));
}

void scan_dev_pkg_cache_target(const DriveTarget& drive,
                               const ScanContext& ctx,
                               std::vector<CleanupItem>& items) {
    emit_progress(ctx.on_progress, drive.letter, "Package Manager Caches");
    std::vector<std::wstring> dirs;
    if (path_belongs_to_drive(ctx.config.user_paths.local_appdata, drive.letter, ctx)) {
        append_safe_subpaths(
            ctx.config.user_paths.local_appdata,
            {L"pip\\cache", L"npm-cache", L"Yarn\\Cache"},
            dirs);
    }
    if (path_belongs_to_drive(ctx.config.user_paths.roaming_appdata, drive.letter, ctx)) {
        append_safe_subpaths(ctx.config.user_paths.roaming_appdata, {L"npm-cache"}, dirs);
    }

    CleanupItem item;
    item.id = "dev_pkg_cache_" + std::string(1, static_cast<char>(drive.letter));
    item.drive_letter = drive.letter;
    item.title_en = "Developer Package Caches";
    item.title_vi = "Bộ nhớ đệm trình quản lý gói (pip/npm/Yarn)";
    item.desc_en = "Cached packages from pip, npm, and Yarn (safe to clear, may slow next install).";
    item.desc_vi = "Bộ nhớ đệm gói tải về của pip, npm và Yarn (xóa an toàn, lần cài sau sẽ tải lại).";
    item.tier = SafetyTier::review;
    item.method = CleanMethod::delete_contents;
    item.checked = false;

    scan_unique_directories(dirs, 0, ctx.now_100ns, nullptr, nullptr, item);
    append_if_non_empty(items, std::move(item));
}

void scan_windows_old_target(const DriveTarget& drive,
                             const ScanContext& ctx,
                             std::vector<CleanupItem>& items) {
    emit_progress(ctx.on_progress, drive.letter, "Windows.old");
    const std::wstring windows_old_path = safe_subpath(drive.root, L"Windows.old");
    if (windows_old_path.empty()) {
        return;
    }
    const DirScanStats stats = scan_directory_recursive(windows_old_path, 0, ctx.now_100ns);
    if (stats.size_bytes == 0) {
        return;
    }

    CleanupItem item;
    item.id = "windows_old_" + std::string(1, static_cast<char>(drive.letter));
    item.drive_letter = drive.letter;
    item.title_en = "Previous Windows Installation (Windows.old)";
    item.title_vi = "Phiên bản Windows cũ (Windows.old)";
    item.desc_en = "Detected Windows.old folder. Use Windows Disk Cleanup (cleanmgr.exe) to remove it safely.";
    item.desc_vi = "Phát hiện thư mục Windows.old. Hãy dùng Công cụ Dọn dẹp Windows (cleanmgr.exe) để xóa an toàn.";
    item.tier = SafetyTier::info_only;
    item.method = CleanMethod::open_cleanmgr;
    item.checked = false;
    item.size_bytes = stats.size_bytes;
    item.file_count = stats.file_count;
    item.target_paths.push_back(windows_old_path);
    items.push_back(std::move(item));
}

}  // namespace

RecycleBinInfo query_recycle_bin_info(wchar_t drive_letter) {
    const ScopedThreadErrorMode suppress_dialogs(SEM_FAILCRITICALERRORS);
    SHQUERYRBINFO info{};
    info.cbSize = sizeof(SHQUERYRBINFO);

    HRESULT hr = E_FAIL;
    if (drive_letter == L'*') {
        hr = SHQueryRecycleBinW(nullptr, &info);
    } else {
        const wchar_t upper = to_upper_ascii(drive_letter);
        if (upper == L'\0') {
            return {};
        }
        std::wstring root(1, upper);
        root += L":\\";
        hr = SHQueryRecycleBinW(root.c_str(), &info);
    }

    if (FAILED(hr)) {
        return {};
    }
    RecycleBinInfo result;
    result.bytes = (info.i64Size > 0) ? static_cast<uint64_t>(info.i64Size) : 0ULL;
    result.item_count = (info.i64NumItems > 0) ? static_cast<uint64_t>(info.i64NumItems) : 0ULL;
    return result;
}

uint64_t query_recycle_bin_bytes(wchar_t drive_letter) {
    if (drive_letter == L'*') {
        return 0ULL;
    }
    return query_recycle_bin_info(drive_letter).bytes;
}

bool is_old_installer_candidate(const std::wstring& filename,
                                uint64_t file_bytes,
                                uint64_t file_mtime_100ns,
                                uint64_t now_100ns) {
    if (filename.empty() || file_bytes < kInstallerMinBytes) {
        return false;
    }
    if (now_100ns <= file_mtime_100ns || (now_100ns - file_mtime_100ns) <= kInstallerMinAgeTicks) {
        return false;
    }

    std::wstring_view sv(filename);
    const std::size_t slash = sv.find_last_of(L"\\/");
    if (slash != std::wstring_view::npos) {
        sv.remove_prefix(slash + 1);
    }
    const std::size_t dot = sv.rfind(L'.');
    if (dot == std::wstring_view::npos || dot == 0 || dot + 1 >= sv.size()) {
        return false;
    }

    constexpr std::array<std::wstring_view, 4> extensions = {L".exe", L".msi", L".msix", L".iso"};
    const std::wstring_view ext = sv.substr(dot);
    return std::any_of(extensions.begin(), extensions.end(),
                       [ext](std::wstring_view allowed) { return equals_ascii_ci(ext, allowed); });
}

std::vector<CleanupItem> scan_cleanup_targets(
    const ScanConfig& config,
    const std::function<void(const std::string&)>& on_progress) {
    bool use_overrides = false;
    const std::vector<DriveTarget> drives = build_drive_targets(config, use_overrides);
    if (drives.empty()) {
        return {};
    }

    const ScanContext ctx{
        config,
        drives,
        use_overrides,
        (config.now_filetime_100ns != 0) ? config.now_filetime_100ns : current_filetime_100ns(),
        use_overrides ? std::wstring{} : get_env_var(L"ProgramFiles(x86)"),
        on_progress,
    };

    std::vector<CleanupItem> items;
    uint64_t selected_rb_bytes = 0ULL;
    uint64_t selected_rb_items = 0ULL;

    for (const DriveTarget& drive : drives) {
        const RecycleBinInfo rb_info = scan_recycle_bin_target(drive, ctx, items);
        selected_rb_bytes += rb_info.bytes;
        selected_rb_items += rb_info.item_count;
        const std::unordered_set<std::wstring> user_temp_keys = scan_user_temp_target(drive, ctx, items);
        scan_browser_cache_target(drive, ctx, items);
        scan_win_user_cache_target(drive, ctx, items);
        scan_windows_system_targets(drive, ctx, items);
        scan_app_cache_target(drive, ctx, items);
        scan_drive_root_temp_target(drive, ctx, user_temp_keys, items);
        scan_downloads_installers_target(drive, ctx, items);
        scan_dev_pkg_cache_target(drive, ctx, items);
        scan_windows_old_target(drive, ctx, items);
    }

    bool added_global_rb = false;
    if (config.include_global_recycle_bin) {
        const RecycleBinInfo global_rb = query_drive_recycle_info(L'*', ctx);
        const uint64_t extra_bytes = (global_rb.bytes > selected_rb_bytes) ? (global_rb.bytes - selected_rb_bytes) : 0ULL;
        const uint64_t extra_items =
            (global_rb.item_count > selected_rb_items) ? (global_rb.item_count - selected_rb_items) : 0ULL;
        if (extra_bytes > 0 || extra_items > 0) {
            items.insert(items.begin(), make_recycle_bin_item(L'*', {extra_bytes, extra_items}, true));
            added_global_rb = true;
        }
    }

    if (config.always_include_recycle_bin && !added_global_rb && selected_rb_bytes == 0 && selected_rb_items == 0) {
        items.insert(items.begin(), make_recycle_bin_item(drives[0].letter, {0ULL, 0ULL}, false));
    }

    return items;
}
