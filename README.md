# DiskSweep

Portable, zero-dependency Windows terminal disk cleaner (`DiskSweep.exe`) with bilingual **English / Tiếng Việt** UI, drive-aware scanning, and strict safety guards.

Trình dọn dẹp ổ đĩa Windows chạy trực tiếp trên Terminal (`DiskSweep.exe`), hỗ trợ **English / Tiếng Việt**, quét theo từng ổ đĩa và bảo vệ dữ liệu người dùng.

---

## Quick Start / Bắt đầu nhanh

1. Download **`DiskSweep.exe`** from **GitHub Releases** (no installer, no Python, no DLLs required).
2. Double-click `DiskSweep.exe` or run it in **Windows Terminal** / PowerShell / Command Prompt.
3. Follow the 5 interactive steps:
   - **Step 1 — Language & Drive Overview:** Choose `[1] English` or `[2] Tiếng Việt` (auto-detects your Windows UI language; press `Enter` for default) and view Total / Used / Free capacity + color-coded usage bars across all fixed & removable drives.
   - **Step 2 — Drive Selection:** Pick which drives to scan (`C:\` is pre-selected by default).
   - **Step 3 — Live Scan:** Inspects reclaimable caches and temporary files on the selected drives.
   - **Step 4 — Review & Checklist:** Toggle items, press `D` to inspect exact target paths, press `L` anytime to switch `EN`/`VI`, and confirm before any deletion. If an item requires Administrator rights (`[Admin]` / `[Cần Admin]`), choose `[1]` to skip Admin items or `[2]` to relaunch via UAC while preserving your language, drives, selections, and user profile folders.
   - **Step 5 — Cleanup & Summary:** Deletes only eligible files, skips in-use/locked files safely without crashing, and prints a **Before vs After** drive free-space table.

---

## Keyboard Shortcuts / Phím tắt

| Context | Key | Action (EN) | Chức năng (VI) |
|---|---|---|---|
| Language picker | `1` / `2` / `↑` `↓` / `Enter` | Select English or Vietnamese | Chọn Tiếng Anh hoặc Tiếng Việt |
| Drive & Item lists | `↑` `↓` or `K` `J` | Move cursor | Di chuyển con trỏ |
| Item list | `PgUp` / `PgDn` | Scroll page | Cuộn trang |
| Drive & Item lists | `Space` | Toggle check `[x]` / `[ ]` | Bật/tắt chọn `[x]` / `[ ]` |
| Drive list | `A` | Select all drives | Chọn tất cả ổ đĩa |
| Item list | `A` / `N` | Select all Safe / Unselect all | Chọn mục An toàn / Bỏ chọn hết |
| Item list | `D` | Inspect target paths | Xem đường dẫn chi tiết |
| Any screen | `L` | Switch English / Tiếng Việt | Đổi ngôn ngữ EN / VI |
| Checklist | `Enter` | Proceed to confirmation | Tiếp tục xác nhận |
| Confirmation | `Y` / `N` | Confirm cleanup / Go back | Đồng ý dọn / Quay lại |
| Any screen | `Q` / `Esc` | Quit without changes | Thoát an toàn |

---

## Safety Guarantees / Cam kết an toàn

- **Never touches personal data:** Documents, Desktop, Pictures, browser cookies/passwords/history/sessions, active game downloads, and chat app media/databases (e.g. Zalo) are never targeted.
- **Symlink & junction protection:** `FILE_ATTRIBUTE_REPARSE_POINT` is checked on every ancestor segment, target directory, and enumerated entry — NTFS junctions and symlinks are never traversed or deleted.
- **2-hour Temp grace period:** User Temp, CrashDumps, Drive Root `Temp`/`tmp`, and `Windows\Temp` skip files modified within the last 2 hours so active apps and installers keep working.
- **7-day log retention:** `Windows\Logs` cleans only `.log` files older than 7 days.
- **Conservative `[Review]` defaults:** Old Downloads installers (`>= 50 MB`, `> 30 days`, top-level `.exe/.msi/.msix/.iso` only) and `pip`/`npm`/`Yarn` caches start **unchecked** (`[ ]`).
- **`Windows.old` safety:** Marked `[Info]` (`[Thông tin]`) and never deleted directly — optionally launches Windows built-in `cleanmgr.exe` (`System32\cleanmgr.exe`).
- **Locked-file resilience:** In-use files are skipped cleanly and counted in the summary rather than aborting cleanup.
- **Explicit confirmation & safe UAC handoff:** Requires pressing `Y` before deleting files. When elevating via UAC, the non-elevated user's `LocalAppData`, `RoamingAppData`, `TEMP`, and `Downloads` paths are passed through so standard-user caches are still resolved accurately.

---

## Command-Line Options

```text
DiskSweep.exe [options]

  -h, --help        Show help text and exit
  -V, --version     Show version and exit
  --lang=en|vi      Start in English or Vietnamese
  --drives=C,D      Preselect drives and start scanning directly
```

---

## Build from Source / Tự biên dịch

Requirements: **Windows**, **MinGW-w64 `g++`** (C++20), and **PowerShell**.

```powershell
# Run automated tests + build static dist\DiskSweep.exe
powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1

# Run unit & sandbox tests only
powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1 -TestOnly
```

Compiler flags used by `build.ps1`:

```text
-std=c++20 -O2 -Wall -Wextra -Werror -static -static-libgcc -static-libstdc++ -lole32 -lshell32 -luuid -ladvapi32
```

Output executable: `dist\DiskSweep.exe` (single standalone static binary).
