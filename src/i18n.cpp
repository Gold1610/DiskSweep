#include "i18n.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>

namespace {

Strings make_english_strings() {
    Strings s;
    s.app_title = "DiskSweep";
    s.app_subtitle = "Windows Terminal Disk Cleaner";
    s.admin_badge = "[Administrator]";
    s.standard_user_badge = "[Standard User]";
    s.press_enter_exit = "Press Enter to exit...";
    s.press_enter_continue = "Press Enter to continue...";
    s.error_prefix = "Error: ";
    s.warning_prefix = "Warning: ";

    s.language_prompt_title = "Select Language / Chọn ngôn ngữ";
    s.language_option_en = "[1] English";
    s.language_option_vi = "[2] Tiếng Việt";
    s.language_prompt_hint = "Press 1, 2, or Enter for default (L switches language anytime)";
    s.drives_overview_title = "Drive Capacity Overview";
    s.col_drive = "Drive";
    s.col_label = "Label";
    s.col_total = "Total";
    s.col_used = "Used";
    s.col_free = "Free";
    s.col_usage = "Usage";
    s.no_drives_found = "No fixed or removable drives found.";
    s.drive_unnamed_label = "Local Disk";
    s.drive_removable_tag = "(Removable)";

    s.select_drives_title = "Select Drives to Scan";
    s.select_drives_hint = "↑/↓ Move  Space Toggle  A Select All  L Language  Enter Scan  Q Quit";
    s.no_drive_selected_warning = "Please select at least one drive before scanning.";

    s.scanning_title = "Scanning Selected Drives...";
    s.scanning_target_prefix = "Scanning: ";
    s.scan_complete_empty = "No cleanable items found on the selected drives.";

    s.checklist_title = "Cleanup Categories";
    s.col_category = "Category";
    s.col_safety = "Safety";
    s.col_size = "Size";
    s.tag_safe = "[Safe]";
    s.tag_review = "[Review]";
    s.tag_admin = "[Admin]";
    s.tag_info = "[Info]";
    s.checklist_selected_summary = "Selected: ";
    s.checklist_items_unit = "item(s)";
    s.checklist_est_space = "Estimated reclaimable: ";
    s.checklist_hint = "↑/↓ Move  Space Toggle  A Safe  N None  D Details  L Lang  Enter Clean  Q Quit";
    s.no_items_selected_warning = "No cleanup items selected.";

    s.details_title = "Category Details";
    s.details_drive_label = "Drive: ";
    s.details_tier_label = "Safety: ";
    s.details_files_label = "Files: ";
    s.details_size_label = "Size: ";
    s.details_paths_label = "Target Paths:";
    s.details_no_paths = "(System API / Windows Disk Cleanup)";
    s.details_back_hint = "Press Enter, Esc, or D to go back";

    s.confirm_title = "Confirm Cleanup";
    s.confirm_prompt = "Proceed with cleaning the selected categories?";
    s.confirm_choices_hint = "[Y] Yes, clean now   [N] No, go back";

    s.uac_title = "Administrator Privileges Required";
    s.uac_message = "Some selected categories require Administrator permissions.";
    s.uac_option_skip = "[1] Skip Admin items & clean the rest";
    s.uac_option_relaunch = "[2] Restart as Administrator (UAC)";
    s.uac_option_back = "[N] Go back to selection";
    s.uac_cancelled_notice = "UAC elevation was cancelled. Your selections were preserved.";
    s.uac_failed_notice = "Unable to relaunch with Administrator privileges.";

    s.cleaning_title = "Cleaning Selected Categories...";
    s.cleaning_item_prefix = "Cleaning: ";
    s.summary_title = "Cleanup Summary";
    s.summary_freed_label = "Space Freed:";
    s.summary_deleted_label = "Files Deleted:";
    s.summary_skipped_label = "Files Skipped (in use / denied):";
    s.summary_before_after_title = "Drive Free Space (Before -> After)";
    s.summary_before_label = "Before";
    s.summary_after_label = "After";
    s.summary_reclaimed_label = "Reclaimed";
    s.summary_warnings_title = "Notes / Warnings:";
    s.cleanmgr_launched_note = "Launched Windows Disk Cleanup (cleanmgr.exe).";
    return s;
}

Strings make_vietnamese_strings() {
    Strings s;
    s.app_title = "DiskSweep";
    s.app_subtitle = "Trình dọn dẹp ổ đĩa Windows";
    s.admin_badge = "[Quản trị viên]";
    s.standard_user_badge = "[Người dùng thường]";
    s.press_enter_exit = "Nhấn Enter để thoát...";
    s.press_enter_continue = "Nhấn Enter để tiếp tục...";
    s.error_prefix = "Lỗi: ";
    s.warning_prefix = "Cảnh báo: ";

    s.language_prompt_title = "Select Language / Chọn ngôn ngữ";
    s.language_option_en = "[1] English";
    s.language_option_vi = "[2] Tiếng Việt";
    s.language_prompt_hint = "Nhấn 1, 2 hoặc Enter cho mặc định (nhấn L để đổi ngôn ngữ bất kỳ lúc nào)";
    s.drives_overview_title = "Tổng quan dung lượng ổ đĩa";
    s.col_drive = "Ổ đĩa";
    s.col_label = "Tên ổ";
    s.col_total = "Tổng";
    s.col_used = "Đã dùng";
    s.col_free = "Còn trống";
    s.col_usage = "Mức dùng";
    s.no_drives_found = "Không tìm thấy ổ đĩa cố định hoặc ổ đĩa di động nào.";
    s.drive_unnamed_label = "Ổ đĩa cục bộ";
    s.drive_removable_tag = "(Di động)";

    s.select_drives_title = "Chọn ổ đĩa cần quét";
    s.select_drives_hint = "↑/↓ Di chuyển  Space Chọn  A Chọn tất cả  L Ngôn ngữ  Enter Quét  Q Thoát";
    s.no_drive_selected_warning = "Vui lòng chọn ít nhất một ổ đĩa trước khi quét.";

    s.scanning_title = "Đang quét các ổ đĩa đã chọn...";
    s.scanning_target_prefix = "Đang quét: ";
    s.scan_complete_empty = "Không tìm thấy mục rác nào trên các ổ đĩa đã chọn.";

    s.checklist_title = "Danh mục có thể dọn dẹp";
    s.col_category = "Danh mục";
    s.col_safety = "Mức độ";
    s.col_size = "Dung lượng";
    s.tag_safe = "[An toàn]";
    s.tag_review = "[Cân nhắc]";
    s.tag_admin = "[Cần Admin]";
    s.tag_info = "[Thông tin]";
    s.checklist_selected_summary = "Đã chọn: ";
    s.checklist_items_unit = "mục";
    s.checklist_est_space = "Dung lượng dự kiến giải phóng: ";
    s.checklist_hint = "↑/↓ Di chuyển  Space Chọn  A An toàn  N Bỏ hết  D Chi tiết  L Ngôn ngữ  Enter Dọn  Q Thoát";
    s.no_items_selected_warning = "Chưa có mục nào được chọn để dọn.";

    s.details_title = "Chi tiết danh mục";
    s.details_drive_label = "Ổ đĩa: ";
    s.details_tier_label = "Mức độ an toàn: ";
    s.details_files_label = "Số tệp: ";
    s.details_size_label = "Dung lượng: ";
    s.details_paths_label = "Đường dẫn mục tiêu:";
    s.details_no_paths = "(API hệ thống / Công cụ dọn dẹp Windows)";
    s.details_back_hint = "Nhấn Enter, Esc hoặc D để quay lại";

    s.confirm_title = "Xác nhận dọn dẹp";
    s.confirm_prompt = "Tiếp tục dọn dẹp các danh mục đã chọn?";
    s.confirm_choices_hint = "[Y] Có, dọn ngay   [N] Không, quay lại";

    s.uac_title = "Yêu cầu quyền Quản trị viên";
    s.uac_message = "Một số danh mục đã chọn cần quyền Quản trị viên (Admin).";
    s.uac_option_skip = "[1] Bỏ qua mục cần Admin & dọn các mục còn lại";
    s.uac_option_relaunch = "[2] Khởi động lại với quyền Admin (UAC)";
    s.uac_option_back = "[N] Quay lại danh sách chọn";
    s.uac_cancelled_notice = "Đã hủy nâng quyền UAC. Các mục bạn đã chọn vẫn được giữ nguyên.";
    s.uac_failed_notice = "Không thể khởi động lại với quyền Quản trị viên.";

    s.cleaning_title = "Đang dọn dẹp các mục đã chọn...";
    s.cleaning_item_prefix = "Đang dọn: ";
    s.summary_title = "Kết quả dọn dẹp";
    s.summary_freed_label = "Dung lượng đã giải phóng:";
    s.summary_deleted_label = "Số tệp đã xóa:";
    s.summary_skipped_label = "Số tệp bỏ qua (đang dùng / từ chối):";
    s.summary_before_after_title = "Dung lượng trống ổ đĩa (Trước -> Sau)";
    s.summary_before_label = "Trước";
    s.summary_after_label = "Sau";
    s.summary_reclaimed_label = "Giải phóng";
    s.summary_warnings_title = "Ghi chú / Cảnh báo:";
    s.cleanmgr_launched_note = "Đã mở Công cụ Dọn dẹp Ổ đĩa Windows (cleanmgr.exe).";
    return s;
}

}  // namespace

