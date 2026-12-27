#include "../src/core/bitmap.h"
#include "../src/core/palette.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using tim::Bytes;
using Pixel = std::optional<std::uint8_t>;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            throw std::runtime_error(                                          \
                std::string("check failed: ") + #condition + " at line " +    \
                std::to_string(__LINE__));                                     \
        }                                                                      \
    } while (false)

Pixel pixel(unsigned int value) {
    return static_cast<std::uint8_t>(value);
}

std::vector<Pixel> pixels(std::initializer_list<Pixel> values) {
    return std::vector<Pixel>(values);
}

void append_u16(Bytes& data, std::uint16_t value) {
    data.push_back(static_cast<std::uint8_t>(value));
    data.push_back(static_cast<std::uint8_t>(value >> 8));
}

void append_u32(Bytes& data, std::uint32_t value) {
    data.push_back(static_cast<std::uint8_t>(value));
    data.push_back(static_cast<std::uint8_t>(value >> 8));
    data.push_back(static_cast<std::uint8_t>(value >> 16));
    data.push_back(static_cast<std::uint8_t>(value >> 24));
}

Bytes join(std::initializer_list<Bytes> parts) {
    Bytes result;
    for (const auto& part : parts) {
        result.insert(result.end(), part.begin(), part.end());
    }
    return result;
}

Bytes make_chunk(
    std::string_view id,
    const Bytes& payload,
    bool container = false) {
    if (id.size() != 3) {
        throw std::invalid_argument("test chunk IDs must contain three characters");
    }

    Bytes result;
    for (const char c : id) {
        result.push_back(static_cast<std::uint8_t>(c));
    }
    result.push_back(static_cast<std::uint8_t>(':'));
    std::uint32_t stored_size = static_cast<std::uint32_t>(payload.size());
    if (container) {
        stored_size |= 0x80000000u;
    }
    append_u32(result, stored_size);
    result.insert(result.end(), payload.begin(), payload.end());
    return result;
}

Bytes make_inf(const std::vector<std::pair<std::uint16_t, std::uint16_t>>& dimensions) {
    Bytes result;
    append_u16(result, static_cast<std::uint16_t>(dimensions.size()));
    for (const auto& [width, height] : dimensions) {
        (void)height;
        append_u16(result, width);
    }
    for (const auto& [width, height] : dimensions) {
        (void)width;
        append_u16(result, height);
    }
    return result;
}

Bytes make_off(const std::vector<std::uint32_t>& offsets) {
    Bytes result;
    for (const std::uint32_t offset : offsets) {
        append_u32(result, offset);
    }
    return result;
}

Bytes make_bmp(const Bytes& inf, const Bytes& scn, const Bytes& off) {
    return make_chunk(
        "BMP",
        join({
            make_chunk("INF", inf),
            make_chunk("SCN", scn),
            make_chunk("OFF", off),
        }),
        true);
}

template <typename Callback>
void expect_format_error(Callback&& callback, std::string_view context) {
    try {
        callback();
    } catch (const tim::FormatError&) {
        return;
    } catch (...) {
        throw std::runtime_error(std::string(context) + ": wrong exception type");
    }
    throw std::runtime_error(std::string(context) + ": expected tim::FormatError");
}

void append_repeat(Bytes& stream, std::uint32_t count, std::uint8_t color) {
    while (count != 0) {
        const std::uint8_t run = static_cast<std::uint8_t>(std::min(count, 63u));
        stream.push_back(static_cast<std::uint8_t>(0x80u | run));
        stream.push_back(color);
        count -= run;
    }
}

