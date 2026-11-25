#pragma once

#include "types.hpp"

#include <cstdint>
#include <string>

struct Strings {
    // App identity & common prompts
    std::string app_title;
    std::string app_subtitle;
    std::string admin_badge;
    std::string standard_user_badge;
    std::string press_enter_exit;
    std::string press_enter_continue;
    std::string error_prefix;
    std::string warning_prefix;

    // Phase 1: Language selection & Drive capacity overview
    std::string language_prompt_title;
    std::string language_option_en;
    std::string language_option_vi;
    std::string language_prompt_hint;
    std::string drives_overview_title;
    std::string col_drive;
    std::string col_label;
    std::string col_total;
    std::string col_used;
    std::string col_free;
    std::string col_usage;
    std::string no_drives_found;
    std::string drive_unnamed_label;
    std::string drive_removable_tag;

    // Phase 2: Drive selection
    std::string select_drives_title;
    std::string select_drives_hint;
    std::string no_drive_selected_warning;

    // Phase 3: Scanning
    std::string scanning_title;
    std::string scanning_target_prefix;
    std::string scan_complete_empty;

    // Phase 4: Checklist, details, confirmation & UAC
    std::string checklist_title;
    std::string col_category;
    std::string col_safety;
    std::string col_size;
    std::string tag_safe;
    std::string tag_review;
    std::string tag_admin;
    std::string tag_info;
    std::string checklist_selected_summary;
    std::string checklist_items_unit;
    std::string checklist_est_space;
    std::string checklist_hint;
    std::string no_items_selected_warning;

    std::string details_title;
    std::string details_drive_label;
    std::string details_tier_label;
    std::string details_files_label;
    std::string details_size_label;
    std::string details_paths_label;
    std::string details_no_paths;
    std::string details_back_hint;

    std::string confirm_title;
    std::string confirm_prompt;
    std::string confirm_choices_hint;

    std::string uac_title;
    std::string uac_message;
    std::string uac_option_skip;
    std::string uac_option_relaunch;
    std::string uac_option_back;
    std::string uac_cancelled_notice;
    std::string uac_failed_notice;

    // Phase 5: Cleaning execution & Before/After summary
    std::string cleaning_title;
    std::string cleaning_item_prefix;
    std::string summary_title;
    std::string summary_freed_label;
    std::string summary_deleted_label;
    std::string summary_skipped_label;
    std::string summary_before_after_title;
    std::string summary_before_label;
    std::string summary_after_label;
    std::string summary_reclaimed_label;
    std::string summary_warnings_title;
    std::string cleanmgr_launched_note;
};

const Strings& get_strings(Language lang);
std::string format_bytes(uint64_t bytes);
std::string format_signed_bytes(int64_t delta_bytes);
Language detect_default_language();
