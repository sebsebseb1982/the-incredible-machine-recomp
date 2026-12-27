#pragma once

#include "binary_reader.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace tim {

struct Rgba8 {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 0;

    bool operator==(const Rgba8&) const = default;
};

using Palette = std::array<Rgba8, 256>;
inline constexpr std::size_t vga_palette_payload_size = 256u * 3u;

// Converts one VGA DAC channel (0..63) to eight bits.
std::uint8_t vga_channel_to_8(std::uint8_t value);

// Decodes exactly 256*3 raw VGA channel bytes to opaque RGBA8 entries.
Palette decode_vga_palette(ByteSpan data);

// Finds a VGA subchunk inside a chunked PAL resource and decodes it.
Palette parse_vga_palette(ByteSpan data);

} // namespace tim