void test_chunk_headers() {
    const Bytes payload{0x11, 0x22, 0x33};
    const Bytes data = join({
        make_chunk("BMP", payload, true),
        make_chunk("INF", Bytes{0x44}),
    });

    const auto chunks = tim::parse_chunks(data);
    CHECK(chunks.size() == 2);
    CHECK(chunks[0].id == "BMP");
    CHECK(chunks[0].size == 3);
    CHECK(chunks[0].container);
    CHECK(chunks[0].offset == 0);
    CHECK(chunks[0].payload.size() == payload.size());
    CHECK(std::equal(
        chunks[0].payload.begin(), chunks[0].payload.end(), payload.begin()));
    CHECK(chunks[1].id == "INF");
    CHECK(chunks[1].size == 1);
    CHECK(!chunks[1].container);
    CHECK(chunks[1].offset == 11);

    const Bytes wrong_colon{'B', 'M', 'P', ';', 0, 0, 0, 0};
    expect_format_error([&] { (void)tim::parse_chunks(wrong_colon); }, "wrong chunk colon");

    const Bytes short_header(7, 0);
    expect_format_error([&] { (void)tim::parse_chunks(short_header); }, "short chunk header");

    Bytes truncated = make_chunk("INF", Bytes{1, 2, 3});
    truncated.pop_back();
    expect_format_error([&] { (void)tim::parse_chunks(truncated); }, "truncated chunk payload");

    Bytes trailing = make_chunk("INF", Bytes{});
    trailing.push_back(0);
    expect_format_error([&] { (void)tim::parse_chunks(trailing); }, "trailing chunk bytes");

    const Bytes invalid_id{'B', 0, 'P', ':', 0, 0, 0, 0};
    expect_format_error([&] { (void)tim::parse_chunks(invalid_id); }, "invalid chunk ID");
}

void test_scn_all_commands() {
    const Bytes stream{
        0x05,             // addValue
        0x42,             // short skip: two transparent pixels
        0x83, 0x01,       // repeat three pixels: 1 + addValue
        0xc3, 0x23, 0x40, // copy three nibbles: 2, 3, 4 (low padding ignored)
        0x08,             // line skip: width 8, now at row 1 column 0
        0xc4, 0x12, 0x34, // copy four nibbles: 1, 2, 3, 4
        0x42,             // short skip: two transparent pixels
        0x82, 0x00,       // repeat two pixels: 0 + addValue
        0x08,             // line skip to row 2
        0x40,             // terminator
    };

    const auto image = tim::decode_scn(stream, 8, 3);
    CHECK(image.width == 8);
    CHECK(image.height == 3);
    CHECK(image.add_value == 5);
    CHECK(image.compressed_offset == 0);
    CHECK(image.compressed_size == stream.size());
    CHECK(image.pixels == pixels({
        std::nullopt, std::nullopt, pixel(6), pixel(6), pixel(6), pixel(7), pixel(8), pixel(9),
        pixel(6), pixel(7), pixel(8), pixel(9), std::nullopt, std::nullopt, pixel(5), pixel(5),
        std::nullopt, std::nullopt, std::nullopt, std::nullopt,
        std::nullopt, std::nullopt, std::nullopt, std::nullopt,
    }));
}

void test_scn_transparency_and_terminators() {
    const auto zero = tim::decode_scn(Bytes{0x00, 0x81, 0x00, 0x40}, 2, 1);
    CHECK(zero.pixels == pixels({pixel(0), std::nullopt}));

    const auto empty = tim::decode_scn(Bytes{0xff, 0x40}, 1, 1);
    CHECK(empty.add_value == 0xff);
    CHECK(empty.pixels == pixels({std::nullopt}));

    // 0x00 is a line skip, not a terminator; 0x40 terminates the image.
    const Bytes full_line_then_end{0xff, 0x00, 0x40};
    const auto skipped = tim::decode_scn(full_line_then_end, 2, 2);
    CHECK(skipped.compressed_size == full_line_then_end.size());
    CHECK(skipped.pixels == pixels({std::nullopt, std::nullopt, std::nullopt, std::nullopt}));

    // Bytes after the terminator belong to the enclosing OFF slice, not this image.
    const auto trailing = tim::decode_scn(Bytes{0x00, 0x40, 0xaa, 0xbb}, 1, 1);
    CHECK(trailing.compressed_size == 2);

    // DOS resources can position the cursor beyond the last line immediately
    // before the terminator. This is valid only because no output follows it.
    const auto final_skip = tim::decode_scn(
        Bytes{0x00, 0x82, 0x01, 0x00, 0x40}, 2, 1);
    CHECK(final_skip.pixels == pixels({pixel(1), pixel(1)}));
}

