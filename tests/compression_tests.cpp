#include "../src/core/bitmap.h"
#include "../src/core/compression.h"
#include "../src/core/font.h"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using tim::Bytes;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            throw std::runtime_error(                                          \
                std::string("check failed: ") + #condition + " at line " +    \
                std::to_string(__LINE__));                                     \
        }                                                                      \
    } while (false)

template <typename Exception, typename Function>
bool throws(Function function) {
    try {
        function();
    } catch (const Exception&) {
        return true;
    }
    return false;
}

void append_u16(Bytes& data, unsigned value) {
    data.push_back(static_cast<std::uint8_t>(value));
    data.push_back(static_cast<std::uint8_t>(value >> 8));
}

void append_u32(Bytes& data, std::uint32_t value) {
    append_u16(data, value & 0xffffu);
    append_u16(data, value >> 16);
}

Bytes make_chunk(std::string_view id, const Bytes& payload, bool container = false) {
    Bytes result(id.begin(), id.end());
    result.push_back(':');
    append_u32(result, static_cast<std::uint32_t>(payload.size()) |
                           (container ? 0x80000000u : 0u));
    result.insert(result.end(), payload.begin(), payload.end());
    return result;
}

Bytes make_block(std::uint8_t type, std::size_t size, const Bytes& data) {
    Bytes result{type};
    append_u32(result, static_cast<std::uint32_t>(size));
    result.insert(result.end(), data.begin(), data.end());
    return result;
}

// Independent bit writer: codes are placed bit by bit, LSB first.
class CodeWriter {
public:
    void put(unsigned code, unsigned width) {
        for (unsigned i = 0; i < width; ++i) {
            if (bit_ % 8 == 0) {
                data_.push_back(0);
            }
            if (((code >> i) & 1u) != 0) {
                data_.back() = static_cast<std::uint8_t>(data_.back() | (1u << (bit_ % 8)));
            }
            ++bit_;
        }
    }
    const Bytes& data() const { return data_; }

private:
    Bytes data_;
    std::size_t bit_ = 0;
};

void test_rle() {
    const Bytes packed{0x83, 'a', 0x02, 'b', 'c', 0x00, 0x81, 'd'};
    CHECK(tim::decode_rle(packed, 6) == (Bytes{'a', 'a', 'a', 'b', 'c', 'd'}));
    CHECK(tim::decode_rle(Bytes{}, 0).empty());
    CHECK(throws<tim::FormatError>([&] { tim::decode_rle(packed, 5); }));
    CHECK(throws<tim::FormatError>([&] { tim::decode_rle(packed, 7); }));
    for (std::size_t length = 0; length < packed.size(); ++length) {
        const Bytes truncated(packed.begin(), packed.begin() + static_cast<std::ptrdiff_t>(length));
        CHECK(throws<tim::FormatError>([&] { tim::decode_rle(truncated, 6); }));
    }
}

void test_lzw_dictionary() {
    CodeWriter writer;
    writer.put('a', 9);
    writer.put('b', 9);  // defines 257 = "ab"
    writer.put(257, 9);  // defines 258 = "ba"
    writer.put(259, 9);  // not defined yet: "ab" + 'a'
    const Bytes expected{'a', 'b', 'a', 'b', 'a', 'b', 'a'};
    CHECK(tim::decode_lzw(writer.data(), expected.size()) == expected);
    CHECK(throws<tim::FormatError>([&] { tim::decode_lzw(writer.data(), 6); }));
    CHECK(throws<tim::FormatError>([&] { tim::decode_lzw(writer.data(), 9); }));

    CodeWriter bad_first;
    bad_first.put(300, 9);
    CHECK(throws<tim::FormatError>([&] { tim::decode_lzw(bad_first.data(), 1); }));

    CodeWriter bad_code;
    bad_code.put('a', 9);
    bad_code.put(258, 9);
    CHECK(throws<tim::FormatError>([&] { tim::decode_lzw(bad_code.data(), 3); }));
}

void test_lzw_clear_realigns() {
    CodeWriter writer;
    writer.put('a', 9);
    writer.put(256, 9);
    for (int i = 0; i < 6; ++i) {
        writer.put(0x1ff, 9); // padding up to eight codes, never interpreted
    }
    writer.put('z', 9);
    writer.put(257, 9);
    CHECK(tim::decode_lzw(writer.data(), 4) == (Bytes{'a', 'z', 'z', 'z'}));
}

