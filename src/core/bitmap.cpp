#include "bitmap.h"

#include "compression.h"

#include <string_view>
#include <utility>

namespace tim {
namespace {

constexpr std::uint32_t chunk_container_flag = 0x80000000u;
constexpr std::uint32_t chunk_size_mask = 0x7fffffffu;

const Chunk* find_unique(
    const std::vector<Chunk>& chunks,
    std::string_view id) {
    const Chunk* result = nullptr;
    for (const auto& chunk : chunks) {
        if (chunk.id != id) {
            continue;
        }
        if (result != nullptr) {
            throw FormatError("duplicate " + std::string(id) + " chunk");
        }
        result = &chunk;
    }
    return result;
}

struct Dimensions {
    std::vector<std::uint16_t> widths;
    std::vector<std::uint16_t> heights;
};

Dimensions parse_inf(ByteSpan data) {
    Reader reader(data);
    const std::size_t count = reader.u16le();
    const std::size_t expected_size = 2u + count * 4u;
    if (data.size() != expected_size) {
        throw FormatError("INF size does not match its image count");
    }

    Dimensions result;
    result.widths.resize(count);
    result.heights.resize(count);
    for (auto& width : result.widths) {
        width = reader.u16le();
    }
    for (auto& height : result.heights) {
        height = reader.u16le();
    }
    return result;
}

std::vector<std::uint32_t> parse_off(ByteSpan data, std::size_t count) {
    if (data.size() != count * 4u) {
        throw FormatError("OFF count does not match INF image count");
    }

    Reader reader(data);
    std::vector<std::uint32_t> result;
    result.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        result.push_back(reader.u32le());
    }
    return result;
}

std::size_t checked_pixel_count(
    std::uint16_t width,
    std::uint16_t height,
    std::size_t max_pixels) {
    if (width == 0 || height == 0) {
        throw FormatError("SCN image dimensions must be nonzero");
    }

    const std::size_t w = width;
    const std::size_t h = height;
    if (w > max_pixels / h) {
        throw FormatError("bitmap dimensions exceed the pixel limit");
    }
    return w * h;
}

// Two pixels per byte, high nibble first.
IndexedBitmap unpack_nibbles(
    ByteSpan data,
    std::uint16_t width,
    std::uint16_t height) {
    IndexedBitmap image;
    image.width = width;
    image.height = height;
    image.pixels.reserve(data.size() * 2u);
    for (const std::uint8_t packed : data) {
        image.pixels.emplace_back(static_cast<std::uint8_t>(packed >> 4));
        image.pixels.emplace_back(static_cast<std::uint8_t>(packed & 0x0fu));
    }
    return image;
}

std::size_t nibble_byte_count(
    std::uint16_t width,
    std::uint16_t height,
    std::size_t max_pixels) {
    const std::size_t pixels = checked_pixel_count(width, height, max_pixels);
    if ((width & 1u) != 0) {
        // Row padding for odd widths is unknown: no known file has one.
        throw UnsupportedFormat("BIN image with an odd width");
    }
    return pixels / 2u;
}

BitmapSet decode_bin(
    ByteSpan block,
    const Dimensions& dimensions,
    std::size_t max_total_pixels) {
    const std::size_t count = dimensions.widths.size();
    std::vector<std::size_t> sizes;
    sizes.reserve(count);
    std::size_t total = 0;
    for (std::size_t i = 0; i < count; ++i) {
        sizes.push_back(nibble_byte_count(
            dimensions.widths[i], dimensions.heights[i], max_total_pixels));
        if (sizes.back() > max_total_pixels / 2u - total) {
            throw FormatError("BMP subimages exceed the total pixel limit");
        }
        total += sizes.back();
    }

    const Bytes unpacked = decompress_block(block, total);
    if (unpacked.size() != total) {
        throw FormatError("BIN size does not match the INF dimensions");
    }

    BitmapSet result;
    result.images.reserve(count);
    std::size_t offset = 0;
    for (std::size_t i = 0; i < count; ++i) {
        result.images.push_back(unpack_nibbles(
            ByteSpan(unpacked).subspan(offset, sizes[i]),
            dimensions.widths[i],
            dimensions.heights[i]));
        offset += sizes[i];
    }
    return result;
}

} // namespace

ChunkHeader read_chunk_header(Reader& reader) {
    const ByteSpan id_bytes = reader.span(3);
    std::string id;
    id.reserve(3);
    for (const std::uint8_t c : id_bytes) {
        if (c < 0x20u || c > 0x7eu || c == static_cast<std::uint8_t>(':')) {
            throw FormatError("invalid character in Dynamix chunk ID");
        }
        id.push_back(static_cast<char>(c));
    }

    if (reader.u8() != static_cast<std::uint8_t>(':')) {
        throw FormatError("Dynamix chunk ID is not followed by ':'");
    }

    const std::uint32_t stored_size = reader.u32le();
    return ChunkHeader{
        std::move(id),
        stored_size & chunk_size_mask,
        (stored_size & chunk_container_flag) != 0,
    };
}

