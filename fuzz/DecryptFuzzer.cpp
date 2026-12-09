#include "FileCipher.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

namespace fs = std::filesystem;

struct Workspace {
    fs::path directory;

    Workspace() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        directory = fs::temp_directory_path() /
                    ("codec_cipher_decrypt_fuzz_" + std::to_string(stamp));
        fs::create_directory(directory);
    }

    ~Workspace() { fs::remove_all(directory); }
};

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    static Workspace workspace;
    const fs::path input = workspace.directory / "input.ccf";
    const fs::path output = workspace.directory / "recovered.bin";

    {
        std::ofstream stream(input, std::ios::binary | std::ios::trunc);
        if (!stream || !stream.write(reinterpret_cast<const char*>(data),
                                     static_cast<std::streamsize>(size))) std::abort();
    }

    bool decrypted = false;
    try {
        codec_cipher::decryptFile(input, output, u8"m\u00E9moire \u6C34 2026");
        decrypted = true;
    } catch (const std::exception&) {
        // Invalid files and authentication failures are expected fuzzer inputs.
    }

    if (fs::exists(output) != decrypted) std::abort();
    for (const auto& entry : fs::directory_iterator(workspace.directory)) {
        if (entry.path() != input && entry.path() != output) std::abort();
    }
    if (decrypted) fs::remove(output);
    return 0;
}
