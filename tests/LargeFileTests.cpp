#include "FileCipher.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef __linux__
#include <sys/resource.h>
#endif

namespace fs = std::filesystem;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void compareFiles(const fs::path& original, const fs::path& recovered,
                  std::uint64_t expectedSize) {
    require(fs::file_size(original) == expectedSize &&
            fs::file_size(recovered) == expectedSize,
            "Large file size changed during recovery");
    std::ifstream left(original, std::ios::binary);
    std::ifstream right(recovered, std::ios::binary);
    require(bool(left) && bool(right), "Could not read large-file test outputs");
    std::vector<char> a(1024 * 1024);
    std::vector<char> b(1024 * 1024);
    for (std::uint64_t offset = 0; offset < expectedSize; offset += a.size()) {
        const auto amount = static_cast<std::streamsize>(
            std::min<std::uint64_t>(a.size(), expectedSize - offset));
        left.read(a.data(), amount);
        right.read(b.data(), amount);
        require(left.gcount() == amount && right.gcount() == amount && a == b,
                "Large file recovered different bytes");
    }
}

int main() {
    constexpr std::uint64_t fileSize = 256ull * 1024 * 1024;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path directory = fs::temp_directory_path() /
                               ("codec_cipher_large_" + std::to_string(stamp));
    try {
        fs::create_directory(directory);
        const fs::path original = directory / "original.bin";
        const fs::path sealed = directory / "sealed.ccf";
        const fs::path recovered = directory / "recovered.bin";
        std::vector<char> block(1024 * 1024);
        for (std::size_t i = 0; i < block.size(); ++i) {
            block[i] = static_cast<char>((i * 37 + i / 7) & 255);
        }
        {
            std::ofstream output(original, std::ios::binary);
            require(bool(output), "Could not create large-file test input");
            for (std::uint64_t record = 0; record < fileSize / block.size(); ++record) {
                block[0] = static_cast<char>(record);
                block.back() = static_cast<char>(record >> 1);
                output.write(block.data(), static_cast<std::streamsize>(block.size()));
                require(bool(output), "Could not write large-file test input");
            }
        }
#ifdef __linux__
        // The file is larger than the process address-space limit. This
        // catches accidental whole-file buffering in either direction.
        struct rlimit memoryLimit{};
        memoryLimit.rlim_cur = 192ull * 1024 * 1024;
        struct rlimit currentLimit{};
        require(::getrlimit(RLIMIT_AS, &currentLimit) == 0,
                "Could not inspect Linux address-space limit");
        memoryLimit.rlim_max = currentLimit.rlim_max;
        require(::setrlimit(RLIMIT_AS, &memoryLimit) == 0,
                "Could not cap Linux address space for large-file test");
#endif
        const std::string password = "public large-file recovery test password";
        codec_cipher::encryptFile(original, sealed, password);
        codec_cipher::decryptFile(sealed, recovered, password);
        compareFiles(original, recovered, fileSize);
        fs::remove_all(directory);
        std::cout << "256 MiB streaming recovery passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::error_code ignored;
        fs::remove_all(directory, ignored);
        std::cerr << "Large-file test failed: " << error.what() << '\n';
        return 1;
    }
}