void test_scn_extended_line_skip() {
    // 4095 = 0x3f | (0x3f << 6), exercising all twelve value bits.
    constexpr std::uint16_t width = 4095;
    Bytes stream{0x03};
    append_repeat(stream, width, 0x01);
    stream.insert(stream.end(), {0x3f, 0x3f});
    stream.insert(stream.end(), {0xc1, 0xa0, 0x40});

    const auto image = tim::decode_scn(stream, width, 2);
    CHECK(image.pixels.size() == static_cast<std::size_t>(width) * 2);
    CHECK(image.pixels[0] == pixel(4));
    CHECK(image.pixels[width - 1] == pixel(4));
    CHECK(image.pixels[width] == pixel(13));
    CHECK(image.pixels[width + 1] == std::nullopt);
    CHECK(image.compressed_size == stream.size());

    // A zero low six bits does not prevent extension when the next value is nonzero.
    Bytes zero_low{0x00};
    append_repeat(zero_low, 64, 0x02);
    zero_low.insert(zero_low.end(), {0x00, 0x01, 0xc1, 0x30, 0x40});
    const auto zero_low_image = tim::decode_scn(zero_low, 64, 2);
    CHECK(zero_low_image.pixels[0] == pixel(2));
    CHECK(zero_low_image.pixels[64] == pixel(3));
    CHECK(zero_low_image.pixels[65] == std::nullopt);
}

void test_scn_zero_value_ambiguity() {
    const Bytes stream{
        0x00,
        0x84, 0x01, // Fill row 0.
        0x04,       // Line skip of four; the following zero is not an extension.
        0x00,       // A separate full-line skip over row 1.
        0x81, 0x02, // One pixel at row 2 column 0.
        0x40,
    };
    const auto image = tim::decode_scn(stream, 4, 4);
    CHECK(image.pixels == pixels({
        pixel(1), pixel(1), pixel(1), pixel(1),
        std::nullopt, std::nullopt, std::nullopt, std::nullopt,
        pixel(2), std::nullopt, std::nullopt, std::nullopt,
        std::nullopt, std::nullopt, std::nullopt, std::nullopt,
    }));
}

void test_scn_malformed() {
    expect_format_error([] { (void)tim::decode_scn(Bytes{}, 1, 1); }, "empty SCN");
    expect_format_error([] { (void)tim::decode_scn(Bytes{0}, 1, 1); }, "missing SCN command");
    expect_format_error(
        [] { (void)tim::decode_scn(Bytes{0, 0x81}, 1, 1); }, "truncated repeat");
    expect_format_error(
        [] { (void)tim::decode_scn(Bytes{0, 0xc3, 0x12}, 3, 1); }, "truncated copy");
    expect_format_error(
        [] { (void)tim::decode_scn(Bytes{0, 0x41}, 2, 1); }, "missing terminator");
    expect_format_error(
        [] { (void)tim::decode_scn(Bytes{0, 0x81, 0x10, 0x40}, 1, 1); }, "wide repeat color");
    expect_format_error(
        [] { (void)tim::decode_scn(Bytes{0xff, 0x81, 0x01, 0x40}, 1, 1); },
        "repeat addValue overflow");
    expect_format_error(
        [] { (void)tim::decode_scn(Bytes{0xfa, 0xc1, 0x60, 0x40}, 1, 1); },
        "copy addValue overflow");
    expect_format_error(
        [] { (void)tim::decode_scn(Bytes{0, 0x83, 0x01, 0x40}, 2, 1); },
        "repeat output overflow");
    expect_format_error(
        [] { (void)tim::decode_scn(Bytes{0, 0xc3, 0x10, 0x20, 0x40}, 2, 1); },
        "copy output overflow");
    expect_format_error(
        [] { (void)tim::decode_scn(Bytes{0, 0x43, 0x40}, 2, 1); },
        "short-skip output overflow");
    expect_format_error(
        [] { (void)tim::decode_scn(Bytes{0, 0x83, 0x01, 0x40}, 2, 2); },
        "scanline crossing");
    expect_format_error(
        [] { (void)tim::decode_scn(Bytes{0, 0x3f, 0x40}, 2, 1); },
        "negative line skip");
    expect_format_error(
        [] {
            (void)tim::decode_scn(Bytes{0, 0x82, 0x01, 0x00, 0x81, 0x01, 0x40}, 2, 1);
        },
        "line-skip overflow followed by output");
    expect_format_error([] { (void)tim::decode_scn(Bytes{0, 0x40}, 0, 1); }, "zero width");
    expect_format_error([] { (void)tim::decode_scn(Bytes{0, 0x40}, 1, 0); }, "zero height");
    expect_format_error(
        [] { (void)tim::decode_scn(Bytes{0, 0x40}, 3, 2, 5); }, "pixel budget");
}

