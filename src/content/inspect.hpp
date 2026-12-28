#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace xbox::content {
// Create missing input directories without replacing any existing content.
void init_library(const std::filesystem::path& root);

struct Executable {
    std::u16string title;
    std::uint32_t title_id, version, region, section_count;
    std::uint64_t offset, size;
    bool from_disc;
};

// Read metadata from an XBE, an extracted game directory or an XDVDFS image.
// Throws std::runtime_error on unreadable, unsupported or inconsistent input.
// This is structural identification, not authentication or a readiness check.
Executable inspect(const std::filesystem::path& path);
} // namespace xbox::content
