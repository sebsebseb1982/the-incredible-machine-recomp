#include "compression.h"

#include <algorithm>
#include <array>
#include <string>

namespace tim {
namespace {

constexpr unsigned min_code_bits = 9;
constexpr unsigned max_code_bits = 12;
constexpr std::size_t dictionary_limit = std::size_t{1} << max_code_bits;
constexpr std::uint16_t clear_code = 256;
constexpr std::uint16_t first_free_code = 257;

class CodeReader {
public:
    explicit CodeReader(ByteSpan data) : data_(data) {}

    std::uint16_t read(unsigned width) {
        if (width > data_.size() * 8 - bit_) {
            throw FormatError("LZW stream ends before its declared size");
        }
        std::uint32_t value = 0;
        const std::size_t first = bit_ / 8;
        for (std::size_t i = 0; i < 3 && first + i < data_.size(); ++i) {
            value |= static_cast<std::uint32_t>(data_[first + i]) << (8 * i);
        }
        value >>= bit_ % 8;
        bit_ += width;
        return static_cast<std::uint16_t>(value & ((1u << width) - 1u));
    }

    void start_group() { group_start_ = bit_; }

    void finish_group(unsigned width) {
        const std::size_t group_bits = std::size_t{width} * 8;
        const std::size_t used = (bit_ - group_start_) % group_bits;
        if (used != 0) {
            // An encoder may omit the padding at the very end of the input.
            bit_ = std::min(bit_ + group_bits - used, data_.size() * 8);
        }
    }

    std::size_t bytes_consumed() const { return (bit_ + 7) / 8; }

private:
    ByteSpan data_;
    std::size_t bit_ = 0;
    std::size_t group_start_ = 0;
};

} // namespace

Bytes decode_rle(ByteSpan input, std::size_t output_size) {
    Reader reader(input);
    Bytes output;
    // One control byte plus one value byte yields at most 127 bytes, so a tiny
    // input cannot make this reserve a large buffer.
    output.reserve(std::min(output_size, input.size() * 64));
    while (output.size() < output_size) {
        const std::uint8_t control = reader.u8();
        const std::size_t count = control & 0x7fu;
        if (count > output_size - output.size()) {
            throw FormatError("RLE run exceeds the declared size");
        }
        if ((control & 0x80u) != 0) {
            output.insert(output.end(), count, reader.u8());
        } else {
            const ByteSpan literal = reader.span(count);
            output.insert(output.end(), literal.begin(), literal.end());
        }
    }
    if (!reader.empty()) {
        throw FormatError("RLE stream has bytes after its declared size");
    }
    return output;
}

Bytes decode_lzw(ByteSpan input, std::size_t output_size) {
    std::array<std::uint16_t, dictionary_limit> prefix{};
    std::array<std::uint8_t, dictionary_limit> suffix{};
    std::array<std::uint8_t, dictionary_limit> stack{};

    CodeReader reader(input);
    Bytes output;
    unsigned width = min_code_bits;
    std::size_t next_code = first_free_code;
    bool has_previous = false;
    std::uint16_t previous = 0;
    std::uint8_t previous_first = 0;

    while (output.size() < output_size) {
        const std::uint16_t code = reader.read(width);
        if (code == clear_code) {
            reader.finish_group(width);
            reader.start_group();
            width = min_code_bits;
            next_code = first_free_code;
            has_previous = false;
            continue;
        }

        std::size_t depth = 0;
        std::uint16_t current = code;
        if (!has_previous) {
            if (code > 0xffu) {
                throw FormatError("LZW stream starts with a dictionary code");
            }
        } else if (code >= next_code) {
            if (code != next_code || next_code == dictionary_limit) {
                throw FormatError("LZW code is not in the dictionary yet");
            }
            // The code being defined right now: previous string + its first byte.
            stack[depth++] = previous_first;
            current = previous;
        }
        // Every entry refers to an older one, so this always terminates and
        // depth never exceeds the number of dictionary entries.
        while (current > 0xffu) {
            stack[depth++] = suffix[current];
            current = prefix[current];
        }
        const auto first = static_cast<std::uint8_t>(current);
        stack[depth++] = first;

        if (depth > output_size - output.size()) {
            throw FormatError("LZW string exceeds the declared size");
        }
        while (depth != 0) {
            output.push_back(stack[--depth]);
        }

        if (has_previous && next_code < dictionary_limit) {
            prefix[next_code] = previous;
            suffix[next_code] = first;
            ++next_code;
            if (next_code == (std::size_t{1} << width) && width < max_code_bits) {
                reader.finish_group(width);
                reader.start_group();
                ++width;
            }
        }
        previous = code;
        previous_first = first;
        has_previous = true;
    }

    if (reader.bytes_consumed() != input.size()) {
        throw FormatError("LZW stream has bytes after its declared size");
    }
    return output;
}

namespace {

// Bytes and string lengths, coded by an adaptive Huffman tree.
class AdaptiveTree {
public:
    static constexpr std::size_t symbols = 256 - 2 + 60;

    AdaptiveTree() {
        for (std::size_t i = 0; i < symbols; ++i) {
            frequency_[i] = 1;
            child_[i] = i + nodes;
            parent_[i + nodes] = i;
        }
        for (std::size_t i = 0, j = symbols; j < nodes; i += 2, ++j) {
            frequency_[j] = frequency_[i] + frequency_[i + 1];
            child_[j] = i;
            parent_[i] = parent_[i + 1] = j;
        }
        frequency_[nodes] = 0xffff; // Stops the search of update().
        parent_[root] = 0;
    }