// Literals only, without any clear: exercises each width change and a dictionary
// that is full and stays frozen.
void test_lzw_growth_and_full_dictionary() {
    CodeWriter writer;
    Bytes expected;
    unsigned width = 9;
    unsigned next = 257;
    for (unsigned i = 0; i < 6000; ++i) {
        const auto value = static_cast<std::uint8_t>((i * 7) ^ (i >> 5));
        expected.push_back(value);
        writer.put(value, width);
        if (i != 0 && next < 4096) {
            ++next;
            if (next == (1u << width) && width < 12) {
                ++width;
            }
        }
    }
    CHECK(width == 12 && next == 4096);
    CHECK(tim::decode_lzw(writer.data(), expected.size()) == expected);
}

// The usual LZHUF compressor, with a naive search of the strings.
class LzhufEncoder {
public:
    LzhufEncoder() {
        for (int i = 0; i < symbols; ++i) {
            count_[i] = 1;
            son_[i] = i + nodes;
            parent_[i + nodes] = i;
        }
        for (int i = 0, j = symbols; j <= root; i += 2, ++j) {
            count_[j] = count_[i] + count_[i + 1];
            son_[j] = i;
            parent_[i] = parent_[i + 1] = j;
        }
        count_[nodes] = 0xffff;
    }

    Bytes encode(const Bytes& data) {
        for (std::size_t at = 0; at < data.size();) {
            std::size_t length = 0;
            std::size_t distance = 0;
            for (std::size_t back = 1; back <= std::min<std::size_t>(at, 4096); ++back) {
                std::size_t same = 0;
                while (same < 60 && at + same < data.size() &&
                       data[at + same] == data[at + same - back]) {
                    ++same;
                }
                if (same > length) {
                    length = same;
                    distance = back;
                }
            }
            if (length < 3) {
                put_symbol(data[at++]);
            } else {
                put_symbol(static_cast<int>(256 + length - 3));
                put_distance(distance - 1);
                at += length;
            }
        }
        return bits_;
    }

    int rebuilds() const { return rebuilds_; }

private:
    static constexpr int symbols = 314;
    static constexpr int nodes = 2 * symbols - 1;
    static constexpr int root = nodes - 1;

    void put_bit(bool bit) {
        if (used_++ % 8 == 0) {
            bits_.push_back(0);
        }
        bits_.back() = static_cast<std::uint8_t>(bits_.back() | (bit ? 0x80 >> (used_ - 1) % 8 : 0));
    }

    void put_symbol(int symbol) {
        std::string code; // Siblings are an even node, 0, then an odd one, 1.
        for (int node = parent_[symbol + nodes]; node != root; node = parent_[node]) {
            code.insert(code.begin(), (node & 1) != 0 ? '1' : '0');
        }
        for (const char bit : code) {
            put_bit(bit == '1');
        }
        update(symbol);
    }

    void put_distance(std::size_t distance) {
        // Lengths of the codes of the 64 values of the upper bits, in order.
        const auto upper = static_cast<unsigned>(distance >> 6);
        unsigned code = 0;
        unsigned width = 0;
        for (unsigned i = 0; i <= upper; ++i) {
            const unsigned next = i < 1 ? 3 : i < 4 ? 4 : i < 12 ? 5 : i < 24 ? 6 : i < 48 ? 7 : 8;
            code = i == 0 ? 0 : (code + 1) << (next - width);
            width = next;
        }
        for (unsigned i = width; i-- > 0;) {
            put_bit((code >> i & 1) != 0);
        }
        for (unsigned i = 6; i-- > 0;) {
            put_bit((distance >> i & 1) != 0);
        }
    }

    void update(int symbol) {
        if (count_[root] == 0x8000) {
            rebuild();
        }
        // The leaf may be at node 0; past it, 0 is the parent of the root.
        for (int c = parent_[symbol + nodes], first = 1; first || c != 0; c = parent_[c]) {
            first = 0;
            const unsigned k = ++count_[c];
            int l = c + 1;
            if (k <= count_[l]) {
                continue;
            }
            while (k > count_[l + 1]) {
                ++l;
            }
            count_[c] = count_[l];
            count_[l] = k;
            const int i = son_[c];
            const int j = son_[l];
            parent_[i] = l;
            if (i < nodes) parent_[i + 1] = l;
            son_[l] = i;
            parent_[j] = c;
            if (j < nodes) parent_[j + 1] = c;
            son_[c] = j;
            c = l;
        }
    }

