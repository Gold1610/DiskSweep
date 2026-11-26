#include "test_framework.hpp"
#include "drives.hpp"
#include "types.hpp"
#include "win_utils.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <set>
#include <string>
#include <vector>

TEST(ComputeDriveDeltas, CalculatesPositiveZeroAndNegativeDeltasWithoutUnderflow) {
    const std::vector<DriveInfo> before = {
        DriveInfo{L'C', L"C:\\", L"System", 100000ULL, 1000ULL, false},
        DriveInfo{L'D', L"D:\\", L"Data", 200000ULL, 5000ULL, false},
        DriveInfo{L'E', L"E:\\", L"Backup", 300000ULL, 8000ULL, true},
    };
    const std::vector<DriveInfo> after = {
        DriveInfo{L'C', L"C:\\", L"System", 100000ULL, 3500ULL, false},
        DriveInfo{L'D', L"D:\\", L"Data", 200000ULL, 5000ULL, false},
        DriveInfo{L'E', L"E:\\", L"Backup", 300000ULL, 2500ULL, true},
    };

    const std::vector<DriveDelta> deltas = compute_drive_deltas(before, after);
    ASSERT_EQ(deltas.size(), 3U);

    EXPECT_EQ(deltas[0].letter, L'C');
    EXPECT_EQ(deltas[0].before_free, 1000ULL);
    EXPECT_EQ(deltas[0].after_free, 3500ULL);
    EXPECT_EQ(deltas[0].reclaimed_bytes, 2500LL);

    EXPECT_EQ(deltas[1].letter, L'D');
    EXPECT_EQ(deltas[1].before_free, 5000ULL);
    EXPECT_EQ(deltas[1].after_free, 5000ULL);
    EXPECT_EQ(deltas[1].reclaimed_bytes, 0LL);

    EXPECT_EQ(deltas[2].letter, L'E');
    EXPECT_EQ(deltas[2].before_free, 8000ULL);
    EXPECT_EQ(deltas[2].after_free, 2500ULL);
    EXPECT_EQ(deltas[2].reclaimed_bytes, -5500LL);
}

TEST(ComputeDriveDeltas, MatchesCaseInsensitivelyAndHandlesMissingOrAddedDrives) {
    const std::vector<DriveInfo> before = {
        DriveInfo{L'c', L"c:\\", L"OS", 50000ULL, 1000ULL, false},
        DriveInfo{L'D', L"D:\\", L"Games", 50000ULL, 2000ULL, false},
        DriveInfo{L'E', L"E:\\", L"Unplugged", 50000ULL, 3000ULL, true},
        DriveInfo{L'\0', L"H:\\", L"RootFallback", 50000ULL, 4000ULL, false},
        DriveInfo{L'\0', L"", L"Invalid", 0ULL, 100ULL, false},
    };
    const std::vector<DriveInfo> after = {
        DriveInfo{L'\0', L"C:\\", L"OS", 50000ULL, 1500ULL, false},
        DriveInfo{L'd', L"d:\\", L"Games", 50000ULL, 1800ULL, false},
        DriveInfo{L'F', L"F:\\", L"Inserted", 50000ULL, 9000ULL, true},
        DriveInfo{L'\0', L"h:\\", L"RootFallback", 50000ULL, 5500ULL, false},
    };

    const std::vector<DriveDelta> deltas = compute_drive_deltas(before, after);
    ASSERT_EQ(deltas.size(), 3U);

    EXPECT_EQ(deltas[0].letter, L'C');
    EXPECT_EQ(deltas[0].before_free, 1000ULL);
    EXPECT_EQ(deltas[0].after_free, 1500ULL);
    EXPECT_EQ(deltas[0].reclaimed_bytes, 500LL);

    EXPECT_EQ(deltas[1].letter, L'D');
    EXPECT_EQ(deltas[1].before_free, 2000ULL);
    EXPECT_EQ(deltas[1].after_free, 1800ULL);
    EXPECT_EQ(deltas[1].reclaimed_bytes, -200LL);

    EXPECT_EQ(deltas[2].letter, L'H');
    EXPECT_EQ(deltas[2].before_free, 4000ULL);
    EXPECT_EQ(deltas[2].after_free, 5500ULL);
    EXPECT_EQ(deltas[2].reclaimed_bytes, 1500LL);

    EXPECT_TRUE(compute_drive_deltas({}, after).empty());
    EXPECT_TRUE(compute_drive_deltas(before, {}).empty());
}

