#include "inspect.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
namespace fs = std::filesystem;
using Buffer = std::vector<unsigned char>;
using xbox::content::inspect;

void put(Buffer& data, std::size_t offset, std::uint32_t value) {
    for (int i = 0; i != 4; ++i) data.at(offset + i) = static_cast<unsigned char>(value >> (8 * i));
}

void text(Buffer& data, std::size_t offset, std::string_view value) {
    std::copy(value.begin(), value.end(), data.begin() + offset);
}

Buffer executable() {
    Buffer data(0x1100);
    text(data, 0, "XBEH");
    put(data, 0x104, 0x10000);
    put(data, 0x108, 0x1000);
    put(data, 0x10c, 0x1200);
    put(data, 0x110, 0x178);
    put(data, 0x118, 0x10180);
    put(data, 0x11c, 1);
    put(data, 0x120, 0x10350);
    put(data, 0x180, 0x1d0);
    put(data, 0x188, 0x01234567);
    put(data, 0x18c, 0x00e90058); // Two UTF-16 code units
    put(data, 0x220, 3);
    put(data, 0x22c, 12);
    put(data, 0x350, 4);
    put(data, 0x354, 0x11000);
    put(data, 0x358, 0x200);
    put(data, 0x35c, 0x1000);
    put(data, 0x360, 0x100);
    data.at(0x1000) = 0xc3;
    return data;
}

constexpr auto root = 36 * 2048, file = 38 * 2048;

Buffer image(const Buffer& xbe) {
    Buffer data(42 * 2048);
    text(data, 65536, "MICROSOFT*XBOX*MEDIA");
    text(data, 65536 + 2048 - 20, "MICROSOFT*XBOX*MEDIA");
    put(data, 65536 + 20, root / 2048);
    put(data, 65536 + 24, 64);
    put(data, root, 8u << 16); // Right child is 8 DWORDs from the root
    data[root + 13] = 1;
    text(data, root + 14, "a");
    put(data, root + 36, file / 2048);
    put(data, root + 40, static_cast<std::uint32_t>(xbe.size()));
    data[root + 45] = 11;
    text(data, root + 46, "Default.XBE");
    std::copy(xbe.begin(), xbe.end(), data.begin() + file);
    return data;
}

void check(bool result, const char* reason) {
    if (!result) throw std::runtime_error(reason);
}

void write(const fs::path& path, const Buffer& data) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    out.close();
    check(bool(out), "Cannot write fixture");
}

