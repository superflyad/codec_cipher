#include "DimensionalTransform.h"

namespace codec_cipher {

void transform4D(std::uint8_t block[16]) {
    for (unsigned axis = 0; axis < 4; ++axis) {
        const unsigned bit = 1u << axis;
        for (unsigned vertex = 0; vertex < 16; ++vertex) {
            if ((vertex & bit) == 0) {
                block[vertex | bit] ^= block[vertex];
            }
        }
    }
}

void inverseTransform4D(std::uint8_t block[16]) {
    for (int axis = 3; axis >= 0; --axis) {
        const unsigned bit = 1u << axis;
        for (unsigned vertex = 0; vertex < 16; ++vertex) {
            if ((vertex & bit) == 0) {
                block[vertex | bit] ^= block[vertex];
            }
        }
    }
}

} // namespace codec_cipher
