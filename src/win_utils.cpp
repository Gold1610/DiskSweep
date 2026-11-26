#include "win_utils.hpp"

#include <knownfolders.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

struct CoTaskMemDeleter {
    void operator()(PWSTR ptr) const noexcept {
        if (ptr != nullptr) {
            CoTaskMemFree(ptr);
        }
    }
};

struct HandleCloser {
    void operator()(HANDLE handle) const noexcept {
        if (handle != nullptr && handle != INVALID_HANDLE_VALUE) {
            CloseHandle(handle);
        }
    }
};

using UniqueCoTaskStr = std::unique_ptr<wchar_t, CoTaskMemDeleter>;
using UniqueHandle = std::unique_ptr<void, HandleCloser>;

class ScopedComInit {
public:
    explicit ScopedComInit(DWORD coinit) noexcept
        : hr_(CoInitializeEx(nullptr, coinit)) {}

    ~ScopedComInit() {
        if (hr_ == S_OK || hr_ == S_FALSE) {
            CoUninitialize();
        }
    }

    ScopedComInit(const ScopedComInit&) = delete;
    ScopedComInit& operator=(const ScopedComInit&) = delete;
    ScopedComInit(ScopedComInit&&) = delete;
    ScopedComInit& operator=(ScopedComInit&&) = delete;

private:
    HRESULT hr_ = E_FAIL;
};

wchar_t to_upper_ascii_letter(wchar_t ch) noexcept {
    if (ch >= L'A' && ch <= L'Z') {
        return ch;
    }
    if (ch >= L'a' && ch <= L'z') {
        return static_cast<wchar_t>(ch - L'a' + L'A');
    }
    return L'\0';
}

wchar_t parse_drive_token(std::wstring_view token) noexcept {
    while (!token.empty() && (token.front() == L' ' || token.front() == L'\t')) {
        token.remove_prefix(1);
    }
    while (!token.empty() && (token.back() == L' ' || token.back() == L'\t')) {
        token.remove_suffix(1);
    }
    if (token.empty()) {
        return L'\0';
    }
    if (token.size() == 1 ||
        (token.size() == 2 && token[1] == L':') ||
        (token.size() == 3 && token[1] == L':' && (token[2] == L'\\' || token[2] == L'/'))) {
        return to_upper_ascii_letter(token[0]);
    }
    return L'\0';
}

std::wstring strip_trailing_slashes(std::wstring path) {
    while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) {
        path.pop_back();
    }
    return path;
}

template <typename FallbackFn>
std::wstring resolve_path_with_override(const std::wstring& override_path, FallbackFn&& fallback) {
    if (!override_path.empty()) {
        return strip_trailing_slashes(override_path);
    }
    return fallback();
}

std::wstring get_known_folder_path(REFKNOWNFOLDERID folder_id) {
    PWSTR raw_path = nullptr;
    if (FAILED(SHGetKnownFolderPath(folder_id, 0, nullptr, &raw_path)) || raw_path == nullptr) {
        return {};
    }
    UniqueCoTaskStr guard(raw_path);
    return strip_trailing_slashes(std::wstring(raw_path));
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

std::wstring get_win_temp_dir() {
    std::wstring env_temp = get_env_var(L"TEMP");
    if (!env_temp.empty()) {
        return env_temp;
    }
    std::wstring env_tmp = get_env_var(L"TMP");
    if (!env_tmp.empty()) {
        return env_tmp;
    }
    std::vector<wchar_t> buf(512, L'\0');
    DWORD len = GetTempPathW(static_cast<DWORD>(buf.size()), buf.data());
    if (len > buf.size()) {
        buf.assign(static_cast<std::size_t>(len), L'\0');
        len = GetTempPathW(static_cast<DWORD>(buf.size()), buf.data());
    }
    if (len == 0 || len >= buf.size()) {
        return {};
    }
    return strip_trailing_slashes(std::wstring(buf.data(), static_cast<std::size_t>(len)));
}

std::wstring get_win_directory() {
    std::wstring known = get_known_folder_path(FOLDERID_Windows);
    if (!known.empty()) {
        return known;
    }
    std::vector<wchar_t> buf(MAX_PATH + 1, L'\0');
    UINT len = GetWindowsDirectoryW(buf.data(), static_cast<UINT>(buf.size()));
    if (len >= buf.size()) {
        buf.assign(static_cast<std::size_t>(len) + 1U, L'\0');
        len = GetWindowsDirectoryW(buf.data(), static_cast<UINT>(buf.size()));
    }
    if (len > 0 && len < buf.size()) {
        return strip_trailing_slashes(std::wstring(buf.data(), static_cast<std::size_t>(len)));
    }
    return get_env_var(L"SystemRoot");
}

std::wstring get_current_exe_path(DWORD& out_error) {
    std::vector<wchar_t> buf(512, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            out_error = GetLastError();
            return {};
        }
        if (len < buf.size()) {
            out_error = ERROR_SUCCESS;
            return std::wstring(buf.data(), static_cast<std::size_t>(len));
        }
        if (buf.size() >= 32768U) {
            out_error = ERROR_INSUFFICIENT_BUFFER;
            return {};
        }
        buf.resize(buf.size() * 2U, L'\0');
    }
}

