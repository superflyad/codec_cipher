#pragma once

#include <cstddef>
#include <cstdint>

namespace codec_cipher::format {

// These functions parse untrusted framing before password derivation or
// ciphertext allocation. They throw on unsupported or malformed input.
std::size_t headerSize(const std::uint8_t* prefix, std::size_t available);
void validateHeader(const std::uint8_t* header, std::size_t size);

struct RecordShape {
    std::uint32_t originalLength;
    std::size_t paddedLength;
    bool final;
};

RecordShape parseRecordLength(const std::uint8_t* lengthBytes,
                              std::size_t available,
                              std::uint64_t index);

} // namespace codec_cipher::format
