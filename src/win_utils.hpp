#pragma once

#include "types.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <string>
#include <string_view>
#include <vector>

std::string wide_to_utf8(std::wstring_view wide);
std::wstring utf8_to_wide(std::string_view utf8);

wchar_t extract_drive_letter(const std::wstring& path);
bool is_reparse_point(DWORD attributes);
bool is_process_elevated();

UserPaths resolve_user_paths(const UserPaths& overrides);
CliOptions parse_cli_args(const std::vector<std::wstring>& args);
std::wstring build_uac_args(const CliOptions& opts);
bool relaunch_as_admin(const CliOptions& opts, DWORD& out_error);

class ConsoleSession {
public:
    ConsoleSession();
    ~ConsoleSession();

    ConsoleSession(const ConsoleSession&) = delete;
    ConsoleSession& operator=(const ConsoleSession&) = delete;
    ConsoleSession(ConsoleSession&&) = delete;
    ConsoleSession& operator=(ConsoleSession&&) = delete;

    bool vt_enabled() const noexcept;
    bool is_interactive_console() const noexcept;

private:
    UINT prev_output_cp_ = 0;
    UINT prev_input_cp_ = 0;
    bool has_output_cp_ = false;
    bool has_input_cp_ = false;
    HANDLE out_handle_ = INVALID_HANDLE_VALUE;
    HANDLE in_handle_ = INVALID_HANDLE_VALUE;
    DWORD prev_out_mode_ = 0;
    DWORD prev_in_mode_ = 0;
    bool has_out_mode_ = false;
    bool has_in_mode_ = false;
    bool vt_enabled_ = false;
};