std::vector<std::wstring> split_csv(std::wstring_view value) {
    std::vector<std::wstring> tokens;
    std::size_t start = 0;
    while (start <= value.size()) {
        const std::size_t comma = value.find(L',', start);
        const std::wstring_view part =
            (comma == std::wstring_view::npos) ? value.substr(start) : value.substr(start, comma - start);
        if (!part.empty()) {
            tokens.emplace_back(part);
        }
        if (comma == std::wstring_view::npos) {
            break;
        }
        start = comma + 1;
    }
    return tokens;
}

bool consume_prefixed_value(std::wstring_view arg, std::wstring_view prefix, std::wstring_view& out_value) {
    if (!arg.starts_with(prefix)) {
        return false;
    }
    out_value = arg.substr(prefix.size());
    return true;
}

void append_quoted_arg(std::wstring& cmdline, std::wstring_view arg) {
    if (!cmdline.empty()) {
        cmdline.push_back(L' ');
    }
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring_view::npos) {
        cmdline.append(arg);
        return;
    }

    cmdline.push_back(L'"');
    for (std::size_t i = 0; i < arg.size(); ++i) {
        std::size_t num_backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') {
            ++num_backslashes;
            ++i;
        }
        if (i == arg.size()) {
            cmdline.append(num_backslashes * 2U, L'\\');
            break;
        }
        if (arg[i] == L'"') {
            cmdline.append(num_backslashes * 2U + 1U, L'\\');
            cmdline.push_back(L'"');
        } else {
            cmdline.append(num_backslashes, L'\\');
            cmdline.push_back(arg[i]);
        }
    }
    cmdline.push_back(L'"');
}

}  // namespace

std::string wide_to_utf8(std::wstring_view wide) {
    if (wide.empty()) {
        return {};
    }
    if (wide.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return {};
    }
    const int src_len = static_cast<int>(wide.size());
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), src_len, nullptr, 0, nullptr, nullptr);
    if (needed <= 0) {
        return {};
    }
    std::string utf8(static_cast<std::size_t>(needed), '\0');
    const int written =
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), src_len, utf8.data(), needed, nullptr, nullptr);
    if (written <= 0) {
        return {};
    }
    utf8.resize(static_cast<std::size_t>(written));
    return utf8;
}

std::wstring utf8_to_wide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    if (utf8.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return {};
    }
    const int src_len = static_cast<int>(utf8.size());
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), src_len, nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(needed), L'\0');
    const int written = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), src_len, wide.data(), needed);
    if (written <= 0) {
        return {};
    }
    wide.resize(static_cast<std::size_t>(written));
    return wide;
}

wchar_t extract_drive_letter(const std::wstring& path) {
    std::wstring_view sv(path);
    if (sv.starts_with(L"\\\\?\\") && sv.size() >= 6 && sv[5] == L':') {
        sv.remove_prefix(4);
    }
    if (sv.size() >= 2 && sv[1] == L':') {
        return to_upper_ascii_letter(sv[0]);
    }
    return L'\0';
}

bool is_reparse_point(DWORD attributes) {
    return (attributes != INVALID_FILE_ATTRIBUTES) && ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
}

bool is_process_elevated() {
    HANDLE raw_token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw_token)) {
        return false;
    }
    UniqueHandle token(raw_token);

    TOKEN_ELEVATION elevation{};
    DWORD returned_size = 0;
    if (!GetTokenInformation(token.get(), TokenElevation, &elevation, sizeof(elevation), &returned_size)) {
        return false;
    }
    return elevation.TokenIsElevated != 0;
}

