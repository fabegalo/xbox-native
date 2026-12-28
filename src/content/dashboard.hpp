#pragma once

#include <filesystem>
#include <string>

namespace xbox::content {
std::string read_dashboard(const std::filesystem::path& path);
} // namespace xbox::content