TEST(ComputeDriveDeltas, DeduplicatesRepeatedDrivesAndClampsHugeDifferences) {
    const uint64_t u64_max = std::numeric_limits<uint64_t>::max();
    const int64_t i64_max = std::numeric_limits<int64_t>::max();
    const int64_t i64_min = std::numeric_limits<int64_t>::min();
    const uint64_t boundary_base = 1ULL << 63;

    const std::vector<DriveInfo> before = {
        DriveInfo{L'C', L"C:\\", L"", u64_max, 0ULL, false},
        DriveInfo{L'C', L"C:\\", L"", u64_max, 999ULL, false},
        DriveInfo{L'D', L"D:\\", L"", u64_max, u64_max, false},
        DriveInfo{L'E', L"E:\\", L"", u64_max, boundary_base - 512ULL, false},
        DriveInfo{L'F', L"F:\\", L"", u64_max, static_cast<uint64_t>(i64_max), false},
        DriveInfo{L'G', L"G:\\", L"", u64_max, static_cast<uint64_t>(i64_max) + 1ULL, false},
    };
    const std::vector<DriveInfo> after = {
        DriveInfo{L'C', L"C:\\", L"", u64_max, u64_max, false},
        DriveInfo{L'D', L"D:\\", L"", u64_max, 0ULL, false},
        DriveInfo{L'E', L"E:\\", L"", u64_max, boundary_base + 512ULL, false},
        DriveInfo{L'F', L"F:\\", L"", u64_max, 0ULL, false},
        DriveInfo{L'G', L"G:\\", L"", u64_max, 0ULL, false},
    };

    const std::vector<DriveDelta> deltas = compute_drive_deltas(before, after);
    ASSERT_EQ(deltas.size(), 5U);

    EXPECT_EQ(deltas[0].letter, L'C');
    EXPECT_EQ(deltas[0].before_free, 0ULL);
    EXPECT_EQ(deltas[0].after_free, u64_max);
    EXPECT_EQ(deltas[0].reclaimed_bytes, i64_max);

    EXPECT_EQ(deltas[1].letter, L'D');
    EXPECT_EQ(deltas[1].before_free, u64_max);
    EXPECT_EQ(deltas[1].after_free, 0ULL);
    EXPECT_EQ(deltas[1].reclaimed_bytes, i64_min);

    EXPECT_EQ(deltas[2].letter, L'E');
    EXPECT_EQ(deltas[2].reclaimed_bytes, 1024LL);

    EXPECT_EQ(deltas[3].letter, L'F');
    EXPECT_EQ(deltas[3].reclaimed_bytes, -i64_max);

    EXPECT_EQ(deltas[4].letter, L'G');
    EXPECT_EQ(deltas[4].reclaimed_bytes, i64_min);
}

TEST(EnumerateDrives, ReturnsAtLeastOneValidFixedDriveOnWindows) {
    const std::vector<DriveInfo> drives = enumerate_drives();
    ASSERT_FALSE(drives.empty());

    bool has_fixed_drive = false;
    std::set<wchar_t> seen_letters;
    for (const DriveInfo& drive : drives) {
        EXPECT_TRUE(drive.letter >= L'A' && drive.letter <= L'Z');
        EXPECT_EQ(drive.root, std::wstring(1, drive.letter) + L":\\");
        EXPECT_GT(drive.total_bytes, 0ULL);
        EXPECT_TRUE(drive.free_bytes <= drive.total_bytes);
        EXPECT_TRUE(seen_letters.insert(drive.letter).second);
        if (!drive.removable) {
            has_fixed_drive = true;
        }
    }
    EXPECT_TRUE(has_fixed_drive);

    const UserPaths paths = resolve_user_paths(UserPaths{});
    const wchar_t sys_letter = extract_drive_letter(paths.windows_dir);
    if (sys_letter != L'\0') {
        const auto it = std::find_if(drives.begin(), drives.end(), [sys_letter](const DriveInfo& d) {
            return d.letter == sys_letter;
        });
        ASSERT_TRUE(it != drives.end());
        EXPECT_FALSE(it->removable);
        EXPECT_GT(it->total_bytes, 0ULL);
    }

    const std::vector<DriveDelta> zero_deltas = compute_drive_deltas(drives, drives);
    ASSERT_EQ(zero_deltas.size(), drives.size());
    for (std::size_t i = 0; i < drives.size(); ++i) {
        EXPECT_EQ(zero_deltas[i].letter, drives[i].letter);
        EXPECT_EQ(zero_deltas[i].before_free, drives[i].free_bytes);
        EXPECT_EQ(zero_deltas[i].after_free, drives[i].free_bytes);
        EXPECT_EQ(zero_deltas[i].reclaimed_bytes, 0LL);
    }
}