std::vector<Chunk> parse_chunks(ByteSpan data) {
    Reader reader(data);
    std::vector<Chunk> result;
    while (!reader.empty()) {
        const std::size_t offset = reader.position();
        ChunkHeader header = read_chunk_header(reader);
        ByteSpan payload = reader.span(header.size);
        result.push_back(Chunk{
            std::move(header.id),
            header.size,
            header.container,
            offset,
            payload,
        });
    }
    return result;
}

const std::optional<std::uint8_t>& IndexedBitmap::at(
    std::uint32_t x,
    std::uint32_t y) const {
    if (x >= width || y >= height) {
        throw std::out_of_range("bitmap pixel coordinate out of range");
    }
    return pixels[static_cast<std::size_t>(y) * width + x];
}

IndexedBitmap decode_scn(
    ByteSpan compressed,
    std::uint16_t width,
    std::uint16_t height,
    std::size_t max_pixels) {
    const std::size_t pixel_count = checked_pixel_count(width, height, max_pixels);

    IndexedBitmap result;
    result.width = width;
    result.height = height;
    if (pixel_count > result.pixels.max_size()) {
        throw FormatError("bitmap is too large for this platform");
    }
    result.pixels.resize(pixel_count); // Value initialization makes every pixel transparent.

    Reader reader(compressed);
    result.add_value = reader.u8();

    const std::int64_t total = static_cast<std::int64_t>(pixel_count);
    const std::int64_t scanline_width = width;
    std::int64_t cursor = 0;

    // Validates a forward run without allowing it to cross a scanline or the
    // output allocation. A zero-length run may occur at the end of the image.
    const auto checked_run = [&](std::uint32_t count) -> std::size_t {
        if (cursor < 0 || cursor > total || (count != 0 && cursor == total)) {
            throw FormatError("SCN command exceeds the output image");
        }
        if (count == 0) {
            return static_cast<std::size_t>(cursor);
        }

        const std::int64_t row_end = (cursor / scanline_width + 1) * scanline_width;
        if (static_cast<std::int64_t>(count) > row_end - cursor) {
            throw FormatError("SCN command crosses a scanline boundary");
        }
        if (static_cast<std::int64_t>(count) > total - cursor) {
            throw FormatError("SCN command exceeds the output image");
        }
        return static_cast<std::size_t>(cursor);
    };

    for (;;) {
        const std::uint8_t code = reader.u8();
        const std::uint8_t command = code & 0xc0u;
        std::uint32_t value = code & 0x3fu;

        if (command == 0x00u) {
            // A nonzero line-skip byte immediately following another one holds
            // bits 6..11. A zero byte is a separate full-line skip instead.
            if (!reader.empty()) {
                const std::uint8_t next = compressed[reader.position()];
                if ((next & 0xc0u) == 0x00u && (next & 0x3fu) != 0) {
                    value |= static_cast<std::uint32_t>(next & 0x3fu) << 6;
                    reader.skip(1);
                }
            }

            const std::int64_t next_cursor =
                cursor + scanline_width - static_cast<std::int64_t>(value);
            if (next_cursor < 0) {
                throw FormatError("SCN line skip moves before the output image");
            }

            if (next_cursor > total) {
                // Real DOS images commonly perform their last line skip just
                // before 0x40, leaving the cursor past the final scanline. No
                // output is written at that position, so permit this one case.
                const bool followed_by_terminator =
                    !reader.empty() && compressed[reader.position()] == 0x40u;
                if (!followed_by_terminator || next_cursor > total + scanline_width) {
                    throw FormatError("SCN line skip exceeds the output image");
                }
            }
            cursor = next_cursor;
            continue;
        }

        if (command == 0x40u) {
            if (value == 0) {
                result.compressed_size = reader.position();
                return result;
            }
            checked_run(value);
            cursor += value;
            continue;
        }

        if (command == 0x80u) {
            const std::uint8_t color = reader.u8();
            if (color > 0x0fu) {
                throw FormatError("SCN repeat color is not a four-bit value");
            }
            const unsigned int expanded =
                static_cast<unsigned int>(result.add_value) + color;
            if (expanded > 0xffu) {
                throw FormatError("SCN addValue overflows an 8-bit pixel");
            }

            const std::size_t begin = checked_run(value);
            for (std::uint32_t i = 0; i < value; ++i) {
                result.pixels[begin + i] = static_cast<std::uint8_t>(expanded);
            }
            cursor += value;
            continue;
        }

        // Command 3: high nibble first, then low nibble. For an odd count the
        // final low nibble is padding and is deliberately not read as a pixel.
        const std::size_t begin = checked_run(value);
        std::uint8_t packed = 0;
        for (std::uint32_t i = 0; i < value; ++i) {
            if ((i & 1u) == 0) {
                packed = reader.u8();
            }
            const std::uint8_t color =
                (i & 1u) == 0 ? static_cast<std::uint8_t>(packed >> 4)
                              : static_cast<std::uint8_t>(packed & 0x0fu);
            const unsigned int expanded =
                static_cast<unsigned int>(result.add_value) + color;
            if (expanded > 0xffu) {
                throw FormatError("SCN addValue overflows an 8-bit pixel");
            }
            result.pixels[begin + i] = static_cast<std::uint8_t>(expanded);
        }
        cursor += value;
    }
}