const Strings& get_strings(Language lang) {
    static const Strings en_strings = make_english_strings();
    static const Strings vi_strings = make_vietnamese_strings();
    return lang == Language::vi ? vi_strings : en_strings;
}

std::string format_bytes(uint64_t bytes) {
    constexpr uint64_t kib = 1024ULL;
    constexpr uint64_t mib = 1024ULL * kib;
    constexpr uint64_t gib = 1024ULL * mib;
    constexpr uint64_t tib = 1024ULL * gib;

    char buf[64]{};
    if (bytes < kib) {
        std::snprintf(buf, sizeof(buf), "%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < mib) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", static_cast<double>(bytes) / static_cast<double>(kib));
    } else if (bytes < gib) {
        std::snprintf(buf, sizeof(buf), "%.2f MB", static_cast<double>(bytes) / static_cast<double>(mib));
    } else if (bytes < tib) {
        std::snprintf(buf, sizeof(buf), "%.2f GB", static_cast<double>(bytes) / static_cast<double>(gib));
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f TB", static_cast<double>(bytes) / static_cast<double>(tib));
    }
    return std::string(buf);
}

std::string format_signed_bytes(int64_t delta_bytes) {
    if (delta_bytes == 0) {
        return "0 B";
    }
    if (delta_bytes > 0) {
        return "+" + format_bytes(static_cast<uint64_t>(delta_bytes));
    }
    const uint64_t abs_bytes = static_cast<uint64_t>(-(delta_bytes + 1)) + 1ULL;
    return "-" + format_bytes(abs_bytes);
}

Language detect_default_language() {
    const LANGID ui_lang = GetUserDefaultUILanguage();
    if (PRIMARYLANGID(ui_lang) == LANG_VIETNAMESE) {
        return Language::vi;
    }
    return Language::en;
}