    template <typename ReadBit>
    std::size_t decode(ReadBit read_bit) {
        auto node = child_[root];
        while (node < nodes) {
            node = child_[node + read_bit()];
        }
        update(node);
        return node - nodes;
    }

private:
    static constexpr std::size_t nodes = 2 * symbols - 1;
    static constexpr std::size_t root = nodes - 1;
    static constexpr unsigned most = 0x8000;

    void update(std::size_t leaf) {
        if (frequency_[root] == most) {
            rebuild();
        }
        auto node = parent_[leaf];
        do {
            const auto value = ++frequency_[node];
            auto other = node + 1;
            if (value > frequency_[other]) { // Nodes stay sorted by frequency.
                while (value > frequency_[other + 1]) {
                    ++other;
                }
                frequency_[node] = frequency_[other];
                frequency_[other] = value;
                const auto first = child_[node];
                const auto second = child_[other];
                set_parent(first, other);
                child_[other] = first;
                set_parent(second, node);
                child_[node] = second;
                node = other;
            }
            node = parent_[node];
        } while (node != 0);
    }

    void set_parent(std::size_t child, std::size_t parent) {
        parent_[child] = parent;
        if (child < nodes) {
            parent_[child + 1] = parent;
        }
    }

    void rebuild() {
        std::size_t count = 0;
        for (std::size_t i = 0; i < nodes; ++i) {
            if (child_[i] >= nodes) {
                frequency_[count] = (frequency_[i] + 1) / 2;
                child_[count++] = child_[i];
            }
        }
        for (std::size_t i = 0, j = symbols; j < nodes; i += 2, ++j) {
            const auto value = frequency_[i] + frequency_[i + 1];
            auto place = j;
            while (value < frequency_[place - 1]) {
                frequency_[place] = frequency_[place - 1];
                child_[place] = child_[place - 1];
                --place;
            }
            frequency_[place] = value;
            child_[place] = i;
        }
        for (std::size_t i = 0; i < nodes; ++i) {
            set_parent(child_[i], i);
        }
    }

    std::array<unsigned, nodes + 1> frequency_{};
    std::array<std::size_t, nodes> child_{};
    std::array<std::size_t, nodes + symbols> parent_{};
};

} // namespace

Bytes decode_lzhuf(ByteSpan input, std::size_t output_size) {
    constexpr std::size_t window = 4096;
    constexpr std::size_t shortest = 3;
    std::size_t position = 0; // In bits, most significant first.
    const auto read_bit = [&]() -> std::size_t {
        if (position >= 8 * input.size()) {
            throw FormatError("truncated LZHUF stream");
        }
        const auto bit = input[position / 8] >> (7 - position % 8) & 1;
        ++position;
        return static_cast<std::size_t>(bit);
    };
    const auto read_bits = [&](unsigned count) {
        std::size_t value = 0;
        for (; count > 0; --count) {
            value = 2 * value + read_bit();
        }
        return value;
    };
    // The upper six bits of a distance have a fixed code of 3 to 8 bits: there are
    // this many codes of each length.
    const auto read_distance = [&] {
        constexpr std::array<std::size_t, 6> counts{1, 3, 8, 12, 24, 16};
        std::size_t code = read_bits(3);
        std::size_t first = 0;
        std::size_t upper = 0;
        for (const auto count : counts) {
            if (code < first + count) {
                return (upper + code - first) << 6 | read_bits(6);
            }
            upper += count;
            first = 2 * (first + count);
            code = 2 * code + read_bit();
        }
        throw FormatError("bad distance in an LZHUF stream");
    };

    AdaptiveTree tree;
    Bytes output;
    output.reserve(std::min(output_size, input.size() * 64));
    while (output.size() < output_size) {
        const auto symbol = tree.decode(read_bit);
        if (symbol < 256) {
            output.push_back(static_cast<std::uint8_t>(symbol));
            continue;
        }
        const auto distance = read_distance() + 1;
        const auto length = symbol - 256 + shortest;
        if (length > output_size - output.size()) {
            throw FormatError("LZHUF string exceeds the declared size");
        }
        static_assert(window == std::size_t{64} << 6);
        for (std::size_t i = 0; i < length; ++i) {
            output.push_back(distance > output.size() ? std::uint8_t{' '}
                                                      : output[output.size() - distance]);
        }
    }
    if ((position + 7) / 8 + 1 < input.size()) {
        throw FormatError("LZHUF stream has bytes after its declared size");
    }
    return output;
}

Bytes decompress_block(ByteSpan block, std::size_t max_size) {
    Reader reader(block);
    const std::uint8_t type = reader.u8();
    const std::size_t size = reader.u32le();
    if (size > max_size) {
        throw FormatError("decompressed size exceeds the limit");
    }
    const ByteSpan data = reader.span(reader.remaining());
    switch (static_cast<CompressionType>(type)) {
    case CompressionType::None:
        if (data.size() != size) {
            throw FormatError("stored block size mismatch");
        }
        return Bytes(data.begin(), data.end());
    case CompressionType::Rle:
        return decode_rle(data, size);
    case CompressionType::Lzw:
        return decode_lzw(data, size);
    case CompressionType::Lzhuf:
        return decode_lzhuf(data, size);
    }
    throw FormatError("unknown compression type " + std::to_string(type));
}

} // namespace tim
