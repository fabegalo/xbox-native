#include "inspect.hpp"

#include <filesystem>
#include <iomanip>
#include <iostream>
#include <exception>

namespace fs = std::filesystem;

#ifdef XBOX_PORTABLE_AOT
#include <windows.h>
#include <process.h>
#include <string>
#include <vector>

// _wspawnv joins arguments with spaces. Apply the Windows quoting rules
// even when a data directory contains spaces or ends in a backslash.
static std::wstring quote(std::wstring value) {
    if (value.find(L'"') != std::wstring::npos) throw std::invalid_argument("invalid path");
    const auto last = value.find_last_not_of(L'\\');
    const auto trailing = last == value.npos ? value.size() : value.size() - last - 1;
    return L'"' + value + std::wstring(trailing, L'\\') + L'"';
}

static int staged_command(int argc, wchar_t** argv) {
    wchar_t name[32768];
    const auto size = GetModuleFileNameW(nullptr, name, 32768);
    if (!size || size == 32768) return 1;
    auto dir = fs::path(name).parent_path();
    auto python = dir / "python/python.exe";
    std::vector<std::wstring> args{quote(python.wstring()), L"-I", L"-B",
                                   quote((dir / "aot/portable.py").wstring())};
    for (int i = 1; i < argc; ++i) args.push_back(quote(argv[i]));
    std::vector<const wchar_t*> pointers;
    for (const auto& arg : args) pointers.push_back(arg.c_str());
    pointers.push_back(nullptr);
    auto status = _wspawnv(_P_WAIT, python.c_str(), pointers.data());
    if (status == -1) std::cerr << "Incomplete installation: bundled Python could not start.\n";
    return status == -1 ? 1 : static_cast<int>(status);
}
#endif

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#ifdef XBOX_PORTABLE_AOT
    if (argc == 1 || (argc > 1 && (fs::path(argv[1]) == "prepare" || fs::path(argv[1]) == "run"
                     || fs::path(argv[1]) == "check"))) {
        try {
            return staged_command(argc, argv);
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
            return 1;
        }
    }
#endif
#else
int main(int argc, char** argv) {
#endif
    if (argc == 2 && fs::path(argv[1]) == "--version") {
        std::cout << NATIVE_VERSION << '\n';
        return 0;
    }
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
            if (command == "inspect" || command == "dashboard") {
                const bool system = command == "dashboard";
                const auto result = system ? xbox::content::inspect_dashboard(argv[2])
                                           : xbox::content::Identity{xbox::content::inspect(argv[2]), {}};
                const auto& xbe = result.executable;
                const auto title = fs::path(xbe.title).u8string();
                std::cout << "Source: " << (system ? "FATX/C:/xboxdash.xbe" :
                                               xbe.from_disc ? "XDVDFS/default.xbe" : "XBE")
                          << "\nTitle: ";
                for (const auto c : title)
                    std::cout.put(c < 32 || c == 127 ? ' ' : static_cast<char>(c));
                std::cout << "\nTitle ID: " << std::hex << std::uppercase << std::setfill('0')
                          << std::setw(8) << xbe.title_id << "\nVersion: " << std::setw(8)
                          << xbe.version << "\nRegion mask: " << std::setw(8) << xbe.region
                          << std::dec << "\nSections: " << xbe.section_count
                          << "\nXBE bytes: " << xbe.size << '\n';
                if (system) std::cout << "XBE SHA-256: " << result.sha256 << '\n';
                else std::cout << "XBE offset: " << xbe.offset << '\n';
                return 0;
            }
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    std::cerr << "Usage: xbox-native init <library-directory>\n"
                 "       xbox-native dashboard <disk.qcow2>\n"
                 "       xbox-native inspect|identify <game-folder|executable|disc-image>\n";
#ifdef XBOX_PORTABLE_AOT
    std::cerr << "       xbox-native check\n"
                 "       xbox-native prepare <xbe-or-iso> <output>\n"
                 "       xbox-native run <session> [--disc <session>]\n"
                 "While a dashboard runs, enter \"insert <session>\" or \"eject\".\n";
#endif
    return 2;
}
