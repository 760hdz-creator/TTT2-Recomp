// Decoder of Oodle Kraken data, the packing of Tekken 8's containers.
#pragma once
#include <cstddef>
#include <cstdint>

namespace importer {

// Unpacks exactly `size` bytes; throws std::runtime_error when the data is damaged or of an unknown kind.
void UnpackKraken(const uint8_t* packed, size_t packedSize, uint8_t* out, size_t size);

}