    void rebuild() {
        ++rebuilds_;
        // Nodes in increasing order; a new one goes after those which weigh the same.
        std::vector<std::pair<unsigned, int>> sorted;
        for (int i = 0; i < nodes; ++i) {
            if (son_[i] >= nodes) {
                sorted.emplace_back((count_[i] + 1) / 2, son_[i]);
            }
        }
        for (std::size_t i = 0; sorted.size() < nodes; i += 2) {
            const unsigned sum = sorted[i].first + sorted[i + 1].first;
            auto place = sorted.end();
            while (sum < std::prev(place)->first) {
                --place;
            }
            sorted.insert(place, {sum, static_cast<int>(i)});
        }
        for (int i = 0; i < nodes; ++i) {
            const auto& [count, son] = sorted[static_cast<std::size_t>(i)];
            count_[i] = count;
            son_[i] = son;
            parent_[son] = i;
            if (son < nodes) parent_[son + 1] = i;
        }
    }

    unsigned count_[nodes + 1]{};
    int son_[nodes]{};
    int parent_[nodes + symbols]{};
    Bytes bits_;
    unsigned used_ = 0;
    int rebuilds_ = 0;
};

void test_lzhuf() {
    // As at the start of every sound of the game: the first bytes of a fresh tree.
    CHECK(tim::decode_lzhuf(Bytes{0x10, 0xc6, 0x46, 0x00}, 2) == (Bytes{0x84, 0x00}));
    CHECK(throws<tim::FormatError>([] { tim::decode_lzhuf(Bytes{0x10}, 2); }));
    CHECK(tim::decode_lzhuf(Bytes{}, 0).empty());

    Bytes data;
    unsigned random = 1;
    while (data.size() < 60000) {
        random = random * 1103515245 + 12345;
        const unsigned value = random >> 16;
        if (value % 5 == 0 && data.size() > 5000) {
            const std::size_t from = data.size() - 1 - (value * 7u) % 4096;
            for (std::size_t i = 0; i < 3 + value % 60; ++i) {
                data.push_back(data[from + i]);
            }
        } else {
            data.push_back(static_cast<std::uint8_t>(value % 11 * (value % 17)));
        }
    }
    data.resize(60000);
    LzhufEncoder encoder;
    const auto packed = encoder.encode(data);
    CHECK(encoder.rebuilds() == 0);
    CHECK(tim::decode_lzhuf(packed, data.size()) == data);
    CHECK(throws<tim::FormatError>([&] { tim::decode_lzhuf(packed, data.size() + 9); }));
    CHECK(throws<tim::FormatError>([&] { tim::decode_lzhuf(packed, data.size() - 99); }));

    // Enough symbols for the counts of the tree to be halved.
    Bytes noise;
    while (noise.size() < 40000) {
        random = random * 1103515245 + 12345;
        noise.push_back(static_cast<std::uint8_t>((random >> 16) * (random >> 24) >> 5));
    }
    LzhufEncoder long_encoder;
    const auto packed_noise = long_encoder.encode(noise);
    CHECK(long_encoder.rebuilds() > 0);
    CHECK(tim::decode_lzhuf(packed_noise, noise.size()) == noise);
}

void test_block() {
    CHECK(tim::decompress_block(make_block(0, 2, {1, 2})) == (Bytes{1, 2}));
    CHECK(tim::decompress_block(make_block(1, 2, {0x82, 9})) == (Bytes{9, 9}));
    CHECK(throws<tim::FormatError>([] { tim::decompress_block(make_block(0, 3, {1, 2})); }));
    CHECK(throws<tim::FormatError>([] { tim::decompress_block(make_block(3, 1, {})); }));
    CHECK(throws<tim::FormatError>([] { tim::decompress_block(make_block(4, 1, {0})); }));
    CHECK(throws<tim::FormatError>([] { tim::decompress_block(make_block(1, 11, {0x8b, 1}), 10); }));
    CHECK(throws<tim::FormatError>([] { tim::decompress_block(Bytes{0, 1, 0}); }));
}

Bytes make_bin_bmp(const Bytes& packed_pixels, unsigned second_width = 4) {
    Bytes inf;
    append_u16(inf, 2);
    append_u16(inf, 2);
    append_u16(inf, second_width);
    append_u16(inf, 2);
    append_u16(inf, 1);
    Bytes payload = make_chunk("INF", inf);
    const Bytes bin = make_chunk("BIN", make_block(0, packed_pixels.size(), packed_pixels));
    payload.insert(payload.end(), bin.begin(), bin.end());
    return make_chunk("BMP", payload, true);
}

