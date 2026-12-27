#pragma once

#include "binary_reader.h"

#include <cstddef>
#include <cstdint>

namespace tim {

// The data is well formed as far as it was read, but uses a variant that this
// project does not decode yet. Distinct from corrupt input.
class UnsupportedFormat : public FormatError {
public:
    using FormatError::FormatError;
};

inline constexpr std::size_t default_max_decompressed = 16u * 1024u * 1024u;

// Compression types found in the first byte of a packed Dynamix block.
enum class CompressionType : std::uint8_t {
    None = 0,
    Rle = 1,
    Lzw = 2,
    Lzhuf = 3, // Only used for the sounds.
};

// Each decoder produces exactly output_size bytes and consumes the whole input,
// or throws FormatError.
Bytes decode_rle(ByteSpan input, std::size_t output_size);

// LSB-first codes of 9 to 12 bits; 256 clears the dictionary and realigns the
// stream on the end of the current group of eight codes.
Bytes decode_lzw(ByteSpan input, std::size_t output_size);

// LZHUF, with the usual parameters: a window of 4096 bytes filled with spaces and
// strings of 3 to 60 bytes, whose lengths have adaptive Huffman codes.
Bytes decode_lzhuf(ByteSpan input, std::size_t output_size);

// Block layout: u8 type, u32le decompressed size, compressed bytes.
Bytes decompress_block(ByteSpan block, std::size_t max_size = default_max_decompressed);

} // namespace tim
