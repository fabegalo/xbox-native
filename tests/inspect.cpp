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

void exercise(const fs::path& dir) {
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
