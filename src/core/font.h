#pragma once

#include "binary_reader.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace tim {

struct Glyph {
    std::uint8_t width = 0;
    std::vector<bool> pixels; // Row-major, width * font height.
};

// Proportional Dynamix font (FNT chunk whose first byte is 0xFF).
struct Font {
    std::uint8_t max_width = 0;
    std::uint8_t height = 0;
    std::uint8_t baseline = 0;
    std::uint8_t first_char = 0;
    std::vector<Glyph> glyphs;

    // nullptr when the font has no glyph for this character.
    const Glyph* find(char character) const noexcept;
    std::size_t text_width(std::string_view text) const noexcept;
};

Font parse_font(ByteSpan data);

} // namespace tim
