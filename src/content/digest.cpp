#include "digest.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/evp.h>
#endif

namespace xbox::content {
namespace {
struct Context {
#ifdef _WIN32
    BCRYPT_ALG_HANDLE provider{};
    BCRYPT_HASH_HANDLE hash{};
    ~Context() {
        if (hash) BCryptDestroyHash(hash);
        if (provider) BCryptCloseAlgorithmProvider(provider, 0);
    }
    bool begin() {
        return BCryptOpenAlgorithmProvider(&provider, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0 &&
               BCryptCreateHash(provider, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    }
    bool append(unsigned char* data, unsigned size) { return BCryptHashData(hash, data, size, 0) >= 0; }
    bool finish(unsigned char* out) { return BCryptFinishHash(hash, out, 32, 0) >= 0; }
#elif defined(__APPLE__)
    CC_SHA256_CTX hash{};
    bool begin() { return CC_SHA256_Init(&hash) == 1; }
    bool append(unsigned char* data, unsigned size) { return CC_SHA256_Update(&hash, data, size) == 1; }
    bool finish(unsigned char* out) { return CC_SHA256_Final(out, &hash) == 1; }
#else
    EVP_MD_CTX* hash = EVP_MD_CTX_new();
    ~Context() { EVP_MD_CTX_free(hash); }
    bool begin() { return hash && EVP_DigestInit_ex(hash, EVP_sha256(), nullptr) == 1; }
    bool append(unsigned char* data, unsigned size) { return EVP_DigestUpdate(hash, data, size) == 1; }
    bool finish(unsigned char* out) { return EVP_DigestFinal_ex(hash, out, nullptr) == 1; }
#endif
};
} // namespace

std::string sha256_extent(std::istream& stream, std::uint64_t offset, std::uint64_t length) {
    Context context;
    if (!context.begin()) throw std::runtime_error("Cannot initialize SHA-256");
    stream.seekg(static_cast<std::streamoff>(offset));
    if (!stream) throw std::runtime_error("Cannot seek to XBE");
    std::vector<unsigned char> buffer(256 * 1024);
    while (length) {
        const auto size = static_cast<unsigned>(std::min<std::uint64_t>(length, buffer.size()));
        if (!stream.read(reinterpret_cast<char*>(buffer.data()), size))
            throw std::runtime_error("Incomplete XBE read");
        if (!context.append(buffer.data(), size)) throw std::runtime_error("SHA-256 update failed");
        length -= size;
    }
    std::array<unsigned char, 32> digest{};
    if (!context.finish(digest.data())) throw std::runtime_error("Cannot finalize SHA-256");
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (const auto byte : digest) {
        result.push_back(digits[byte >> 4]);
        result.push_back(digits[byte & 15]);
    }
    return result;
}
} // namespace xbox::content
