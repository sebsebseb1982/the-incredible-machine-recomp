#include "palette.h"

#include "bitmap.h"

#include <string_view>
#include <vector>

namespace tim {
namespace {

const Chunk* find_unique_chunk(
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

} // namespace

std::uint8_t vga_channel_to_8(std::uint8_t value) {
    if (value > 0x3fu) {
        throw FormatError("VGA palette channel exceeds six bits");
    }
    return static_cast<std::uint8_t>((value << 2) | (value >> 4));
}

Palette decode_vga_palette(ByteSpan data) {
    if (data.size() != vga_palette_payload_size) {
        throw FormatError("VGA palette must contain exactly 256*3 bytes");
    }

    Reader reader(data);
    Palette result{};
    for (auto& color : result) {
        color.r = vga_channel_to_8(reader.u8());
        color.g = vga_channel_to_8(reader.u8());
        color.b = vga_channel_to_8(reader.u8());
        color.a = 0xffu;
    }
    return result;
}

Palette parse_vga_palette(ByteSpan data) {
    const std::vector<Chunk> top_level = parse_chunks(data);
    const Chunk* pal = find_unique_chunk(top_level, "PAL");
    if (pal == nullptr) {
        throw FormatError("palette resource has no PAL chunk");
    }

    const std::vector<Chunk> subchunks = parse_chunks(pal->payload);
    const Chunk* vga = find_unique_chunk(subchunks, "VGA");
    if (vga == nullptr) {
        throw FormatError("PAL resource has no VGA chunk");
    }
    return decode_vga_palette(vga->payload);
}

} // namespace tim
