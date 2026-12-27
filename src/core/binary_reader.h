#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace tim {

using Bytes = std::vector<std::uint8_t>;
using ByteSpan = std::span<const std::uint8_t>;

class FormatError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Lecteur little-endian borné. Aucun accès ne dépasse le tampon fourni.
class Reader {
public:
    explicit Reader(ByteSpan data) : data_(data) {}
    explicit Reader(const Bytes& data) : data_(data) {}
    // Reader ne possède pas les octets : un temporaire serait détruit avant la lecture.
    explicit Reader(const Bytes&& data) = delete;

    std::size_t size() const noexcept { return data_.size(); }
    std::size_t position() const noexcept { return position_; }
    std::size_t remaining() const noexcept { return data_.size() - position_; }
    bool empty() const noexcept { return remaining() == 0; }

    void seek(std::size_t position) {
        if (position > data_.size()) {
            throw FormatError("position de lecture hors limites");
        }
        position_ = position;
    }

    void skip(std::size_t count) {
        require(count);
        position_ += count;
    }

    std::uint8_t u8() {
        require(1);
        return data_[position_++];
    }

    std::uint16_t u16le() {
        require(2);
        const auto value = static_cast<std::uint16_t>(data_[position_]) |
                           (static_cast<std::uint16_t>(data_[position_ + 1]) << 8);
        position_ += 2;
        return static_cast<std::uint16_t>(value);
    }

    std::int16_t i16le() {
        return static_cast<std::int16_t>(u16le());
    }

    std::uint32_t u32le() {
        require(4);
        const auto value = static_cast<std::uint32_t>(data_[position_]) |
                           (static_cast<std::uint32_t>(data_[position_ + 1]) << 8) |
                           (static_cast<std::uint32_t>(data_[position_ + 2]) << 16) |
                           (static_cast<std::uint32_t>(data_[position_ + 3]) << 24);
        position_ += 4;
        return value;
    }

    std::int32_t i32le() {
        return static_cast<std::int32_t>(u32le());
    }

    ByteSpan span(std::size_t count) {
        require(count);
        const auto result = data_.subspan(position_, count);
        position_ += count;
        return result;
    }

    Bytes bytes(std::size_t count) {
        const auto data = span(count);
        return Bytes(data.begin(), data.end());
    }

    std::string fixed_string(std::size_t length) {
        const auto data = span(length);
        const auto end = std::find(data.begin(), data.end(), std::uint8_t{0});
        return std::string(data.begin(), end);
    }

    std::string string_z(std::size_t maximum_length = 4096) {
        std::string result;
        result.reserve(32);
        for (std::size_t i = 0; i < maximum_length; ++i) {
            const auto c = u8();
            if (c == 0) {
                return result;
            }
            result.push_back(static_cast<char>(c));
        }
        throw FormatError("chaîne sans terminateur dans la limite autorisée");
    }

private:
    void require(std::size_t count) const {
        if (count > remaining()) {
            throw FormatError("flux tronqué ou taille de chunk incohérente");
        }
    }

    ByteSpan data_;
    std::size_t position_ = 0;
};

inline char ascii_upper(char c) noexcept {
    return c >= 'a' && c <= 'z' ? static_cast<char>(c - ('a' - 'A')) : c;
}

inline std::string ascii_upper(std::string_view value) {
    std::string result(value);
    std::transform(result.begin(), result.end(), result.begin(), [](char c) {
        return ascii_upper(c);
    });
    return result;
}

inline bool ascii_iequals(std::string_view left, std::string_view right) noexcept {
    return left.size() == right.size() &&
           std::equal(left.begin(), left.end(), right.begin(), [](char a, char b) {
               return ascii_upper(a) == ascii_upper(b);
           });
}

inline std::string_view dos_basename(std::string_view path) noexcept {
    const auto separator = path.find_last_of("\\/:");
    return separator == std::string_view::npos ? path : path.substr(separator + 1);
}

} // namespace tim
