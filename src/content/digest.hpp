#pragma once

#include <cstdint>
#include <istream>
#include <string>

namespace xbox::content {
std::string sha256_extent(std::istream& stream, std::uint64_t offset, std::uint64_t length);
} // namespace xbox::content
