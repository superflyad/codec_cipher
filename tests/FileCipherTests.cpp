#include "DimensionalTransform.h"
#include "FileCipher.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<std::uint8_t> readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    require(bool(in), "Could not read test file");
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), {});
}

void writeFile(const fs::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary);
    require(bool(out), "Could not create test file");
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    require(bool(out), "Could not write test file");
}

template<class Action>
void expectRejected(Action action, const fs::path& output) {
    bool rejected = false;
    try { action(); } catch (const std::exception&) { rejected = true; }
    require(rejected, "Invalid input was accepted");
    require(!fs::exists(output), "A rejected file left an output behind");
}

template<class Action>
void expectCancelled(Action action, const fs::path& output) {
    bool cancelled = false;
    try { action(); }
    catch (const std::exception& error) {
        cancelled = std::string(error.what()) == "Operation cancelled";
    }
    require(cancelled, "Operation did not report cancellation");
    require(!fs::exists(output), "Cancelled operation left an output behind");
}

int main() {
    try {
        for (unsigned pattern = 0; pattern < 256; ++pattern) {
            std::array<std::uint8_t, 16> block{};
            for (unsigned i = 0; i < 16; ++i) block[i] = static_cast<std::uint8_t>(pattern + i * 37);
            const auto original = block;
            codec_cipher::transform4D(block.data());
            codec_cipher::inverseTransform4D(block.data());
            require(block == original, "4D transform failed to invert");
        }
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const fs::path directory = fs::temp_directory_path() /
                                   ("codec_cipher_test_" + std::to_string(stamp));
        fs::create_directory(directory);
        try {
            const fs::path fixtureRoot = fs::path(CODEC_CIPHER_SOURCE_DIR) / "tests" / "fixtures";
            const fs::path fixtureOutput = directory / "v1-recovered.bin";
            codec_cipher::decryptFile(fixtureRoot / "v1_sample.ccf", fixtureOutput,
                                      "demo passphrase 2026");
            require(readFile(fixtureOutput) == readFile(fixtureRoot / "v1_sample.bin"),
                    "Existing v1 fixture did not recover exactly");
            fs::remove(fixtureOutput);
            const std::string password = "correct horse battery staple example";
            const fs::path unicodePlain = directory / fs::u8path(u8"file-\u00E9.bin");
            const fs::path unicodeSealed = directory / fs::u8path(u8"file-\u00E9.ccf");
            const fs::path unicodeRecovered = directory / fs::u8path(u8"file-\u00E9.recovered");
            const std::vector<std::uint8_t> unicodeBytes = {0, 1, 2, 0, 255, 128, 42};
            writeFile(unicodePlain, unicodeBytes);
            codec_cipher::encryptFile(unicodePlain, unicodeSealed, password);
            codec_cipher::decryptFile(unicodeSealed, unicodeRecovered, password);
            require(readFile(unicodeRecovered) == unicodeBytes,
                    "Unicode-named file did not recover exactly");
            for (const std::size_t size : {std::size_t(0), std::size_t(17),
                                           std::size_t(1024 * 1024 + 31)}) {
                const fs::path plain = directory / "plain.bin";
                const fs::path sealed = directory / "sealed.ccf";
                const fs::path recovered = directory / "recovered.bin";
                std::vector<std::uint8_t> bytes(size);
                for (std::size_t i = 0; i < size; ++i) {
                    bytes[i] = static_cast<std::uint8_t>((i * 131 + i / 19) & 255);
                }
                writeFile(plain, bytes);
                codec_cipher::encryptFile(plain, sealed, password);
                require(readFile(sealed) != bytes, "Encryption did not change the file");
                codec_cipher::decryptFile(sealed, recovered, password);
                require(readFile(recovered) == bytes, "File did not recover exactly");
#ifndef _WIN32
                const auto unsafePermissions = fs::perms::group_all | fs::perms::others_all;
                require((fs::status(sealed).permissions() & unsafePermissions) == fs::perms::none,
                        "Encrypted output has broad permissions");
                require((fs::status(recovered).permissions() & unsafePermissions) == fs::perms::none,
                        "Decrypted output has broad permissions");
#endif

                if (size > 1024 * 1024) {
                    const fs::path rejected = directory / "rejected.bin";
                    const fs::path cancelledSealed = directory / "cancelled.ccf";
                    std::atomic_bool cancelEncrypt{false};
                    codec_cipher::FileOperationOptions encryptOptions;
                    encryptOptions.cancel = &cancelEncrypt;
                    encryptOptions.progress = [&](std::uint64_t done, std::uint64_t total) {
                        require(done <= total, "Encryption progress exceeded input size");
                        if (done > 0) cancelEncrypt.store(true);
                    };
                    expectCancelled([&] {
                        codec_cipher::encryptFile(plain, cancelledSealed, password, encryptOptions);
                    }, cancelledSealed);
                    std::atomic_bool cancelDecrypt{false};
                    codec_cipher::FileOperationOptions decryptOptions;
                    decryptOptions.cancel = &cancelDecrypt;
                    decryptOptions.progress = [&](std::uint64_t done, std::uint64_t total) {
                        require(done <= total, "Decryption progress exceeded input size");
                        if (done > 44) cancelDecrypt.store(true);
                    };
                    expectCancelled([&] {
                        codec_cipher::decryptFile(sealed, rejected, password, decryptOptions);
                    }, rejected);
                    for (const auto& entry : fs::directory_iterator(directory)) {
                        const auto name = entry.path().filename().string();
                        require(name.rfind("cancelled.ccf.tmp.", 0) != 0 &&
                                name.rfind("rejected.bin.tmp.", 0) != 0,
                                "Cancellation left a temporary file");
                    }
                    expectRejected([&] { codec_cipher::decryptFile(sealed, rejected, "wrong password"); }, rejected);
                    auto encrypted = readFile(sealed);
                    auto oversized = encrypted;
                    std::fill(oversized.begin() + 44, oversized.begin() + 48, 0xff);
                    const fs::path oversizedRecord = directory / "oversized.ccf";
                    writeFile(oversizedRecord, oversized);
                    expectRejected([&] {
                        codec_cipher::decryptFile(oversizedRecord, rejected, password);
                    }, rejected);
                    constexpr std::size_t firstRecord = 4 + 1024 * 1024 + 16;
                    constexpr std::size_t secondRecord = 4 + 32 + 16;
                    const std::size_t secondStart = 44 + firstRecord;
                    std::vector<std::uint8_t> reordered;
                    reordered.insert(reordered.end(), encrypted.begin(), encrypted.begin() + 44);
                    reordered.insert(reordered.end(), encrypted.begin() + secondStart,
                                     encrypted.begin() + secondStart + secondRecord);
                    reordered.insert(reordered.end(), encrypted.begin() + 44,
                                     encrypted.begin() + secondStart);
                    reordered.insert(reordered.end(), encrypted.begin() + secondStart + secondRecord,
                                     encrypted.end());
                    const fs::path reorderedFile = directory / "reordered.ccf";
                    writeFile(reorderedFile, reordered);
                    expectRejected([&] {
                        codec_cipher::decryptFile(reorderedFile, rejected, password);
                    }, rejected);
                    encrypted[48] ^= 0x80; // first ciphertext byte
                    const fs::path tampered = directory / "tampered.ccf";
                    writeFile(tampered, encrypted);
                    expectRejected([&] { codec_cipher::decryptFile(tampered, rejected, password); }, rejected);
                    encrypted = readFile(sealed);
                    encrypted.resize(encrypted.size() - 20); // drop final length and tag
                    const fs::path truncated = directory / "truncated.ccf";
                    writeFile(truncated, encrypted);
                    expectRejected([&] { codec_cipher::decryptFile(truncated, rejected, password); }, rejected);
                    encrypted = readFile(sealed);
                    encrypted.back() ^= 1; // final authentication tag
                    const fs::path badFinal = directory / "bad-final.ccf";
                    writeFile(badFinal, encrypted);
                    expectRejected([&] { codec_cipher::decryptFile(badFinal, rejected, password); }, rejected);
                    encrypted = readFile(sealed);
                    encrypted[20] ^= 1; // salt is part of the authenticated header
                    const fs::path badHeader = directory / "bad-header.ccf";
                    writeFile(badHeader, encrypted);
                    expectRejected([&] { codec_cipher::decryptFile(badHeader, rejected, password); }, rejected);
                    encrypted = readFile(sealed);
                    encrypted.push_back(0);
                    const fs::path extended = directory / "extended.ccf";
                    writeFile(extended, encrypted);
                    expectRejected([&] { codec_cipher::decryptFile(extended, rejected, password); }, rejected);
                    bool existingOutputRejected = false;
                    try { codec_cipher::decryptFile(sealed, recovered, password); }
                    catch (const std::exception&) { existingOutputRejected = true; }
                    require(existingOutputRejected, "Existing output was overwritten");
                    require(readFile(recovered) == bytes, "Existing output was changed");
#ifndef _WIN32
                    const fs::path dangling = directory / "dangling-output";
                    fs::create_symlink(directory / "missing-target", dangling);
                    bool symlinkRejected = false;
                    try { codec_cipher::encryptFile(plain, dangling, password); }
                    catch (const std::exception&) { symlinkRejected = true; }
                    require(symlinkRejected, "Dangling output symlink was accepted");
                    require(!fs::exists(directory / "missing-target"),
                            "Encryption followed a dangling output symlink");
                    fs::remove(dangling);
#endif
                }
                fs::remove(plain);
                fs::remove(sealed);
                fs::remove(recovered);
            }
        } catch (...) {
            fs::remove_all(directory);
            throw;
        }
        fs::remove_all(directory);
        std::cout << "File cipher tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "File cipher test failed: " << error.what() << '\n';
        return 1;
    }
}
