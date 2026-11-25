# DiskSweep Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build `DiskSweep.exe`, a standalone static C++20 Windows terminal disk cleaner with bilingual (`EN`/`VI`) UI, drive capacity overview before/after cleaning, per-drive scanning, safe category checklist, and graceful locked-file/UAC handling.

**Architecture:** Modular C++20 codebase separated into pure/testable core logic (`i18n`, `win_utils`, `drives`, `scanner`, `cleaner`) and interactive Win32/ANSI Terminal UI (`tui`, `main`). Core scanning and deletion rules accept dependency-injected root/profile paths so unit tests run safely against isolated temporary directories and real NTFS junctions without touching user system files.

**Tech Stack:** C++20, MinGW-W64 `g++ 16.1.0` (`-static -static-libgcc -static-libstdc++`), Win32 APIs (`kernel32`, `shell32`, `advapi32`, `ole32`), custom zero-dependency test harness (`tests/test_framework.hpp`), PowerShell build script (`build.ps1`).

**Spec:** [2026-11-25-disk-cleaner-design.md](file:///C:/Users/ADMIN/.gemini/antigravity/brain/ca7bd7fe-0d46-4329-8a54-ee89573f3be0/2026-11-25-disk-cleaner-design.md)

## Global Constraints

- Toolchain: Windows 10/11 x64, MinGW-W64 `g++ 16.1.0` (`x86_64-ucrt-posix-seh`), static single-file `.exe` with zero runtime dependencies and zero `%TEMP%` self-extraction.
- Unicode: All filesystem scanning, Win32 calls, and CLI handoff paths use wide-char Win32 APIs (`*W`) / UTF-8 conversion cleanly.
- Safety: Never traverse NTFS reparse points/junctions (`FILE_ATTRIBUTE_REPARSE_POINT`); never perform raw `TrustedInstaller` ownership takeover on `C:\Windows.old`; never touch browser cookies/passwords/history/sessions, Zalo databases, `MSOCache`, or `Steam\steamapps\downloading`.
- User Control: Flat category-level selection (`[x]`/`[ ]`) with `[D]` path inspection; Group A (Safe) pre-checked, Group B (Review Carefully) unchecked by default; explicit confirmation before deletion; waits for `Enter` before exiting.
- Languages: Bilingual `English` (`en`) and `Tiếng Việt` (`vi`) selectable at startup and via `[L]` toggle anytime.

## Review Focus

1. **NTFS directory junctions/reparse points inside cache/temp folders:** Scanner and cleaner must skip reparse points (`FILE_ATTRIBUTE_REPARSE_POINT`) without recursing into or deleting target files outside the junction (verified in Task 4).
2. **Recently modified temp files (< 2 hours) & read-only temp files:** `%TEMP%`/root `Temp` files newer than 2 hours must be preserved; older `FILE_ATTRIBUTE_READONLY` files inside confirmed temp targets must have read-only cleared and be deleted cleanly (verified in Task 4 & Task 5).
3. **Unicode / Vietnamese user paths (`C:\Users\Nguyễn Văn A\...`):** UTF-8 <-> UTF-16 conversions and CLI handoff serialization must preserve non-ASCII characters and spaces accurately (verified in Task 2).
4. **Browser profile isolation:** Only allowlisted cache subfolders (`Cache`, `Code Cache`, `GPUCache`, `DawnGraphiteCache`, `DawnWebGPUCache`, `GrShaderCache`, `cache2`, `startupCache`) are targeted; sibling files (`Cookies`, `Login Data`, `History`, `places.sqlite`) remain untouched (verified in Task 4 & Task 5).
5. **Top-level `Downloads` isolation & locked-file resilience:** Nested subfolder files (`Downloads\PortableApp\app.exe`), installers `< 50 MB`, or installers `<= 30 days` old are excluded from "Old Installers"; locked files during cleanup increment `skipped_files` without aborting the run (verified in Task 4 & Task 5).

---

### File Map

- `build.ps1` — Compiles & runs `tests.exe`, then compiles static `dist/DiskSweep.exe`.
- `src/types.hpp` — Shared value types (`Language`, `SafetyTier`, `DriveInfo`, `CleanupCategory`, `CleanupItem`, `CleanSummary`, `CliOptions`).
- `src/i18n.hpp`, `src/i18n.cpp` — Complete `EN`/`VI` string table (`Strings`), `get_strings(Language)`, `format_bytes(uint64_t)`, `format_signed_bytes(int64_t)`.
- `src/win_utils.hpp`, `src/win_utils.cpp` — UTF-8/UTF-16 converters, `ConsoleSession` RAII guard, `is_reparse_point`, `is_process_elevated`, `get_known_user_paths`, `parse_cli_args`, `build_uac_args`, `relaunch_as_admin`.
- `src/drives.hpp`, `src/drives.cpp` — Drive discovery (`enumerate_drives`), `compute_drive_deltas`.
- `src/scanner.hpp`, `src/scanner.cpp` — `ScanConfig`, `scan_drives(const ScanConfig&, ProgressCallback)`, safe directory size calculator, browser/app/Windows/Downloads scanners, `Windows.old` detector.
- `src/cleaner.hpp`, `src/cleaner.cpp` — `clean_items(items, recycle_fn, progress_cb)`, safe per-file deleter clearing `FILE_ATTRIBUTE_READONLY` and counting freed/skipped, `launch_windows_disk_cleanup`.
- `src/tui.hpp`, `src/tui.cpp` — ANSI/Win32 TUI screens (`prompt_language`, `render_drives_panel`, `prompt_drive_selection`, `prompt_item_selection`, `show_item_details`, `prompt_admin_handoff`, `prompt_confirm_clean`, `render_clean_summary`).
- `src/main.cpp` — Application orchestration across Phases 1–5 and UAC state restoration.
- `tests/test_framework.hpp`, `tests/test_main.cpp`, `tests/test_i18n_and_cli.cpp`, `tests/test_scanner_and_cleaner.cpp` — Automated unit & sandbox filesystem integration tests.
- `.gitignore`, `README.md` — GitHub-ready repository docs and exclusions.

---

### Task 1: Project Scaffold, Shared Types, & Test Harness

**Files:**
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\types.hpp`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\tests\test_framework.hpp`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\tests\test_main.cpp`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\build.ps1`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\.gitignore`

**Interfaces:**
- Produces in `src/types.hpp`:
  - `enum class Language { en, vi };`
  - `enum class SafetyTier { safe, review, info_only };`
  - `enum class CleanMethod { delete_contents, empty_recycle_bin, open_cleanmgr };`
  - `struct DriveInfo { wchar_t letter; std::wstring root; std::wstring label; uint64_t total_bytes; uint64_t free_bytes; bool removable; };`
  - `struct CleanupItem { std::string id; wchar_t drive_letter; std::string title_en; std::string title_vi; std::string desc_en; std::string desc_vi; SafetyTier tier; CleanMethod method; bool requires_admin; bool checked; uint64_t size_bytes; uint64_t file_count; std::vector<std::wstring> target_paths; bool top_level_only; uint64_t min_age_hours; uint64_t min_file_bytes; std::vector<std::wstring> allowed_extensions; };`
  - `struct CleanSummary { uint64_t bytes_freed; uint64_t files_deleted; uint64_t files_skipped; std::vector<std::string> warnings; };`
  - `struct UserPaths { std::wstring local_appdata; std::wstring roaming_appdata; std::wstring temp_dir; std::wstring downloads_dir; std::wstring program_data; std::wstring windows_dir; };`
  - `struct CliOptions { bool has_lang; Language lang; std::vector<wchar_t> preselected_drives; std::vector<std::string> preselected_item_ids; bool auto_confirm_uac; UserPaths user_paths_override; };`

- [ ] **Step 1: Write `tests/test_framework.hpp` and smoke test in `tests/test_main.cpp`**
  Assert `TEST_FRAMEWORK_READY` compiles and runs assertions (`EXPECT_EQ`, `EXPECT_TRUE`, `EXPECT_FALSE`, `EXPECT_GT`) with exit code `0` on pass and `1` on fail.
- [ ] **Step 2: Create `src/types.hpp`, `build.ps1`, and `.gitignore`**
  Verify `build.ps1` invokes `g++ -std=c++20 -O2 -Wall -Wextra -Werror` to compile `tests.exe`.
- [ ] **Step 3: Run test build verification**
  Run: `powershell -File build.ps1 -TestOnly` -> Expected: PASS (smoke test passes, exit code 0).

---

### Task 2: Localization (`i18n`) & Win32 / CLI Handoff Utilities

**Files:**
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\i18n.hpp`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\i18n.cpp`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\win_utils.hpp`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\win_utils.cpp`
- Test: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\tests\test_i18n_and_cli.cpp`

**Interfaces:**
- Consumes: `src/types.hpp`
- Produces in `src/i18n.hpp`:
  - `struct Strings { ... }` (all UI text fields for Phases 1–5)
  - `const Strings& get_strings(Language lang);`
  - `std::string format_bytes(uint64_t bytes);` (e.g. `"0 B"`, `"512 KB"`, `"1.50 GB"`)
  - `std::string format_signed_bytes(int64_t delta_bytes);` (e.g. `"+2.40 GB"`)
  - `Language detect_default_language();`
- Produces in `src/win_utils.hpp`:
  - `std::string wide_to_utf8(std::wstring_view wide);`
  - `std::wstring utf8_to_wide(std::string_view utf8);`
  - `wchar_t extract_drive_letter(const std::wstring& path);`
  - `bool is_reparse_point(DWORD attributes);`
  - `bool is_process_elevated();`
  - `UserPaths resolve_user_paths(const UserPaths& overrides);`
  - `CliOptions parse_cli_args(const std::vector<std::wstring>& args);`
  - `std::wstring build_uac_args(const CliOptions& opts);`
  - `bool relaunch_as_admin(const CliOptions& opts, DWORD& out_error);`
  - `class ConsoleSession` (RAII UTF-8 & VT mode enabler/restorer)

- [ ] **Step 1: Write failing tests in `tests/test_i18n_and_cli.cpp`**
  Test:
  - `format_bytes`: `0 -> "0 B"`, `1024 -> "1.0 KB"`, `1572864 -> "1.50 MB"`, `2684354560ULL -> "2.50 GB"`.
  - `wide_to_utf8` <-> `utf8_to_wide` roundtrip with Vietnamese diacritics (`L"C:\\Users\\Nguyễn Văn A\\Tải xuống"`).
  - `parse_cli_args` & `build_uac_args` roundtrip preserving `Language::vi`, drives `{'C', 'D'}`, selected item IDs, `auto_confirm_uac`, and profile paths (`--user-localappdata`, `--user-roamingappdata`, `--user-temp`, `--user-downloads`) containing spaces and Vietnamese characters.
  - `extract_drive_letter` handles `L"D:\\Temp"` -> `'D'` and lowercase `L"c:\\users"` -> `'C'`.
  - `get_strings(Language::en)` and `get_strings(Language::vi)` have non-empty strings across all required UI prompts.
- [ ] **Step 2: Run test to verify RED**
  Run: `powershell -File build.ps1 -TestOnly` -> Expected: FAIL (`i18n.hpp` / `win_utils.hpp` missing).
- [ ] **Step 3: Implement `src/i18n.hpp`, `src/i18n.cpp`, `src/win_utils.hpp`, `src/win_utils.cpp`**
  Keep functions small, use explicit `MultiByteToWideChar` / `WideCharToMultiByte` (`CP_UTF8`), handle `CommandLineToArgvW` quoting properly in `build_uac_args`.
- [ ] **Step 4: Run tests to verify GREEN**
  Run: `powershell -File build.ps1 -TestOnly` -> Expected: PASS.

---

### Task 3: Drive Enumeration & Delta Calculation

**Files:**
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\drives.hpp`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\drives.cpp`
- Modify: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\tests\test_i18n_and_cli.cpp` (or `tests/test_drives.cpp`)

**Interfaces:**
- Consumes: `src/types.hpp`, `src/win_utils.hpp`
- Produces in `src/drives.hpp`:
  - `std::vector<DriveInfo> enumerate_drives();`
  - `struct DriveDelta { wchar_t letter; uint64_t before_free; uint64_t after_free; int64_t reclaimed_bytes; };`
  - `std::vector<DriveDelta> compute_drive_deltas(const std::vector<DriveInfo>& before, const std::vector<DriveInfo>& after);`

- [ ] **Step 1: Write failing test for `compute_drive_deltas` and `enumerate_drives` smoke verification**
  Assert `compute_drive_deltas` matches drive letters accurately (`before_free = 1000`, `after_free = 3500` -> `reclaimed_bytes = 2500`; handles negative/zero delta safely without unsigned underflow), and `enumerate_drives` returns >= 1 valid fixed drive with `total_bytes > 0` on Windows.
- [ ] **Step 2: Run test to verify RED**
  Run: `powershell -File build.ps1 -TestOnly` -> Expected: FAIL (`drives.hpp` missing).
- [ ] **Step 3: Implement `src/drives.hpp` and `src/drives.cpp`**
  Use `GetLogicalDriveStringsW`, `GetDriveTypeW` (`DRIVE_FIXED`, `DRIVE_REMOVABLE`), `GetVolumeInformationW`, `GetDiskFreeSpaceExW`.
- [ ] **Step 4: Run tests to verify GREEN**
  Run: `powershell -File build.ps1 -TestOnly` -> Expected: PASS.

---

### Task 4: Drive-Aware Safe Scanner (`scanner`)

**Files:**
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\scanner.hpp`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\scanner.cpp`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\tests\test_scanner_and_cleaner.cpp`

**Interfaces:**
- Consumes: `src/types.hpp`, `src/win_utils.hpp`
- Produces in `src/scanner.hpp`:
  - `using RecycleQueryFn = std::function<uint64_t(wchar_t drive_letter)>;`
  - `struct ScanConfig { std::vector<wchar_t> selected_drives; UserPaths user_paths; bool running_as_admin; uint64_t now_filetime_100ns; std::vector<std::wstring> drive_roots_override; RecycleQueryFn recycle_query; };`
  - `uint64_t query_recycle_bin_bytes(wchar_t drive_letter);`
  - `std::vector<CleanupItem> scan_cleanup_targets(const ScanConfig& config, const std::function<void(const std::string&)>& on_progress = nullptr);`
  - `bool is_old_installer_candidate(const std::wstring& filename, uint64_t file_bytes, uint64_t file_mtime_100ns, uint64_t now_100ns);`

- [ ] **Step 1: Write failing sandbox tests in `tests/test_scanner_and_cleaner.cpp`**
  Tests covering all Review Focus safety boundaries against a unique temp sandbox directory:
  1. **Reparse point guard:** Create a directory junction inside sandbox `Temp\linked_folder` pointing to `ProtectedTarget\secret.bin` (10 KB); assert `scan_cleanup_targets` ignores `linked_folder` completely and counts `0` bytes from `ProtectedTarget`.
  2. **2-hour age filter:** Create `Temp\recent.tmp` (age 10 min) and `Temp\stale.tmp` (age 5 hours); assert only `stale.tmp` is counted in User Temp bytes.
  3. **Browser cache isolation:** Create Chrome profile with `Cache\c.bin`, `GPUCache\g.bin`, `Cookies`, `Login Data`, `History`; assert only `Cache` and `GPUCache` sizes are counted and profile credential/history files are excluded.
  4. **Top-level `Downloads` old installers:** Create `Downloads\old_setup.exe` (60 MB or simulated size/age > 30d), `Downloads\new_setup.exe` (age 5d), `Downloads\small.exe` (1 MB, age 60d), and `Downloads\PortableApp\big_tool.exe` (nested, age 60d); assert ONLY `old_setup.exe` qualifies under `is_old_installer_candidate` and top-level scan. (Use synthetic large sparse file or small unit test for `is_old_installer_candidate` + small sparse/file-size test!)
  5. **Drive filtering & defaults:** Group A items have `checked == true` and `tier == SafetyTier::safe`; Group B items have `checked == false` and `tier == SafetyTier::review`; `Windows.old` (when present) has `tier == SafetyTier::info_only`, `method == CleanMethod::open_cleanmgr`, `checked == false`; unselected drives are excluded.
- [ ] **Step 2: Run test to verify RED**
  Run: `powershell -File build.ps1 -TestOnly` -> Expected: FAIL (`scanner.hpp` missing).
- [ ] **Step 3: Implement `src/scanner.hpp` and `src/scanner.cpp`**
  Use Win32 `FindFirstFileExW` (`FIND_FIRST_EX_LARGE_FETCH`) skipping `.` / `..` and `is_reparse_point(data.dwFileAttributes)` everywhere. Strictly follow the Design Doc Group A & Group B target lists.
- [ ] **Step 4: Run tests to verify GREEN**
  Run: `powershell -File build.ps1 -TestOnly` -> Expected: PASS.

---

### Task 5: Safe Cleanup Executor (`cleaner`)

**Files:**
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\cleaner.hpp`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\cleaner.cpp`
- Modify: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\tests\test_scanner_and_cleaner.cpp`

**Interfaces:**
- Consumes: `src/types.hpp`, `src/win_utils.hpp`, `src/scanner.hpp`
- Produces in `src/cleaner.hpp`:
  - `using RecycleEmptyFn = std::function<bool(wchar_t drive_letter)>;`
  - `using LaunchCleanmgrFn = std::function<bool()>;`
  - `struct CleanHooks { RecycleEmptyFn empty_recycle; LaunchCleanmgrFn launch_cleanmgr; uint64_t now_filetime_100ns; };`
  - `CleanSummary clean_selected_items(const std::vector<CleanupItem>& items, const CleanHooks& hooks, const std::function<void(size_t index, size_t total, const CleanupItem&)>& on_step = nullptr);`
  - `bool empty_drive_recycle_bin(wchar_t drive_letter);`
  - `bool launch_windows_cleanmgr();`

- [ ] **Step 1: Write failing tests in `tests/test_scanner_and_cleaner.cpp`**
  Tests verifying:
  1. Unchecked items are never deleted (`checked == false`).
  2. Read-only stale files inside a checked `delete_contents` target have `FILE_ATTRIBUTE_READONLY` cleared and are deleted, while files newer than `min_age_hours` and junction targets (`ProtectedTarget\secret.bin`) remain untouched!
  3. Top-level-only `Downloads` old-installer deletion deletes ONLY matching old installers (`>= min_file_bytes`, `>= min_age_hours`, `allowed_extensions`) and leaves `Downloads\PortableApp\big_tool.exe` and `Downloads\new_setup.exe` intact!
  4. Locked file (`OPEN_EXISTING` held exclusively in another `HANDLE` during test) increments `files_skipped` without throwing/aborting, while sibling unlocked files still get deleted and summed into `bytes_freed`.
  5. `empty_recycle_bin` and `open_cleanmgr` items invoke injected hooks cleanly.
- [ ] **Step 2: Run test to verify RED**
  Run: `powershell -File build.ps1 -TestOnly` -> Expected: FAIL (`cleaner.hpp` missing).
- [ ] **Step 3: Implement `src/cleaner.hpp` and `src/cleaner.cpp`**
  Implement safe Win32 recursive deletion with reparse-point checks, read-only attribute stripping on eligible files, empty-subcache directory pruning (never deleting root `%TEMP%`, `Downloads`, or profile root itself!), and `SHEmptyRecycleBinW`.
- [ ] **Step 4: Run tests to verify GREEN**
  Run: `powershell -File build.ps1 -TestOnly` -> Expected: PASS.

---

### Task 6: Interactive Terminal UI (`tui`), Entrypoint (`main.cpp`), `.exe` Packaging & Docs

**Files:**
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\tui.hpp`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\tui.cpp`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\src\main.cpp`
- Create: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\README.md`
- Modify: `C:\Users\ADMIN\.gemini\antigravity\scratch\disk-cleaner\build.ps1`

**Interfaces:**
- Consumes: `src/types.hpp`, `src/i18n.hpp`, `src/win_utils.hpp`, `src/drives.hpp`, `src/scanner.hpp`, `src/cleaner.hpp`
- Produces: Static `dist/DiskSweep.exe` and full interactive 5-phase flow (`prompt_language` -> `render_drives_panel` & `prompt_drive_selection` -> `scan_cleanup_targets` -> `prompt_item_selection` + `[D]` details + `[L]` language switch + UAC handoff -> `clean_selected_items` -> Before/After summary + wait for `Enter`).

- [ ] **Step 1: Implement `src/tui.hpp`, `src/tui.cpp`, and `src/main.cpp`**
  - Adaptive box drawing using `GetConsoleScreenBufferInfo` (minimum safe width 72 cols, UTF-8 box characters with clean ASCII fallback when VT disabled).
  - Non-flickering cursor redraw + color-coded drive usage bars (`█░`), `[An toàn]`/`[Safe]` green tags, `[Cân nhắc]`/`[Review]` amber tags, `[Cần Admin]`/`[Admin]` magenta/dim tags.
  - Ensure Phase 4 preserves cursor & toggles smoothly when switching language `[L]`, viewing `[D]` details, or confirming `[Y/N]`.
  - Ensure `main.cpp` handles UAC relaunch handoff (`--lang`, `--drives`, `--selected`, `--uac-confirm`, `--user-localappdata`, `--user-downloads`) cleanly and handles `ERROR_CANCELLED` gracefully without crashing.
- [ ] **Step 2: Update `build.ps1` to compile static `dist/DiskSweep.exe` after passing `tests.exe`**
  Link flags: `-std=c++20 -O2 -Wall -Wextra -Werror -static -static-libgcc -static-libstdc++ -lole32 -lshell32 -luuid -ladvapi32`.
- [ ] **Step 3: Write `README.md`**
  Explain how everyday users download `DiskSweep.exe` from GitHub Releases and double-click to run, list safety guarantees, screenshots/flow overview, and build-from-source instructions.
- [ ] **Step 4: Run full build, automated tests, and non-destructive CLI/binary verification**
  Run:
  - `powershell -File build.ps1` -> Expected: `tests.exe` runs all tests with 0 failures, `dist/DiskSweep.exe` builds cleanly with exit code 0, binary size verified (~1–4 MB), `--help`/`--version` or non-destructive startup check verified.
