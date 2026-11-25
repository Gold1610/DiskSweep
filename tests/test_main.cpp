#include "test_framework.hpp"
#include "types.hpp"

TEST(TestHarnessSmoke, FrameworkReadyAndAssertions) {
    EXPECT_EQ(TEST_FRAMEWORK_READY, 1);
    EXPECT_EQ(2 + 2, 4);
    EXPECT_TRUE(true);
    EXPECT_FALSE(false);
    EXPECT_GT(10, 3);
}

TEST(TypesSmoke, DefaultInitializationAndEnums) {
    const DriveInfo drive{};
    EXPECT_EQ(drive.letter, L'\0');
    EXPECT_EQ(drive.total_bytes, 0ULL);
    EXPECT_EQ(drive.free_bytes, 0ULL);
    EXPECT_FALSE(drive.removable);

    const CleanupItem item{};
    EXPECT_EQ(item.drive_letter, L'\0');
    EXPECT_EQ(item.tier, SafetyTier::safe);
    EXPECT_EQ(item.method, CleanMethod::delete_contents);
    EXPECT_FALSE(item.requires_admin);
    EXPECT_FALSE(item.checked);
    EXPECT_EQ(item.size_bytes, 0ULL);
    EXPECT_EQ(item.file_count, 0ULL);
    EXPECT_FALSE(item.top_level_only);
    EXPECT_EQ(item.min_age_hours, 0ULL);
    EXPECT_EQ(item.min_file_bytes, 0ULL);

    const CleanSummary summary{};
    EXPECT_EQ(summary.bytes_freed, 0ULL);
    EXPECT_EQ(summary.files_deleted, 0ULL);
    EXPECT_EQ(summary.files_skipped, 0ULL);
    EXPECT_TRUE(summary.warnings.empty());

    const UserPaths paths{};
    EXPECT_TRUE(paths.local_appdata.empty());
    EXPECT_TRUE(paths.windows_dir.empty());

    const CliOptions opts{};
    EXPECT_FALSE(opts.has_lang);
    EXPECT_EQ(opts.lang, Language::en);
    EXPECT_FALSE(opts.auto_confirm_uac);
    EXPECT_TRUE(opts.preselected_drives.empty());
    EXPECT_TRUE(opts.preselected_item_ids.empty());
}

int main() {
    return disksweep_test::run_all_tests();
}
