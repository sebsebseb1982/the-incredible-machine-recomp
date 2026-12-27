#include "font.h"

#include "bitmap.h"
#include "compression.h"

#include <utility>

namespace tim {

const Glyph* Font::find(char character) const noexcept {
    const auto value = static_cast<std::uint8_t>(character);
    if (value < first_char) {
        return nullptr;
    }
    const std::size_t index = std::size_t{value} - first_char;
    return index < glyphs.size() ? &glyphs[index] : nullptr;
}

std::size_t Font::text_width(std::string_view text) const noexcept {
    std::size_t result = 0;
    for (const char character : text) {
        if (const Glyph* glyph = find(character)) {
            result += glyph->width;
        }
    }
    return result;
}

Font parse_font(ByteSpan data) {
    const std::vector<Chunk> top_level = parse_chunks(data);
    if (top_level.size() != 1 || top_level.front().id != "FNT") {
        throw FormatError("font resource must contain a single FNT chunk");
    }

    Reader header(top_level.front().payload);
    if (header.u8() != 0xffu) {
        throw UnsupportedFormat("only proportional (0xFF) fonts are supported");
    }
    Font font;
    font.max_width = header.u8();
    font.height = header.u8();
    font.baseline = header.u8();
    font.first_char = header.u8();
    const std::size_t count = header.u8();
    const std::size_t declared_size = header.u16le();
    if (font.height == 0 || count == 0) {
        throw FormatError("font has no glyphs");
    }

    const Bytes body = decompress_block(header.span(header.remaining()), 0xffffu);
    if (body.size() != declared_size) {
        throw FormatError("font sizes disagree");
    }

    Reader tables(body);
    std::vector<std::uint16_t> offsets(count);
    for (auto& offset : offsets) {
        offset = tables.u16le();
    }
    const ByteSpan widths = tables.span(count);
    const ByteSpan bits = tables.span(tables.remaining());

    font.glyphs.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        Glyph glyph;
        glyph.width = widths[i];
        if (glyph.width > font.max_width) {
            throw FormatError("glyph is wider than the font maximum");
        }
        const std::size_t stride = (std::size_t{glyph.width} + 7) / 8;
        const std::size_t size = stride * font.height;
        if (offsets[i] > bits.size() || size > bits.size() - offsets[i]) {
            throw FormatError("glyph lies outside the font data");
        }
        const ByteSpan rows = bits.subspan(offsets[i], size);
        glyph.pixels.reserve(std::size_t{glyph.width} * font.height);
        for (std::size_t y = 0; y < font.height; ++y) {
            for (std::size_t x = 0; x < glyph.width; ++x) {
                glyph.pixels.push_back(((rows[y * stride + x / 8] >> (7 - x % 8)) & 1) != 0);
            }
        }
        font.glyphs.push_back(std::move(glyph));
    }
    return font;
}

} // namespace tim