UserPaths resolve_user_paths(const UserPaths& overrides) {
    UserPaths resolved;

    resolved.local_appdata = resolve_path_with_override(overrides.local_appdata, [] {
        std::wstring path = get_known_folder_path(FOLDERID_LocalAppData);
        return path.empty() ? get_env_var(L"LOCALAPPDATA") : path;
    });

    resolved.roaming_appdata = resolve_path_with_override(overrides.roaming_appdata, [] {
        std::wstring path = get_known_folder_path(FOLDERID_RoamingAppData);
        return path.empty() ? get_env_var(L"APPDATA") : path;
    });

    resolved.temp_dir = resolve_path_with_override(overrides.temp_dir, get_win_temp_dir);

    resolved.downloads_dir = resolve_path_with_override(overrides.downloads_dir, [] {
        std::wstring path = get_known_folder_path(FOLDERID_Downloads);
        if (!path.empty()) {
            return path;
        }
        const std::wstring profile = get_env_var(L"USERPROFILE");
        return profile.empty() ? std::wstring{} : (profile + L"\\Downloads");
    });

    resolved.program_data = resolve_path_with_override(overrides.program_data, [] {
        std::wstring path = get_known_folder_path(FOLDERID_ProgramData);
        return path.empty() ? get_env_var(L"ProgramData") : path;
    });

    resolved.windows_dir = resolve_path_with_override(overrides.windows_dir, get_win_directory);

    return resolved;
}

CliOptions parse_cli_args(const std::vector<std::wstring>& args) {
    CliOptions opts;
    for (const std::wstring& raw_arg : args) {
        const std::wstring_view arg(raw_arg);
        if (!arg.starts_with(L"--")) {
            continue;
        }

        std::wstring_view value;
        if (consume_prefixed_value(arg, L"--lang=", value)) {
            if (value == L"en") {
                opts.has_lang = true;
                opts.lang = Language::en;
            } else if (value == L"vi") {
                opts.has_lang = true;
                opts.lang = Language::vi;
            }
        } else if (consume_prefixed_value(arg, L"--drives=", value)) {
            for (const std::wstring& token : split_csv(value)) {
                const wchar_t letter = parse_drive_token(token);
                if (letter != L'\0' &&
                    std::find(opts.preselected_drives.begin(), opts.preselected_drives.end(), letter) ==
                        opts.preselected_drives.end()) {
                    opts.preselected_drives.push_back(letter);
                }
            }
        } else if (consume_prefixed_value(arg, L"--selected=", value)) {
            for (const std::wstring& token : split_csv(value)) {
                const std::string id = wide_to_utf8(token);
                if (!id.empty() &&
                    std::find(opts.preselected_item_ids.begin(), opts.preselected_item_ids.end(), id) ==
                        opts.preselected_item_ids.end()) {
                    opts.preselected_item_ids.push_back(id);
                }
            }
        } else if (arg == L"--uac-confirm") {
            opts.auto_confirm_uac = true;
        } else if (consume_prefixed_value(arg, L"--user-localappdata=", value)) {
            opts.user_paths_override.local_appdata.assign(value);
        } else if (consume_prefixed_value(arg, L"--user-roamingappdata=", value)) {
            opts.user_paths_override.roaming_appdata.assign(value);
        } else if (consume_prefixed_value(arg, L"--user-temp=", value)) {
            opts.user_paths_override.temp_dir.assign(value);
        } else if (consume_prefixed_value(arg, L"--user-downloads=", value)) {
            opts.user_paths_override.downloads_dir.assign(value);
        }
    }
    return opts;
}

