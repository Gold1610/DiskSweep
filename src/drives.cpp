#include "drives.hpp"
#include "win_utils.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace {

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

wchar_t normalize_ascii_drive_letter(wchar_t ch) noexcept {
    if (ch >= L'A' && ch <= L'Z') {
        return ch;
    }
    if (ch >= L'a' && ch <= L'z') {
        return static_cast<wchar_t>(ch - L'a' + L'A');
    }
    return L'\0';
}

wchar_t resolve_drive_letter(const DriveInfo& info) {
    if (info.letter != L'\0') {
        return normalize_ascii_drive_letter(info.letter);
    }
    if (!info.root.empty()) {
        return extract_drive_letter(info.root);
    }
    return L'\0';
}

int64_t safe_signed_diff(uint64_t after_free, uint64_t before_free) noexcept {
    constexpr uint64_t max_pos = static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
    constexpr uint64_t max_neg_mag = max_pos + 1ULL;

    if (after_free >= before_free) {
        const uint64_t diff = after_free - before_free;
        if (diff >= max_pos) {
            return std::numeric_limits<int64_t>::max();
        }
        return static_cast<int64_t>(diff);
    }

    const uint64_t diff = before_free - after_free;
    if (diff >= max_neg_mag) {
        return std::numeric_limits<int64_t>::min();
    }
    return -static_cast<int64_t>(diff);
}

std::vector<std::wstring> get_logical_drive_roots() {
    DWORD capacity = GetLogicalDriveStringsW(0, nullptr);
    if (capacity == 0) {
        return {};
    }

    std::vector<wchar_t> buffer;
    DWORD written = 0;
    bool ok = false;
    for (int attempt = 0; attempt < 4; ++attempt) {
        buffer.assign(static_cast<std::size_t>(capacity) + 1U, L'\0');
        written = GetLogicalDriveStringsW(capacity, buffer.data());
        if (written == 0) {
            return {};
        }
        if (written < capacity) {
            ok = true;
            break;
        }
        capacity = written + 1U;
    }

    if (!ok) {
        return {};
    }

    std::vector<std::wstring> roots;
    const wchar_t* cursor = buffer.data();
    const wchar_t* const end = buffer.data() + written;
    while (cursor < end && *cursor != L'\0') {
        const wchar_t* const nul = std::find(cursor, end, L'\0');
        const std::size_t len = static_cast<std::size_t>(nul - cursor);
        if (len == 0) {
            break;
        }
        roots.emplace_back(cursor, len);
        cursor = nul + 1;
    }
    return roots;
}

}  // namespace

std::vector<DriveInfo> enumerate_drives() {
    const ScopedThreadErrorMode suppress_dialogs(SEM_FAILCRITICALERRORS);
    const std::vector<std::wstring> roots = get_logical_drive_roots();

    std::vector<DriveInfo> drives;
    drives.reserve(roots.size());

    std::array<bool, 26> seen{};
    for (const std::wstring& raw_root : roots) {
        const wchar_t letter = extract_drive_letter(raw_root);
        if (letter == L'\0') {
            continue;
        }
        const std::size_t idx = static_cast<std::size_t>(letter - L'A');
        if (seen[idx]) {
            continue;
        }

        std::wstring root = std::wstring(1, letter) + L":\\";
        const UINT drive_type = GetDriveTypeW(root.c_str());
        if (drive_type != DRIVE_FIXED && drive_type != DRIVE_REMOVABLE) {
            continue;
        }

        ULARGE_INTEGER free_available{};
        ULARGE_INTEGER total_bytes{};
        ULARGE_INTEGER total_free{};
        if (GetDiskFreeSpaceExW(root.c_str(), &free_available, &total_bytes, &total_free) == 0) {
            continue;
        }
        if (total_bytes.QuadPart == 0) {
            continue;
        }

        wchar_t volume_label[MAX_PATH + 1]{};
        std::wstring label;
        if (GetVolumeInformationW(root.c_str(), volume_label, MAX_PATH + 1,
                                  nullptr, nullptr, nullptr, nullptr, 0) != 0) {
            label.assign(volume_label);
        }

        seen[idx] = true;
        DriveInfo info;
        info.letter = letter;
        info.root = std::move(root);
        info.label = std::move(label);
        info.total_bytes = static_cast<uint64_t>(total_bytes.QuadPart);
        info.free_bytes = std::min<uint64_t>(static_cast<uint64_t>(free_available.QuadPart),
                                             info.total_bytes);
        info.removable = (drive_type == DRIVE_REMOVABLE);
        drives.push_back(std::move(info));
    }

    std::sort(drives.begin(), drives.end(), [](const DriveInfo& a, const DriveInfo& b) {
        return a.letter < b.letter;
    });
    return drives;
}

std::vector<DriveDelta> compute_drive_deltas(const std::vector<DriveInfo>& before,
                                             const std::vector<DriveInfo>& after) {
    if (before.empty() || after.empty()) {
        return {};
    }

    std::array<bool, 26> has_after{};
    std::array<uint64_t, 26> after_free{};
    for (const DriveInfo& entry : after) {
        const wchar_t letter = resolve_drive_letter(entry);
        if (letter == L'\0') {
            continue;
        }
        const std::size_t idx = static_cast<std::size_t>(letter - L'A');
        if (!has_after[idx]) {
            has_after[idx] = true;
            after_free[idx] = entry.free_bytes;
        }
    }

    std::vector<DriveDelta> deltas;
    deltas.reserve(std::min(before.size(), after.size()));

    std::array<bool, 26> seen_before{};
    for (const DriveInfo& entry : before) {
        const wchar_t letter = resolve_drive_letter(entry);
        if (letter == L'\0') {
            continue;
        }
        const std::size_t idx = static_cast<std::size_t>(letter - L'A');
        if (seen_before[idx]) {
            continue;
        }
        seen_before[idx] = true;
        if (!has_after[idx]) {
            continue;
        }

        deltas.push_back(DriveDelta{
            letter,
            entry.free_bytes,
            after_free[idx],
            safe_signed_diff(after_free[idx], entry.free_bytes),
        });
    }

    return deltas;
}