BitmapSet decode_bmp(ByteSpan data, std::size_t max_total_pixels) {
    const std::vector<Chunk> top_level = parse_chunks(data);
    const Chunk* bmp = find_unique(top_level, "BMP");
    if (bmp == nullptr) {
        throw FormatError("BMP resource has no BMP chunk");
    }

    const std::vector<Chunk> subchunks = parse_chunks(bmp->payload);
    const Chunk* inf = find_unique(subchunks, "INF");
    const Chunk* scn = find_unique(subchunks, "SCN");
    const Chunk* off = find_unique(subchunks, "OFF");
    const Chunk* bin = find_unique(subchunks, "BIN");
    if (inf == nullptr) {
        throw FormatError("BMP resource requires an INF chunk");
    }

    const Dimensions dimensions = parse_inf(inf->payload);
    if (bin != nullptr && scn == nullptr) {
        return decode_bin(bin->payload, dimensions, max_total_pixels);
    }
    if (scn == nullptr || off == nullptr) {
        throw FormatError("BMP resource requires SCN and OFF chunks, or BIN");
    }
    const std::size_t count = dimensions.widths.size();
    const std::vector<std::uint32_t> offsets = parse_off(off->payload, count);

    if (count != 0 && offsets.front() != 0) {
        throw FormatError("the first SCN offset must be zero");
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (static_cast<std::size_t>(offsets[i]) >= scn->payload.size()) {
            throw FormatError("SCN offset lies outside the SCN chunk");
        }
        if (i != 0 && offsets[i] <= offsets[i - 1]) {
            throw FormatError("SCN offsets must be strictly increasing");
        }
    }

    // Preflight every allocation against one cumulative budget.
    std::size_t total_pixels = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t image_pixels = checked_pixel_count(
            dimensions.widths[i], dimensions.heights[i], max_total_pixels);
        if (image_pixels > max_total_pixels - total_pixels) {
            throw FormatError("BMP subimages exceed the total pixel limit");
        }
        total_pixels += image_pixels;
    }

    BitmapSet result;
    result.images.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t begin = offsets[i];
        const std::size_t end =
            i + 1 < count ? static_cast<std::size_t>(offsets[i + 1]) : scn->payload.size();
        IndexedBitmap image = decode_scn(
            scn->payload.subspan(begin, end - begin),
            dimensions.widths[i],
            dimensions.heights[i],
            max_total_pixels);
        image.compressed_offset = offsets[i];
        result.images.push_back(std::move(image));
    }
    return result;
}

IndexedBitmap decode_scr(ByteSpan data, std::size_t max_pixels) {
    const std::vector<Chunk> top_level = parse_chunks(data);
    const Chunk* scr = find_unique(top_level, "SCR");
    if (scr == nullptr) {
        throw FormatError("SCR resource has no SCR chunk");
    }
    const std::vector<Chunk> subchunks = parse_chunks(scr->payload);
    const Chunk* dim = find_unique(subchunks, "DIM");
    const Chunk* bin = find_unique(subchunks, "BIN");
    if (dim == nullptr || bin == nullptr || dim->payload.size() != 4) {
        throw FormatError("SCR resource requires DIM and BIN chunks");
    }

    Reader reader(dim->payload);
    const std::uint16_t width = reader.u16le();
    const std::uint16_t height = reader.u16le();
    const std::size_t size = nibble_byte_count(width, height, max_pixels);
    const Bytes unpacked = decompress_block(bin->payload, size);
    if (unpacked.size() != size) {
        throw FormatError("BIN size does not match the DIM dimensions");
    }
    return unpack_nibbles(unpacked, width, height);
}

} // namespace tim
