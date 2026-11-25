#pragma once

#include "types.hpp"

#include <cstdint>
#include <vector>

struct DriveDelta {
    wchar_t letter = L'\0';
    uint64_t before_free = 0;
    uint64_t after_free = 0;
    int64_t reclaimed_bytes = 0;
};

std::vector<DriveInfo> enumerate_drives();
std::vector<DriveDelta> compute_drive_deltas(const std::vector<DriveInfo>& before,
                                             const std::vector<DriveInfo>& after);
