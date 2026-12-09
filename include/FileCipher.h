#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace codec_cipher {

struct FileOperationOptions {
    // Invoked on the calling thread after each record. Encryption counts input
    // bytes. Decryption maps its verify and write passes into 0..total progress
    // units. The total is the input file size sampled when the operation begins.
    std::function<void(std::uint64_t, std::uint64_t)> progress;
    const std::atomic_bool* cancel = nullptr;
    // Applies to encryption only. Decryption selects the format from the file.
    std::uint8_t formatVersion = 2;
};

// 32 random bytes from the platform cryptographic RNG, encoded as 64 ASCII hex
// characters for storage in a password manager. The returned string is secret.
std::string generatePassword();

// Versioned file format: 16-byte 4D transforms inside independently
// authenticated AES-256-GCM records. Security rests on AES-GCM and the password.
void encryptFile(const std::filesystem::path& input,
                 const std::filesystem::path& output,
                 const std::string& password,
                 const FileOperationOptions& options = {});

void decryptFile(const std::filesystem::path& input,
                 const std::filesystem::path& output,
                 const std::string& password,
                 const FileOperationOptions& options = {});

} // namespace codec_cipher
