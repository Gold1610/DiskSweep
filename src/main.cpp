#include "tui.hpp"
#include "types.hpp"
#include "win_utils.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <cstddef>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

struct LocalFreeDeleter {
    void operator()(LPWSTR* ptr) const noexcept {
        if (ptr != nullptr) {
            LocalFree(ptr);
        }
    }
};

std::vector<std::wstring> read_process_args() {
    int argc = 0;
    LPWSTR* raw_argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (raw_argv == nullptr) {
        return {};
    }
    const std::unique_ptr<LPWSTR[], LocalFreeDeleter> guard(raw_argv);

    std::vector<std::wstring> args;
    if (argc <= 1) {
        return args;
    }
    args.reserve(static_cast<std::size_t>(argc - 1));
    for (int i = 1; i < argc; ++i) {
        args.emplace_back(raw_argv[i]);
    }
    return args;
}

}  // namespace

int main() {
    const std::vector<std::wstring> args = read_process_args();
    const CliOptions opts = parse_cli_args(args);
    const AppCommand cmd = detect_app_command(args);

    if (cmd == AppCommand::show_version) {
        std::cout << format_version_text() << '\n';
        return 0;
    }
    if (cmd == AppCommand::show_help) {
        const ConsoleSession console;
        const Language lang = opts.has_lang ? opts.lang : Language::en;
        std::cout << format_help_text(lang) << '\n';
        return 0;
    }

    return run_tui(opts);
}
