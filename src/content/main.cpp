#include <filesystem>
#include <iostream>
#include <system_error>

namespace fs = std::filesystem;

namespace {
int init_library(const fs::path& root) {
    if (root.empty()) {
        std::cerr << "A library path is required.\n";
        return 2;
    }
    for (const auto* folder : {"games", "bios"}) {
        std::error_code error;
        fs::create_directories(root / folder, error);
        if (error) {
            std::cerr << "Cannot create " << folder << " in the library: "
                      << error.message() << '\n';
            return 1;
        }
    }
    std::cout << "Library ready: games/ and bios/\n";
    return 0;
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc != 3 || fs::path(argv[1]) != "init") {
        std::cerr << "Usage: xbox-native init <library-directory>\n";
        return 2;
    }
    return init_library(argv[2]);
}
