#include "dashboard.hpp"
#include "digest.hpp"
#include "inspect.hpp"

#include <algorithm>
#include <fstream>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace xbox::content {
namespace {
namespace fs = std::filesystem;
using Bytes = std::span<const unsigned char>;
using Offset = std::uint64_t;

void require(bool ok, const char* error) {
    if (!ok) throw std::runtime_error(error);
}

void check_range(Offset start, Offset size, Offset limit) {
    require(start <= limit && size <= limit - start, "Truncated or out-of-range content");
}

std::uint16_t u16(Bytes data, std::size_t i) {
    return static_cast<std::uint16_t>(data[i] | (data[i + 1] << 8));
}

std::uint32_t u32(Bytes data, std::size_t i) {
    return u16(data, i) | (std::uint32_t{u16(data, i + 2)} << 16);
}

// Nested offsets stay relative to their own container. No section can read
// past the declared default.xbe extent, even when the ISO has more data.
struct Extent {
    std::istream& stream;
    Offset start, length;

    Extent slice(Offset offset, Offset size) const {
        check_range(offset, size, length);
        return {stream, start + offset, size};
    }

    std::vector<unsigned char> read(Offset offset, std::size_t size) const {
        const auto part = slice(offset, size);
        std::vector<unsigned char> data(size);
        stream.seekg(static_cast<std::streamoff>(part.start));
        require(bool(stream.read(reinterpret_cast<char*>(data.data()),
                                 static_cast<std::streamsize>(size))), "Cannot read content");
        return data;
    }
};

bool default_name(std::string_view name) {
    return std::ranges::equal(name, std::string_view("default.xbe"), {}, [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
    });
}

fs::path resolve(const fs::path& path) {
    fs::path found;
    for (const auto& entry : fs::directory_iterator(path)) {
        const auto name = entry.path().filename().u8string();
        if (!default_name({reinterpret_cast<const char*>(name.data()), name.size()})) continue;
        require(found.empty(), "Multiple default.xbe entries");
        require(fs::is_regular_file(entry.symlink_status()), "Expected a regular default.xbe");
        found = entry.path();
    }
    require(!found.empty(), "No default.xbe in game folder");
    return found;
}

Extent find_default(Extent volume, Bytes descriptor) {
    constexpr Offset sector = 2048;
    const auto root = volume.slice(sector * u32(descriptor, 20), u32(descriptor, 24));
    // XDVDFS children are 16-bit offsets in DWORDs. Even the last
    // addressable entry needs only its fixed prefix and a 255-byte name.
    constexpr std::size_t prefix = 14;
    constexpr Offset max_table = 0xffff * 4 + prefix + 255;
    const auto table = root.read(0, static_cast<std::size_t>(std::min(max_table, root.length)));
    std::vector<bool> visited(table.size());
    std::vector<std::size_t> pending{0};
    Offset offset = 0, size = 0;
    while (!pending.empty()) {
        const auto i = pending.back();
        pending.pop_back();
        check_range(i, prefix, table.size());
        const auto n = table[i + 13];
        require(n != 0, "Empty XDVDFS filename");
        check_range(i + prefix, n, table.size());
        for (auto j = i; j < i + prefix + n; ++j) {
            require(!visited[j], "Repeated or overlapping XDVDFS entry");
            visited[j] = true;
        }
        for (const auto link : {u16(table, i), u16(table, i + 2)}) {
            if (link) pending.push_back(4u * link);
        }
        const std::string_view name(reinterpret_cast<const char*>(table.data() + i + prefix), n);
        if (!default_name(name)) continue;
        require(!size && !(table[i + 12] & 0x10), "Ambiguous or invalid default.xbe");
        offset = sector * u32(table, i + 4);
        size = u32(table, i + 8);
        require(size != 0, "Empty default.xbe");
    }
    require(size != 0, "No default.xbe in disc root");
    require(offset != 0, "Invalid default.xbe sector");
    return volume.slice(offset, size);
}

Extent disc_executable(Extent file) {
    constexpr std::string_view magic = "MICROSOFT*XBOX*MEDIA";
    constexpr Offset descriptor = 0x10000;
    constexpr std::size_t sector = 2048;
    // Partition-only XISO and full original Xbox (XGD1) layout.
    for (const Offset origin : {0u, 0x18300000u}) {
        if (file.length < origin + descriptor + sector) continue;
        const auto volume = file.slice(origin, file.length - origin);
        const auto data = volume.read(descriptor, sector);
        if (!std::ranges::equal(magic, Bytes(data).first(magic.size()))) continue;
        require(std::ranges::equal(magic, Bytes(data).last(magic.size())), "Invalid XDVDFS trailer");
        return find_default(volume, data);
    }
    throw std::runtime_error("Expected an Xbox executable or XDVDFS image");
}

Executable read_xbe(Extent file) {
    constexpr std::size_t fixed_header = 0x178;
    constexpr std::size_t section_bytes = 56;
    const auto h = file.read(0, fixed_header);
    require(u32(h, 0) == 0x48454258, "Invalid XBE signature");
    const Offset base = u32(h, 0x104), headers = u32(h, 0x108), image = u32(h, 0x10c);
    const Offset fixed = u32(h, 0x110);
    require(fixed >= fixed_header && fixed <= headers && headers <= file.length &&
            headers <= image && base + image <= (Offset{1} << 32), "Invalid XBE image layout");
    const auto relative = [&](Offset address) {
        require(address >= base + fixed, "Invalid XBE address");
        return address - base;
    };
    const auto cert = relative(u32(h, 0x118));
    const auto count = u32(h, 0x11c);
    const auto table = relative(u32(h, 0x120));
    const auto header = file.slice(0, headers);
    const auto c = header.read(cert, 0xb0);
    const auto cert_size = u32(c, 0);
    require(cert_size >= 0x1d0, "Invalid XBE certificate length");
    check_range(cert, cert_size, headers);
    require(count && count <= 65536, "Unsupported XBE section count");
    const auto bytes = count * section_bytes;
    require(cert + cert_size <= table || table + bytes <= cert, "Overlapping XBE metadata");
    const auto sections = header.read(table, bytes);
    bool code = false;
    for (std::size_t i = 0; i < bytes; i += section_bytes) {
        const auto rva = relative(u32(sections, i + 4));
        const auto memory = u32(sections, i + 8);
        const auto raw = u32(sections, i + 12), size = u32(sections, i + 16);
        require(rva >= headers && (!size || raw >= headers), "Section overlaps the XBE header");
        check_range(rva, memory, image);
        if (size) check_range(raw, size, file.length);
        if ((u32(sections, i) & 4) && size && memory) code = true;
    }
    require(code, "XBE has no file-backed executable section");
    std::u16string title;
    for (std::size_t i = 12; i < 92 && u16(c, i); i += 2)
        title.push_back(static_cast<char16_t>(u16(c, i)));
    return {title, u32(c, 8), u32(c, 0xac), u32(c, 0xa0), count, file.start, file.length, file.start != 0};
}

Executable read_source(const fs::path& path, std::ifstream& stream) {
    const bool folder = fs::is_directory(path);
    const auto input = folder ? resolve(path) : path;
    require(fs::is_regular_file(input), "Expected a regular input file");
    stream.open(input, std::ios::binary | std::ios::ate);
    const auto size = stream.tellg();
    require(size >= 0, "Cannot open input file");
    const Extent file{stream, 0, static_cast<Offset>(size)};
    if (folder || u32(file.read(0, 4), 0) == 0x48454258) return read_xbe(file);
    return read_xbe(disc_executable(file));
}
} // namespace

void init_library(const fs::path& root) {
    require(!root.empty(), "A library path is required");
    for (const auto* folder : {"games", "bios"})
        fs::create_directories(root / folder);
}

Executable inspect(const fs::path& path) {
    std::ifstream stream;
    return read_source(path, stream);
}

Identity identify(const fs::path& path) {
    std::ifstream stream;
    const auto xbe = read_source(path, stream);
    return {xbe, sha256_extent(stream, xbe.offset, xbe.size)};
}

Identity inspect_dashboard(const fs::path& path) {
    auto bytes = read_dashboard(path);
    const auto size = bytes.size();
    std::istringstream stream(std::move(bytes), std::ios::binary);
    const auto xbe = read_xbe({stream, 0, size});
    return {xbe, sha256_extent(stream, 0, size)};
}
} // namespace xbox::content
