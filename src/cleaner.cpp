#include "cleaner.hpp"

#include <shellapi.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

constexpr uint64_t kTicksPerSecond = 10'000'000ULL;
constexpr uint64_t kTicksPerHour = 3600ULL * kTicksPerSecond;
constexpr uint64_t kInstallerMinBytes = 50ULL * 1024ULL * 1024ULL;
constexpr uint64_t kInstallerMinAgeHours = 24ULL * 30ULL;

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

struct PendingFileDelete {
    std::wstring path;
    DWORD attributes = 0;
    uint64_t size_bytes = 0;
};

struct DirFrame {
    std::wstring path;
    bool expanded = false;
    bool remove_after = false;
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

uint64_t current_filetime_100ns() noexcept {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | static_cast<uint64_t>(ft.dwLowDateTime);
}

uint64_t filetime_to_u64(FILETIME ft) noexcept {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | static_cast<uint64_t>(ft.dwLowDateTime);
}

uint64_t file_size_u64(DWORD high, DWORD low) noexcept {
    return (static_cast<uint64_t>(high) << 32) | static_cast<uint64_t>(low);
}

std::wstring normalize_slashes(std::wstring path) {
    for (wchar_t& ch : path) {
        if (ch == L'/') {
            ch = L'\\';
        }
    }
    return path;
}

std::wstring strip_trailing_slashes(std::wstring path) {
    path = normalize_slashes(std::move(path));
    while (path.size() > 3 && path.back() == L'\\') {
        path.pop_back();
    }
    if (path.size() == 2 && to_upper_ascii(path[0]) != L'\0' && path[1] == L':') {
        path.push_back(L'\\');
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

std::wstring_view basename_view(std::wstring_view path) noexcept {
    const std::size_t slash = path.find_last_of(L"\\/");
    return (slash == std::wstring_view::npos) ? path : path.substr(slash + 1);
}

std::wstring parent_directory(std::wstring_view path) {
    const std::size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring_view::npos) {
        return {};
    }
    if (slash == 2 && to_upper_ascii(path[0]) != L'\0' && path[1] == L':') {
        return std::wstring(path.substr(0, 3));
    }
    if (slash == 6 && path.starts_with(L"\\\\?\\") && to_upper_ascii(path[4]) != L'\0' && path[5] == L':') {
        return std::wstring(path.substr(0, 7));
    }
    if (slash == 0) {
        return {};
    }
    return std::wstring(path.substr(0, slash));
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
    std::wstring path = strip_trailing_slashes(std::wstring(raw_path));
    if (path.starts_with(L"\\\\?\\") && path.size() >= 6 && path[5] == L':') {
        path.erase(0, 4);
    }
    return lowercase_invariant(path);
}

std::wstring to_win32_clean_path(std::wstring path) {
    path = normalize_slashes(std::move(path));
    if (path.size() >= 248 && path.size() >= 3 && to_upper_ascii(path[0]) != L'\0' &&
        path[1] == L':' && path[2] == L'\\' && !path.starts_with(L"\\\\?\\")) {
        return L"\\\\?\\" + path;
    }
    return path;
}

bool is_not_found_error(DWORD err) noexcept {
    return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
}

bool is_safe_directory(const std::wstring& path) {
    if (path.empty()) {
        return false;
    }
    const DWORD attrs = GetFileAttributesW(to_win32_clean_path(path).c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || is_reparse_point(attrs)) {
        return false;
    }
    return (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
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

bool matches_allowed_extension(std::wstring_view filename,
                               const std::vector<std::wstring>& allowed_extensions) noexcept {
    if (allowed_extensions.empty()) {
        return true;
    }
    const std::wstring_view name = basename_view(filename);
    const std::size_t dot = name.rfind(L'.');
    if (dot == std::wstring_view::npos || dot == 0 || dot + 1 >= name.size()) {
        return false;
    }
    const std::wstring_view ext_with_dot = name.substr(dot);
    const std::wstring_view ext_without_dot = name.substr(dot + 1);
    for (const std::wstring& allowed : allowed_extensions) {
        if (!allowed.empty() && allowed.front() == L'.') {
            if (equals_ascii_ci(ext_with_dot, allowed)) {
                return true;
            }
        } else if (equals_ascii_ci(ext_without_dot, allowed)) {
            return true;
        }
    }
    return false;
}

bool uses_standard_installer_rule(const CleanupItem& item) noexcept {
    if (!item.top_level_only || item.min_file_bytes != kInstallerMinBytes ||
        item.min_age_hours != kInstallerMinAgeHours || item.allowed_extensions.size() != 4U) {
        return false;
    }
    constexpr std::array<std::wstring_view, 4> expected = {L".exe", L".msi", L".msix", L".iso"};
    for (std::wstring_view req : expected) {
        const bool found = std::any_of(item.allowed_extensions.begin(), item.allowed_extensions.end(),
                                       [req](const std::wstring& ext) { return equals_ascii_ci(ext, req); });
        if (!found) {
            return false;
        }
    }
    return true;
}

bool is_file_eligible(const CleanupItem& item,
                      std::wstring_view filename,
                      uint64_t file_bytes,
                      uint64_t file_mtime_100ns,
                      uint64_t now_100ns) {
    if (uses_standard_installer_rule(item)) {
        return is_old_installer_candidate(std::wstring(filename), file_bytes, file_mtime_100ns, now_100ns);
    }
    if (item.min_file_bytes > 0 && file_bytes < item.min_file_bytes) {
        return false;
    }
    if (!passes_age_filter(file_mtime_100ns, now_100ns, item.min_age_hours)) {
        return false;
    }
    return matches_allowed_extension(filename, item.allowed_extensions);
}

bool delete_single_file(const std::wstring& raw_path,
                        DWORD attributes,
                        uint64_t file_size,
                        CleanSummary& summary) {
    if (is_reparse_point(attributes) || (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return false;
    }

    const std::wstring win32_path = to_win32_clean_path(raw_path);
    const bool had_readonly = (attributes & FILE_ATTRIBUTE_READONLY) != 0;
    if (had_readonly) {
        const DWORD cleared = attributes & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY);
        if (SetFileAttributesW(win32_path.c_str(), cleared == 0 ? FILE_ATTRIBUTE_NORMAL : cleared) == 0) {
            if (!is_not_found_error(GetLastError())) {
                ++summary.files_skipped;
            }
            return false;
        }
    }

    if (DeleteFileW(win32_path.c_str()) != 0) {
        summary.bytes_freed += file_size;
        ++summary.files_deleted;
        return true;
    }

    const DWORD err = GetLastError();
    if (had_readonly && !is_not_found_error(err)) {
        SetFileAttributesW(win32_path.c_str(), attributes);
    }
    if (!is_not_found_error(err)) {
        ++summary.files_skipped;
    }
    return false;
}

void remove_empty_subdir(const std::wstring& dir_path) {
    if (dir_path.empty() || is_drive_root_path(dir_path)) {
        return;
    }
    const std::wstring win32_path = to_win32_clean_path(dir_path);
    const DWORD attrs = GetFileAttributesW(win32_path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || is_reparse_point(attrs) || (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return;
    }

    if (RemoveDirectoryW(win32_path.c_str()) != 0) {
        return;
    }

    if (GetLastError() == ERROR_ACCESS_DENIED && (attrs & FILE_ATTRIBUTE_READONLY) != 0) {
        const DWORD cleared = attrs & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY);
        if (SetFileAttributesW(win32_path.c_str(), cleared == 0 ? FILE_ATTRIBUTE_NORMAL : cleared) != 0) {
            if (RemoveDirectoryW(win32_path.c_str()) == 0) {
                SetFileAttributesW(win32_path.c_str(), attrs);
            }
        }
    }
}

bool enumerate_directory_entries(const CleanupItem& item,
                                 const std::wstring& dir_path,
                                 uint64_t now_100ns,
                                 bool collect_subdirs,
                                 std::vector<PendingFileDelete>& out_files,
                                 std::vector<std::wstring>& out_subdirs,
                                 CleanSummary& summary) {
    if (!is_safe_directory(dir_path)) {
        return false;
    }

    const std::wstring pattern = to_win32_clean_path(join_path(dir_path, L"*"));
    WIN32_FIND_DATAW data{};
    FindHandle find(FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &data,
                                     FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH));
    if (!find.valid()) {
        const DWORD err = GetLastError();
        if (err == ERROR_ACCESS_DENIED) {
            summary.warnings.push_back("Access denied: " + wide_to_utf8(dir_path));
        }
        return false;
    }

    do {
        const std::wstring_view name(data.cFileName);
        if (name == L"." || name == L".." || is_reparse_point(data.dwFileAttributes)) {
            continue;
        }
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            if (collect_subdirs) {
                out_subdirs.push_back(join_path(dir_path, name));
            }
            continue;
        }

        const uint64_t size = file_size_u64(data.nFileSizeHigh, data.nFileSizeLow);
        const uint64_t mtime = filetime_to_u64(data.ftLastWriteTime);
        if (is_file_eligible(item, name, size, mtime, now_100ns)) {
            out_files.push_back(PendingFileDelete{join_path(dir_path, name), data.dwFileAttributes, size});
        }
    } while (FindNextFileW(find.get(), &data) != 0);

    return true;
}

void clean_direct_file_target(const CleanupItem& item,
                              const std::wstring& file_path,
                              uint64_t now_100ns,
                              CleanSummary& summary) {
    const std::wstring parent = parent_directory(file_path);
    if (!parent.empty() && !is_drive_root_path(parent)) {
        if (!is_safe_directory(parent)) {
            return;
        }
    }

    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(to_win32_clean_path(file_path).c_str(), GetFileExInfoStandard, &fad) == 0) {
        if (!is_not_found_error(GetLastError())) {
            ++summary.files_skipped;
        }
        return;
    }
    if (is_reparse_point(fad.dwFileAttributes) || (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return;
    }

    const std::wstring_view name = basename_view(file_path);
    const uint64_t size = file_size_u64(fad.nFileSizeHigh, fad.nFileSizeLow);
    const uint64_t mtime = filetime_to_u64(fad.ftLastWriteTime);
    if (is_file_eligible(item, name, size, mtime, now_100ns)) {
        delete_single_file(file_path, fad.dwFileAttributes, size, summary);
    }
}

void clean_directory_target(const CleanupItem& item,
                            const std::wstring& root_dir,
                            uint64_t now_100ns,
                            CleanSummary& summary) {
    if (item.top_level_only) {
        std::vector<PendingFileDelete> files;
        std::vector<std::wstring> ignored_subdirs;
        if (!enumerate_directory_entries(item, root_dir, now_100ns, false, files, ignored_subdirs, summary)) {
            return;
        }
        for (const PendingFileDelete& f : files) {
            delete_single_file(f.path, f.attributes, f.size_bytes, summary);
        }
        return;
    }

    std::vector<DirFrame> stack;
    stack.push_back(DirFrame{root_dir, false, false});

    while (!stack.empty()) {
        DirFrame& top = stack.back();
        if (!top.expanded) {
            top.expanded = true;
            const std::wstring current_dir = top.path;
            std::vector<PendingFileDelete> files;
            std::vector<std::wstring> subdirs;
            if (!enumerate_directory_entries(item, current_dir, now_100ns, true, files, subdirs, summary)) {
                stack.pop_back();
                continue;
            }
            for (const PendingFileDelete& f : files) {
                delete_single_file(f.path, f.attributes, f.size_bytes, summary);
            }
            for (auto it = subdirs.rbegin(); it != subdirs.rend(); ++it) {
                stack.push_back(DirFrame{std::move(*it), false, true});
            }
        } else {
            DirFrame finished = std::move(top);
            stack.pop_back();
            if (finished.remove_after) {
                remove_empty_subdir(finished.path);
            }
        }
    }
}

void clean_delete_contents_item(const CleanupItem& item, uint64_t now_100ns, CleanSummary& summary) {
    std::unordered_set<std::wstring> seen_targets;
    for (const std::wstring& raw_path : item.target_paths) {
        if (raw_path.empty()) {
            continue;
        }
        const std::wstring clean_path = strip_trailing_slashes(raw_path);
        const std::wstring key = normalize_path_key(clean_path);
        if (key.empty() || !seen_targets.insert(key).second) {
            continue;
        }
        if (is_drive_root_path(clean_path)) {
            continue;
        }

        const DWORD attrs = GetFileAttributesW(to_win32_clean_path(clean_path).c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            const DWORD err = GetLastError();
            if (!is_not_found_error(err)) {
                summary.warnings.push_back("Cannot access target: " + wide_to_utf8(clean_path));
            }
            continue;
        }
        if (is_reparse_point(attrs)) {
            continue;
        }

        if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            clean_directory_target(item, clean_path, now_100ns, summary);
        } else {
            clean_direct_file_target(item, clean_path, now_100ns, summary);
        }
    }
}

std::wstring get_system_directory() {
    std::vector<wchar_t> buf(MAX_PATH + 1, L'\0');
    UINT len = GetSystemDirectoryW(buf.data(), static_cast<UINT>(buf.size()));
    if (len >= buf.size()) {
        buf.assign(static_cast<std::size_t>(len) + 1U, L'\0');
        len = GetSystemDirectoryW(buf.data(), static_cast<UINT>(buf.size()));
    }
    if (len == 0 || len >= buf.size()) {
        return {};
    }
    std::wstring dir(buf.data(), static_cast<std::size_t>(len));
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) {
        dir.pop_back();
    }
    return dir;
}

}  // namespace