std::wstring build_uac_args(const CliOptions& opts) {
    std::wstring cmdline;

    if (opts.has_lang) {
        append_quoted_arg(cmdline, opts.lang == Language::vi ? L"--lang=vi" : L"--lang=en");
    }

    if (!opts.preselected_drives.empty()) {
        std::wstring drives_arg = L"--drives=";
        bool first = true;
        for (wchar_t ch : opts.preselected_drives) {
            const wchar_t upper = to_upper_ascii_letter(ch);
            if (upper == L'\0') {
                continue;
            }
            if (!first) {
                drives_arg.push_back(L',');
            }
            drives_arg.push_back(upper);
            first = false;
        }
        if (!first) {
            append_quoted_arg(cmdline, drives_arg);
        }
    }

    if (!opts.preselected_item_ids.empty()) {
        std::wstring selected_arg = L"--selected=";
        bool first = true;
        for (const std::string& id : opts.preselected_item_ids) {
            if (id.empty()) {
                continue;
            }
            if (!first) {
                selected_arg.push_back(L',');
            }
            selected_arg.append(utf8_to_wide(id));
            first = false;
        }
        if (!first) {
            append_quoted_arg(cmdline, selected_arg);
        }
    }

    if (opts.auto_confirm_uac) {
        append_quoted_arg(cmdline, L"--uac-confirm");
    }

    if (!opts.user_paths_override.local_appdata.empty()) {
        append_quoted_arg(cmdline, L"--user-localappdata=" + opts.user_paths_override.local_appdata);
    }
    if (!opts.user_paths_override.roaming_appdata.empty()) {
        append_quoted_arg(cmdline, L"--user-roamingappdata=" + opts.user_paths_override.roaming_appdata);
    }
    if (!opts.user_paths_override.temp_dir.empty()) {
        append_quoted_arg(cmdline, L"--user-temp=" + opts.user_paths_override.temp_dir);
    }
    if (!opts.user_paths_override.downloads_dir.empty()) {
        append_quoted_arg(cmdline, L"--user-downloads=" + opts.user_paths_override.downloads_dir);
    }

    return cmdline;
}

bool relaunch_as_admin(const CliOptions& opts, DWORD& out_error) {
    const std::wstring exe_path = get_current_exe_path(out_error);
    if (exe_path.empty()) {
        return false;
    }

    const std::wstring args = build_uac_args(opts);
    const ScopedComInit com_init(COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = 0;
    sei.lpVerb = L"runas";
    sei.lpFile = exe_path.c_str();
    sei.lpParameters = args.empty() ? nullptr : args.c_str();
    sei.nShow = SW_SHOWNORMAL;

    if (!ShellExecuteExW(&sei)) {
        out_error = GetLastError();
        return false;
    }

    out_error = ERROR_SUCCESS;
    return true;
}

ConsoleSession::ConsoleSession() {
    prev_output_cp_ = GetConsoleOutputCP();
    if (prev_output_cp_ != 0) {
        has_output_cp_ = true;
        SetConsoleOutputCP(CP_UTF8);
    }

    prev_input_cp_ = GetConsoleCP();
    if (prev_input_cp_ != 0) {
        has_input_cp_ = true;
        SetConsoleCP(CP_UTF8);
    }

    out_handle_ = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out_handle_ != INVALID_HANDLE_VALUE && out_handle_ != nullptr) {
        if (GetConsoleMode(out_handle_, &prev_out_mode_) != 0) {
            has_out_mode_ = true;
            const DWORD desired = prev_out_mode_ | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING;
            if (SetConsoleMode(out_handle_, desired) != 0) {
                vt_enabled_ = true;
            }
        }
    }

    in_handle_ = GetStdHandle(STD_INPUT_HANDLE);
    if (in_handle_ != INVALID_HANDLE_VALUE && in_handle_ != nullptr) {
        if (GetConsoleMode(in_handle_, &prev_in_mode_) != 0) {
            has_in_mode_ = true;
        }
    }
}

ConsoleSession::~ConsoleSession() {
    if (has_out_mode_ && out_handle_ != INVALID_HANDLE_VALUE && out_handle_ != nullptr) {
        SetConsoleMode(out_handle_, prev_out_mode_);
    }
    if (has_in_mode_ && in_handle_ != INVALID_HANDLE_VALUE && in_handle_ != nullptr) {
        SetConsoleMode(in_handle_, prev_in_mode_);
    }
    if (has_output_cp_) {
        SetConsoleOutputCP(prev_output_cp_);
    }
    if (has_input_cp_) {
        SetConsoleCP(prev_input_cp_);
    }
}

bool ConsoleSession::vt_enabled() const noexcept {
    return vt_enabled_;
}

bool ConsoleSession::is_interactive_console() const noexcept {
    return has_out_mode_ && has_in_mode_;
}