void test_bmp_decode() {
    const Bytes first{0x10, 0x81, 0x01, 0x40};
    const Bytes second{0x20, 0xc1, 0x30, 0x00, 0x40};
    const Bytes scn = join({first, second});
    const Bytes data = make_bmp(
        make_inf({{2, 1}, {1, 2}}),
        scn,
        make_off({0, static_cast<std::uint32_t>(first.size())}));

    const auto bitmap = tim::decode_bmp(data);
    CHECK(bitmap.images.size() == 2);

    const auto& a = bitmap.images[0];
    CHECK(a.width == 2);
    CHECK(a.height == 1);
    CHECK(a.compressed_offset == 0);
    CHECK(a.compressed_size == first.size());
    CHECK(a.pixels == pixels({pixel(0x11), std::nullopt}));

    const auto& b = bitmap.images[1];
    CHECK(b.width == 1);
    CHECK(b.height == 2);
    CHECK(b.compressed_offset == first.size());
    CHECK(b.compressed_size == second.size());
    CHECK(b.pixels == pixels({pixel(0x23), std::nullopt}));

    bool bad_coordinate = false;
    try {
        (void)b.at(1, 0);
    } catch (const std::out_of_range&) {
        bad_coordinate = true;
    }
    CHECK(bad_coordinate);
}

void test_bmp_malformed() {
    const Bytes inf = make_inf({{1, 1}});
    const Bytes scn{0x00, 0x40};
    const Bytes off = make_off({0});

    expect_format_error(
        [&] { (void)tim::decode_bmp(make_bmp(make_inf({{1, 1}, {1, 1}}), scn, off)); },
        "INF/OFF count mismatch");

    Bytes long_inf = inf;
    long_inf.push_back(0);
    expect_format_error(
        [&] { (void)tim::decode_bmp(make_bmp(long_inf, scn, off)); }, "INF trailing data");

    Bytes short_inf = inf;
    short_inf.pop_back();
    expect_format_error(
        [&] { (void)tim::decode_bmp(make_bmp(short_inf, scn, off)); }, "INF truncated arrays");

    Bytes long_off = off;
    long_off.push_back(0);
    expect_format_error(
        [&] { (void)tim::decode_bmp(make_bmp(inf, scn, long_off)); }, "OFF size mismatch");

    expect_format_error(
        [&] { (void)tim::decode_bmp(make_bmp(inf, scn, make_off({1}))); },
        "first offset nonzero");
    expect_format_error(
        [&] { (void)tim::decode_bmp(make_bmp(inf, scn, make_off({3}))); },
        "offset outside SCN");

    const Bytes two_images = join({scn, scn});
    expect_format_error(
        [&] {
            (void)tim::decode_bmp(make_bmp(
                make_inf({{1, 1}, {1, 1}}), two_images, make_off({0, 0})));
        },
        "duplicate offsets");
    expect_format_error(
        [&] {
            (void)tim::decode_bmp(make_bmp(
                make_inf({{1, 1}, {1, 1}}), two_images, make_off({0, 3})));
        },
        "offset at SCN end");

    expect_format_error(
        [&] {
            (void)tim::decode_bmp(make_bmp(
                make_inf({{1, 1}, {1, 1}, {1, 1}}),
                Bytes(12, 0),
                make_off({0, 3, 2})));
        },
        "decreasing offsets");

    const Bytes missing_off = make_chunk(
        "BMP", join({make_chunk("INF", inf), make_chunk("SCN", scn)}), true);
    expect_format_error([&] { (void)tim::decode_bmp(missing_off); }, "missing OFF");

    const Bytes duplicate_inf = make_chunk(
        "BMP",
        join({
            make_chunk("INF", inf),
            make_chunk("INF", inf),
            make_chunk("SCN", scn),
            make_chunk("OFF", off),
        }),
        true);
    expect_format_error([&] { (void)tim::decode_bmp(duplicate_inf); }, "duplicate INF");

    expect_format_error(
        [&] { (void)tim::decode_bmp(make_chunk("PAL", Bytes{})); }, "missing BMP");
    expect_format_error(
        [&] { (void)tim::decode_bmp(make_bmp(inf, Bytes{0, 0x81}, off)); },
        "truncated BMP subimage");
    expect_format_error(
        [&] { (void)tim::decode_bmp(make_bmp(make_inf({{0, 1}}), scn, off)); },
        "zero-sized BMP subimage");

    const Bytes two_valid = make_bmp(
        make_inf({{2, 1}, {1, 2}}),
        join({
            Bytes{0x10, 0x81, 0x01, 0x40},
            Bytes{0x20, 0xc1, 0x30, 0x00, 0x40},
        }),
        make_off({0, 4}));
    expect_format_error([&] { (void)tim::decode_bmp(two_valid, 3); }, "BMP total pixel budget");
}

