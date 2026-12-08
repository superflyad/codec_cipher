#pragma once

#include <filesystem>
#include <string>

namespace codec_cipher {

// Version 1 file format: 16-byte 4D transforms inside independently
// authenticated AES-256-GCM records. Security rests on AES-GCM and the password.
void encryptFile(const std::filesystem::path& input,
                 const std::filesystem::path& output,
                 const std::string& password);

void decryptFile(const std::filesystem::path& input,
                 const std::filesystem::path& output,
                 const std::string& password);

} // namespace codec_cipher