bool is_drive_root_path(std::wstring_view path) noexcept {
    if (path.empty()) {
        return false;
    }
    const auto is_slash = [](wchar_t ch) noexcept { return ch == L'\\' || ch == L'/'; };
    if (std::all_of(path.begin(), path.end(), is_slash)) {
        return true;
    }
    if (path.starts_with(L"\\\\?\\") && path.size() >= 6 && path[5] == L':') {
        path.remove_prefix(4);
    }
    if (path.size() >= 2 && to_upper_ascii(path[0]) != L'\0' && path[1] == L':') {
        return std::all_of(path.begin() + 2, path.end(), is_slash);
    }
    return false;
}

bool empty_drive_recycle_bin(wchar_t drive_letter) {
    const ScopedThreadErrorMode suppress_dialogs(SEM_FAILCRITICALERRORS);
    if (drive_letter == L'*') {
        const HRESULT hr = SHEmptyRecycleBinW(
            nullptr,
            nullptr,
            SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
        return SUCCEEDED(hr) || hr == E_UNEXPECTED;
    }

    const wchar_t upper = to_upper_ascii(drive_letter);
    if (upper == L'\0') {
        return false;
    }

    std::wstring root(1, upper);
    root += L":\\";

    const UINT drive_type = GetDriveTypeW(root.c_str());
    if (drive_type == DRIVE_UNKNOWN || drive_type == DRIVE_NO_ROOT_DIR) {
        return false;
    }

    const HRESULT hr = SHEmptyRecycleBinW(
        nullptr,
        root.c_str(),
        SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);

    // Windows returns E_UNEXPECTED when the Recycle Bin on that drive is already empty.
    return SUCCEEDED(hr) || hr == E_UNEXPECTED;
}

bool launch_windows_cleanmgr() {
    const std::wstring sys_dir = get_system_directory();
    if (sys_dir.empty()) {
        return false;
    }
    const std::wstring exe_path = join_path(sys_dir, L"cleanmgr.exe");
    const DWORD attrs = GetFileAttributesW(exe_path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || is_reparse_point(attrs) || (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return false;
    }

    std::wstring cmdline = L"\"" + exe_path + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(
            exe_path.c_str(),
            cmdline.data(),
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            nullptr,
            &si,
            &pi) == 0) {
        return false;
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

CleanSummary clean_selected_items(
    const std::vector<CleanupItem>& items,
    const CleanHooks& hooks,
    const std::function<void(size_t index, size_t total, const CleanupItem&)>& on_step) {
    CleanSummary summary;
    std::size_t total_selected = 0;
    for (const CleanupItem& item : items) {
        if (item.checked) {
            ++total_selected;
        }
    }
    if (total_selected == 0) {
        return summary;
    }

    const uint64_t now_100ns = (hooks.now_filetime_100ns != 0) ? hooks.now_filetime_100ns : current_filetime_100ns();
    const RecycleEmptyFn empty_fn =
        hooks.empty_recycle ? hooks.empty_recycle : RecycleEmptyFn(empty_drive_recycle_bin);
    const LaunchCleanmgrFn cleanmgr_fn =
        hooks.launch_cleanmgr ? hooks.launch_cleanmgr : LaunchCleanmgrFn(launch_windows_cleanmgr);

    std::size_t step_index = 0;
    for (const CleanupItem& item : items) {
        if (!item.checked) {
            continue;
        }
        if (on_step) {
            on_step(step_index, total_selected, item);
        }
        ++step_index;

        switch (item.method) {
            case CleanMethod::delete_contents:
                clean_delete_contents_item(item, now_100ns, summary);
                break;

            case CleanMethod::empty_recycle_bin:
                if (empty_fn(item.drive_letter)) {
                    summary.bytes_freed += item.size_bytes;
                } else {
                    const wchar_t upper = to_upper_ascii(item.drive_letter);
                    const std::string drive_label =
                        (upper != L'\0') ? std::string(1, static_cast<char>(upper)) + ":" : "unknown";
                    summary.warnings.push_back("Failed to empty Recycle Bin on drive " + drive_label);
                }
                break;

            case CleanMethod::open_cleanmgr:
                if (!cleanmgr_fn()) {
                    summary.warnings.push_back("Failed to launch Windows Disk Cleanup (cleanmgr.exe).");
                }
                break;
        }
    }

    return summary;
}