Bytes sample_vga_payload() {
    Bytes data(tim::vga_palette_payload_size, 0);
    data[0] = 0;
    data[1] = 1;
    data[2] = 63;
    data[3] = 32;
    data[4] = 16;
    data[5] = 2;
    data[765] = 63;
    data[766] = 63;
    data[767] = 63;
    return data;
}

void test_palette_conversion() {
    CHECK(tim::vga_channel_to_8(0) == 0);
    CHECK(tim::vga_channel_to_8(1) == 4);
    CHECK(tim::vga_channel_to_8(16) == 65);
    CHECK(tim::vga_channel_to_8(32) == 130);
    CHECK(tim::vga_channel_to_8(63) == 255);

    const Bytes raw = sample_vga_payload();
    const auto palette = tim::decode_vga_palette(raw);
    const tim::Rgba8 first{0, 4, 255, 255};
    const tim::Rgba8 second{130, 65, 8, 255};
    const tim::Rgba8 white{255, 255, 255, 255};
    CHECK(palette[0] == first);
    CHECK(palette[1] == second);
    CHECK(palette[255] == white);

    const Bytes chunked = make_chunk(
        "PAL",
        join({
            make_chunk("VGA", raw),
            make_chunk("EGA", Bytes{0, 1, 2}),
        }),
        true);
    CHECK(tim::parse_vga_palette(chunked) == palette);
}

void test_palette_malformed() {
    expect_format_error([] { (void)tim::vga_channel_to_8(64); }, "seven-bit VGA channel");

    Bytes truncated = sample_vga_payload();
    truncated.pop_back();
    expect_format_error([&] { (void)tim::decode_vga_palette(truncated); }, "short VGA palette");

    Bytes trailing = sample_vga_payload();
    trailing.push_back(0);
    expect_format_error([&] { (void)tim::decode_vga_palette(trailing); }, "long VGA palette");

    Bytes bad_channel = sample_vga_payload();
    bad_channel[10] = 0x40;
    expect_format_error([&] { (void)tim::decode_vga_palette(bad_channel); }, "invalid VGA channel");

    const Bytes missing_vga = make_chunk(
        "PAL", make_chunk("EGA", Bytes{0, 1, 2}), true);
    expect_format_error([&] { (void)tim::parse_vga_palette(missing_vga); }, "missing VGA");

    const Bytes raw = sample_vga_payload();
    const Bytes duplicate_vga = make_chunk(
        "PAL",
        join({make_chunk("VGA", raw), make_chunk("VGA", raw)}),
        true);
    expect_format_error([&] { (void)tim::parse_vga_palette(duplicate_vga); }, "duplicate VGA");

    Bytes truncated_chunk = make_chunk("VGA", raw);
    truncated_chunk.pop_back();
    const Bytes bad_pal = make_chunk("PAL", truncated_chunk, true);
    expect_format_error([&] { (void)tim::parse_vga_palette(bad_pal); }, "truncated VGA chunk");
}

} // namespace

int main() {
    struct Test {
        std::string_view name;
        void (*function)();
    };
    const Test tests[]{
        {"chunk headers", test_chunk_headers},
        {"SCN commands", test_scn_all_commands},
        {"SCN transparency and terminators", test_scn_transparency_and_terminators},
        {"SCN extended line skip", test_scn_extended_line_skip},
        {"SCN zero-value ambiguity", test_scn_zero_value_ambiguity},
        {"malformed SCN", test_scn_malformed},
        {"BMP decode", test_bmp_decode},
        {"malformed BMP", test_bmp_malformed},
        {"palette conversion", test_palette_conversion},
        {"malformed palette", test_palette_malformed},
    };

    int failures = 0;
    for (const auto& test : tests) {
        try {
            test.function();
            std::cout << "[PASS] " << test.name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "[FAIL] " << test.name << ": " << error.what() << '\n';
        }
    }

    if (failures != 0) {
        std::cerr << failures << " test group(s) failed\n";
        return 1;
    }
    std::cout << "All " << std::size(tests) << " test groups passed\n";
    return 0;
}