void reject(const fs::path& path, const Buffer& data, const char* reason) {
    write(path, data);
    try {
        (void)inspect(path);
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error(reason);
}

void put_be(Buffer& data, std::size_t offset, std::uint64_t value, int size = 8) {
    for (int i = 0; i < size; ++i) {
        data.at(offset + size - 1 - i) = static_cast<unsigned char>(value);
        value >>= 8;
    }
}

void dashboard_cases(const fs::path& dir) {
    // Map only the beginning of C: into a small sparse QCOW2 fixture.
    // FATX clusters 4 then 2 force a non-contiguous, backwards file read.
    constexpr std::size_t unit = 65536;
    constexpr std::size_t base = 3 * unit;
    constexpr unsigned l2_index = (0x8ca80000u / unit) % (unit / 8);
    constexpr auto fat = base + 4096;
    constexpr auto data = fat + 0x7e000;
    Buffer disk(base + 9 * unit);
    put_be(disk, 0, 0x514649fb00000003ULL);
    put_be(disk, 20, 16, 4);
    put_be(disk, 24, 8ULL << 30);
    put_be(disk, 36, 16, 4);
    put_be(disk, 40, unit);
    put_be(disk, 100, 104, 4);
    put_be(disk, unit + 4 * 8, 2 * unit);
    for (unsigned i = 0; i < 9; ++i)
        put_be(disk, 2 * unit + (l2_index + i) * 8, base + i * unit);
    text(disk, base, "FATX");
    put(disk, base + 8, 8);
    put(disk, base + 12, 1);
    // 128000 clusters require FATX32, rounded up to a 4 KiB boundary.
    put(disk, fat + 4, 0xffffffff);
    put(disk, fat + 16, 2);
    put(disk, fat + 8, 0xffffffff);
    const auto xbe = executable();
    disk[data] = 12;
    text(disk, data + 2, "XboxDash.XBE");
    put(disk, data + 44, 4);
    put(disk, data + 48, static_cast<std::uint32_t>(xbe.size()));
    std::copy_n(xbe.begin(), 4096, disk.begin() + data + 3 * 4096);
    std::copy(xbe.begin() + 4096, xbe.end(), disk.begin() + data + 4096);
    const auto path = dir / "disk.qcow2";
    write(path, disk);
    const auto result = xbox::content::inspect_dashboard(path);
    check(result.executable.title_id == 0x01234567 && result.sha256 ==
          "2a9647ca7f5a1c5ee2a3f2f0106b8ea9462e0c1e08f8296ae4a98265e879ed54",
          "Incorrect dashboard extent");
    const auto invalid = [&](std::size_t pos, unsigned char changed) {
        auto bad = disk;
        bad.at(pos) = changed;
        write(path, bad);
        try {
            (void)xbox::content::inspect_dashboard(path);
        } catch (const std::runtime_error&) {
            return;
        }
        throw std::runtime_error("Invalid dashboard image accepted");
    };
    invalid(19, 1); // backing file
    invalid(79, 1); // incompatible feature
    invalid(2 * unit + l2_index * 8, 0x40); // compressed mapping
    invalid(base, 0);
    invalid(data + 2, 'z');
    invalid(fat + 16, 4); // repeated cluster
    invalid(fat + 16, 1); // directory reused as data
    invalid(data + 48 + 3, 0xff);
    invalid(data + 3 * 4096, 0); // damaged XBE

    // Retail 16 KiB clusters use two-byte FAT entries. The executable fits
    // in one cluster, without continuation or unrelated padding in the hash.
    std::fill(disk.begin() + fat, disk.end(), 0);
    put(disk, base + 8, 32);
    put(disk, fat + 2, 0xffffffff);
    const auto root16 = fat + unit;
    disk[root16] = 12;
    text(disk, root16 + 2, "xboxdash.xbe");
    put(disk, root16 + 44, 2);
    put(disk, root16 + 48, static_cast<std::uint32_t>(xbe.size()));
    std::copy(xbe.begin(), xbe.end(), disk.begin() + root16 + 16384);
    write(path, disk);
    check(xbox::content::inspect_dashboard(path).sha256 == result.sha256, "FATX16 identity");
}

void exercise(const fs::path& dir) {
    dashboard_cases(dir);
    const auto standalone = dir / "DEFAULT.xbe", disc = dir / "test.dat";
    const auto xbe = executable(), iso = image(xbe);
    write(standalone, xbe);
    write(disc, iso);
    for (const auto& path : {standalone, dir, disc}) {
        const auto e = inspect(path);
        check(e.title == u"X\u00e9" && e.title_id == 0x01234567 && e.version == 12 &&
              e.region == 3 && e.section_count == 1, "Incorrect metadata");
        check(e.from_disc == (path == disc) && e.offset == (path == disc ? file : 0) &&
              e.size == xbe.size(), "Incorrect extent");
    }
    constexpr auto expected = "2a9647ca7f5a1c5ee2a3f2f0106b8ea9462e0c1e08f8296ae4a98265e879ed54";
    for (const auto& path : {standalone, dir, disc})
        check(xbox::content::identify(path).sha256 == expected, "Different identity for identical XBE");
    auto revised = iso;
    revised.back() ^= 1;
    write(disc, revised);
    check(xbox::content::identify(disc).sha256 == expected, "Disc padding included in identity");
    revised[file + 0x1000] ^= 1;
    write(disc, revised);
    const auto changed = xbox::content::identify(disc);
    check(changed.executable.title_id == 0x01234567 && changed.executable.version == 12 &&
          changed.sha256 != expected, "Changed executable reused a title identity");

    write(standalone, iso);
    try {
        (void)inspect(dir);
        throw std::logic_error("Disc masquerading as extracted executable accepted");
    } catch (const std::runtime_error&) {
        // A directory must contain an XBE, even when direct inspection accepts an ISO.
    }
    auto bad = xbe;
    bad.pop_back();
    reject(standalone, bad, "Truncated section accepted");
    bad.resize(0x178);
    reject(standalone, bad, "Truncated headers accepted");
    for (const auto field : {0x118, 0x11c, 0x120, 0x180, 0x354, 0x35c}) {
        bad = xbe;
        put(bad, field, 0xffffffffu);
        reject(standalone, bad, "Invalid XBE field accepted");
    }
    bad = iso;
    put(bad, root + 40, static_cast<std::uint32_t>(xbe.size() - 1));
    reject(disc, bad, "Read past the declared XBE into ISO padding");
    bad = iso;
    put(bad, root + 32, 8);
    reject(disc, bad, "Directory cycle accepted");
    bad = iso;
    put(bad, root + 36, 0xffffffffu);
    reject(disc, bad, "Invalid disc sector accepted");
    bad = iso;
    bad[root + 44] = 0x10;
    reject(disc, bad, "Directory accepted as a file");
    bad = iso;
    bad[65536 + 2047] = 0;
    reject(disc, bad, "Invalid XDVDFS descriptor accepted");
}
} // namespace

int main() {
    const auto dir = fs::current_path() / ("inspect-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(dir)) return 1;
    try {
        exercise(dir);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        fs::remove_all(dir);
        return 1;
    }
    fs::remove_all(dir);
}
