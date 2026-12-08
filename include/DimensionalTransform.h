#pragma once

#include <cstdint>

namespace codec_cipher {

// Vertex i is the four-bit coordinate of one vertex in a 4D hypercube.
// Each edge mixes one byte into its neighbor. This is an invertible public
// encoding, not a cryptographic primitive.
void transform4D(std::uint8_t block[16]);
void inverseTransform4D(std::uint8_t block[16]);

} // namespace codec_cipher
