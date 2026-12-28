#include "dashboard.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace xbox::content {
namespace {
using Offset = std::uint64_t;
using Bytes = std::span<const unsigned char>;

void require(bool condition, const char* reason) {
    if (!condition) throw std::runtime_error(reason);
}

Offset be(Bytes bytes) {
    Offset n = 0;
    for (auto b : bytes) n = (n << 8) | b;
    return n;
}

std::uint32_t le(Bytes bytes) {
    std::uint32_t n = 0;
    for (std::size_t i = bytes.size(); i; --i) n = (n << 8) | bytes[i - 1];
    return n;
}

// Read-only active mapping of a standalone QCOW2 disk. There is deliberately
// no path resolution for backing files or external data.
class Disk {
    std::ifstream file;
    Offset length{}, logical{}, cluster{}, l1{};
    std::uint32_t entries{};

    void read_at(Offset pos, std::span<unsigned char> out) {
        require(pos <= length && out.size() <= length - pos, "Truncated disk image");
        file.seekg(static_cast<std::streamoff>(pos));
        require(bool(file.read(reinterpret_cast<char*>(out.data()),
                               static_cast<std::streamsize>(out.size()))), "Cannot read disk");
    }

    Offset entry(Offset pos) {
        std::array<unsigned char, 8> data{};
        read_at(pos, data);
        return be(data);
    }

    Offset physical(Offset value) const {
        constexpr Offset mask = 0x00fffffffffffe00ULL;
        require(!(value & ~(mask | (Offset{1} << 63))), "Unsupported QCOW2 mapping");
        const auto pos = value & mask;
        require(pos && pos % cluster == 0 && pos <= length && cluster <= length - pos,
                "Invalid QCOW2 cluster");
        return pos;
    }

public:
    explicit Disk(const std::filesystem::path& path) {
        require(std::filesystem::is_regular_file(path), "Expected a disk image");
        file.open(path, std::ios::binary | std::ios::ate);
        const auto end = file.tellg();
        require(end >= 0, "Cannot open disk image");
        length = static_cast<Offset>(end);
        std::array<unsigned char, 104> header{};
        read_at(0, header);
        const auto field = [&](unsigned i) { return be(Bytes(header).subspan(i, 4)); };
        require(field(0) == 0x514649fb && field(4) == 3, "Expected QCOW2 version 3");
        require(entry(8) == 0 && field(16) == 0 && field(32) == 0 && entry(72) == 0,
                "Unsupported QCOW2 features or backing file");
        const auto bits = field(20);
        require(bits >= 9 && bits <= 21, "Invalid QCOW2 cluster size");
        cluster = Offset{1} << bits;
        logical = entry(24);
        entries = static_cast<std::uint32_t>(field(36));
        l1 = entry(40);
        require(field(100) >= 104 && field(100) <= cluster && l1 >= cluster &&
                l1 % cluster == 0 && l1 <= length && entries <= (length - l1) / 8,
                "Invalid QCOW2 header");
    }

    void read(Offset pos, std::span<unsigned char> out) {
        require(pos <= logical && out.size() <= logical - pos, "Xbox partition exceeds disk");
        while (!out.empty()) {
            const auto block = pos / cluster;
            const auto index = block / (cluster / 8);
            require(index < entries, "Missing QCOW2 mapping");
            const auto table = entry(l1 + index * 8);
            const auto address = table ? entry(physical(table) + (block % (cluster / 8)) * 8) : 0;
            require(!(address & (Offset{1} << 62)), "Compressed QCOW2 cluster unsupported");
            const auto offset = pos % cluster;
            const auto size = static_cast<std::size_t>(std::min<Offset>(out.size(), cluster - offset));
            auto part = out.first(size);
            if (!address || (address & 1)) std::ranges::fill(part, 0);
            else read_at(physical(address) + offset, part);
            pos += size;
            out = out.subspan(size);
        }
    }
};

// Retail hard disk, partition 2 (C:). FATX numbers its first data cluster 1.
constexpr Offset system_start = 0x8ca80000;
constexpr Offset system_size = 0x1f400000;
constexpr Offset fat_start = system_start + 4096;
constexpr std::string_view dashboard = "xboxdash.xbe";

bool is_dashboard(Bytes name) {
    return std::ranges::equal(name, dashboard, {}, [](unsigned char c) {
        return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : int(c);
    });
}
} // namespace

std::string read_dashboard(const std::filesystem::path& path) {
    Disk disk(path);
    std::array<unsigned char, 16> header{};
    disk.read(system_start, header);
    require(le(Bytes(header).first(4)) == 0x58544146, "No FATX system partition");
    const auto sectors = le(Bytes(header).subspan(8, 4));
    require(std::has_single_bit(sectors) && sectors <= 128, "Invalid FATX cluster size");
    const auto block = sectors * 512;
    const auto entries = system_size / block + 1;
    const unsigned width = entries < 0xfff0 ? 2 : 4;
    const auto fat_bytes = (entries * width + 4095) & ~Offset{4095};
    const auto data = fat_start + fat_bytes;
    const auto limit = (system_start + system_size - data) / block;
    std::vector<bool> used(limit + 1);
    std::vector<unsigned char> buffer(block);
    const auto next = [&](std::uint32_t id) -> std::uint32_t {
        require(id && id <= limit && !used[id], "Invalid or repeated FATX cluster");
        used[id] = true;
        disk.read(data + (id - 1) * Offset{block}, buffer);
        std::array<unsigned char, 4> successor{};
        disk.read(fat_start + Offset{id} * width, std::span(successor).first(width));
        const auto value = le(successor);
        require(value != 0, "Unallocated FATX cluster");
        return value >= (width == 2 ? 0xfff8u : 0xfffffff8u) ? 0 : value;
    };

    std::uint32_t first = 0, length = 0;
    auto directory = le(Bytes(header).last(4));
    require(directory, "Missing FATX root");
    bool end = false;
    while (directory && !end) {
        directory = next(directory);
        for (unsigned i = 0; i < block; i += 64) {
            const auto row = Bytes(buffer).subspan(i, 64);
            const auto size = row[0];
            if (size == 0 || size == 0xff) { end = true; break; }
            if (size == 0xe5) continue;
            require(size <= 42, "Invalid FATX filename length");
            if (!is_dashboard(row.subspan(2, size))) continue;
            require(!first && !(row[1] & 0x10), "Ambiguous Xbox dashboard entry");
            first = le(row.subspan(44, 4));
            length = le(row.subspan(48, 4));
            require(first && length && length <= 64 * 1024 * 1024, "Invalid dashboard extent");
        }
    }
    require(first, "No xboxdash.xbe on the system partition");
    std::string result;
    result.reserve(length);
    while (result.size() < length) {
        const auto id = first;
        first = next(id);
        result.append(reinterpret_cast<const char*>(buffer.data()),
                      std::min<std::size_t>(length - result.size(), block));
    }
    require(!first, "Dashboard length does not match its FATX chain");
    return result;
}
} // namespace xbox::content
