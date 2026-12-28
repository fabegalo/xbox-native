#include "inspect.hpp"

#include <filesystem>
#include <iomanip>
#include <iostream>
#include <exception>

namespace fs = std::filesystem;

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc == 3) {
        try {
            const fs::path command(argv[1]);
            if (command == "init" && *argv[2]) {
                xbox::content::init_library(argv[2]);
                std::cout << "Library ready: games/ and bios/\n";
                return 0;
            }
            if (command == "identify") {
                std::cout << xbox::content::identify(argv[2]).sha256 << '\n';
                return 0;
            }
            if (command == "inspect") {
                const auto xbe = xbox::content::inspect(argv[2]);
                const auto title = fs::path(xbe.title).u8string();
                std::cout << "Source: " << (xbe.from_disc ? "XDVDFS/default.xbe" : "XBE")
                          << "\nTitle: ";
                for (const auto c : title)
                    std::cout.put(c < 32 || c == 127 ? ' ' : static_cast<char>(c));
                std::cout << "\nTitle ID: " << std::hex << std::uppercase << std::setfill('0')
                          << std::setw(8) << xbe.title_id << "\nVersion: " << std::setw(8)
                          << xbe.version << "\nRegion mask: " << std::setw(8) << xbe.region
                          << std::dec << "\nSections: " << xbe.section_count
                          << "\nXBE offset: " << xbe.offset << "\nXBE bytes: " << xbe.size << '\n';
                return 0;
            }
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    std::cerr << "Usage: xbox-native init <library-directory>\n"
                 "       xbox-native inspect|identify <game-folder|executable|disc-image>\n";
    return 2;
}
