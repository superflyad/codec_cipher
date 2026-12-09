#include "FileCipherFormat.h"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    try {
        // Reach the record parser even when the corpus has no valid header.
        const std::uint64_t index = size > 4 ? data[4] : 0;
        codec_cipher::format::parseRecordLength(data, size, index);
    } catch (const std::exception&) {
    }
    try {
        const std::size_t headerLength = codec_cipher::format::headerSize(data, size);
        if (size < headerLength) return 0;
        codec_cipher::format::validateHeader(data, headerLength);
        std::size_t offset = headerLength;
        std::uint64_t index = 0;
        while (offset < size) {
            const auto shape = codec_cipher::format::parseRecordLength(
                data + offset, size - offset, index);
            offset += 4;
            const std::size_t payload = shape.paddedLength + 16;
            if (size - offset < payload) return 0;
            offset += payload;
            if (shape.final) return 0;
            if (index == std::numeric_limits<std::uint32_t>::max()) return 0;
            ++index;
        }
    } catch (const std::exception&) {
    }
    return 0;
}