void test_bin_bmp() {
    const auto set = tim::decode_bmp(make_bin_bmp({0x01, 0x23, 0x45, 0x6f}));
    CHECK(set.images.size() == 2);
    CHECK(set.images[0].width == 2 && set.images[0].height == 2);
    CHECK(set.images[0].at(0, 0) == std::uint8_t{0}); // index 0, not transparent
    CHECK(set.images[0].at(1, 1) == std::uint8_t{3});
    CHECK(set.images[1].width == 4 && set.images[1].at(3, 0) == std::uint8_t{15});
    CHECK(throws<tim::FormatError>([] { tim::decode_bmp(make_bin_bmp({1, 2, 3})); }));
    CHECK(throws<tim::FormatError>([] { tim::decode_bmp(make_bin_bmp({1, 2, 3, 4, 5})); }));
    CHECK(throws<tim::UnsupportedFormat>([] { tim::decode_bmp(make_bin_bmp({1, 2, 3}, 3)); }));
    CHECK(throws<tim::FormatError>([] { tim::decode_bmp(make_bin_bmp({1, 2, 3, 4}), 7); }));
    CHECK(tim::decode_bmp(make_bin_bmp({1, 2, 3, 4}), 8).images.size() == 2);
}

void test_scr() {
    Bytes dim;
    append_u16(dim, 4);
    append_u16(dim, 2);
    Bytes payload = make_chunk("DIM", dim);
    const Bytes bin = make_chunk("BIN", make_block(1, 4, {0x84, 0xa5}));
    payload.insert(payload.end(), bin.begin(), bin.end());
    const Bytes data = make_chunk("SCR", payload, true);
    const auto image = tim::decode_scr(data);
    CHECK(image.width == 4 && image.height == 2 && image.pixels.size() == 8);
    CHECK(image.at(2, 1) == std::uint8_t{10} && image.at(3, 1) == std::uint8_t{5});
    CHECK(throws<tim::FormatError>([&] { tim::decode_scr(data, 7); }));
    CHECK(throws<tim::FormatError>([&] { tim::decode_scr(make_chunk("SCR", bin, true)); }));
}

Bytes make_font(unsigned second_offset = 2) {
    Bytes body;
    append_u16(body, 0);
    append_u16(body, second_offset);
    body.insert(body.end(), {3, 9});                // widths
    body.insert(body.end(), {0xa0, 0x40});          // 'A': "#.#", ".#."
    body.insert(body.end(), {0x80, 0x80, 0x00, 0x80}); // 'B': 9 pixels, 2 bytes per row
    Bytes payload{0xff, 9, 2, 1, 'A', 2};
    append_u16(payload, static_cast<unsigned>(body.size()));
    const Bytes block = make_block(0, body.size(), body);
    payload.insert(payload.end(), block.begin(), block.end());
    return make_chunk("FNT", payload);
}

void test_font() {
    const auto font = tim::parse_font(make_font());
    CHECK(font.height == 2 && font.baseline == 1 && font.glyphs.size() == 2);
    CHECK(font.find('A')->pixels == (std::vector<bool>{true, false, true, false, true, false}));
    CHECK(font.find('B')->pixels[0] && font.find('B')->pixels[8]);
    CHECK(!font.find('B')->pixels[9] && font.find('B')->pixels[17]);
    CHECK(font.find('@') == nullptr && font.find('C') == nullptr);
    CHECK(font.text_width("AB?A") == 15);
    CHECK(throws<tim::FormatError>([] { tim::parse_font(make_font(3)); }));

    Bytes fixed = make_font();
    fixed[8] = 8; // not the proportional marker
    CHECK(throws<tim::UnsupportedFormat>([&] { tim::parse_font(fixed); }));
}

} // namespace

int main() {
    const struct {
        const char* name;
        void (*function)();
    } tests[] = {
        {"RLE", test_rle},
        {"LZW dictionary", test_lzw_dictionary},
        {"LZW clear realigns", test_lzw_clear_realigns},
        {"LZW growth and full dictionary", test_lzw_growth_and_full_dictionary},
        {"LZHUF", test_lzhuf},
        {"packed block", test_block},
        {"BIN BMP", test_bin_bmp},
        {"SCR", test_scr},
        {"font", test_font},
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
    std::cout << std::size(tests) - static_cast<std::size_t>(failures) << '/'
              << std::size(tests) << " test groups passed\n";
    return failures == 0 ? 0 : 1;
}
