#pragma once

#include "binary_reader.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace tim {

struct ChunkHeader {
    std::string id;
    std::uint32_t size = 0;
    bool container = false;
};

struct Chunk {
    std::string id;
    std::uint32_t size = 0;
    bool container = false;
    std::size_t offset = 0; // Offset of the chunk header in the parsed buffer.
    ByteSpan payload;
};

// Dynamix chunks have a three-byte ID, ':', and a little-endian uint32 size.
// Bit 31 of the stored size is a container flag and is not part of the size.
ChunkHeader read_chunk_header(Reader& reader);
std::vector<Chunk> parse_chunks(ByteSpan data);

struct IndexedBitmap {
    std::uint16_t width = 0;
    std::uint16_t height = 0;

    // Row-major pixels. std::nullopt is transparent and is distinct from index 0.
    std::vector<std::optional<std::uint8_t>> pixels;

    std::uint32_t compressed_offset = 0;
    std::size_t compressed_size = 0; // Bytes consumed through the terminator.
    std::uint8_t add_value = 0;

    const std::optional<std::uint8_t>& at(std::uint32_t x, std::uint32_t y) const;
};

struct BitmapSet {
    std::vector<IndexedBitmap> images;
};

inline constexpr std::size_t default_max_pixels = 16u * 1024u * 1024u;

// Decodes one SCN stream. The input should end at the next OFF entry (or at
// the end of SCN); bytes following the terminator are allowed and not consumed.
IndexedBitmap decode_scn(
    ByteSpan compressed,
    std::uint16_t width,
    std::uint16_t height,
    std::size_t max_pixels = default_max_pixels);

// Decodes a chunked BMP resource containing INF plus either SCN and OFF
// subchunks, or a BIN subchunk (packed 4 bpp images stored back to back).
// BIN has no transparency marker: every BIN pixel is present, and whether index
// 0 should be skipped is left to the code that draws the image.
// max_total_pixels limits the sum of all subimage sizes, not just each image.
BitmapSet decode_bmp(
    ByteSpan data,
    std::size_t max_total_pixels = default_max_pixels);

// Decodes a full-screen SCR resource: DIM (width, height) and BIN (4 bpp).
IndexedBitmap decode_scr(
    ByteSpan data,
    std::size_t max_pixels = default_max_pixels);

} // namespace tim
