#include "level.h"

#include <limits>

namespace tim {
namespace {

using IndexPair = Part::IndexPair;
using BytePair = Part::BytePair;
using Position = Part::Position;
using Size = Part::Size;

constexpr std::uint16_t kMagicA = 0xACED;
constexpr std::uint16_t kMagicB = 0xACEE;
constexpr std::size_t kMaximumStringBytes = 4096;

// Bytes through links_to_part_indexes, excluding version-dependent words and
// all variable-length belt/rope/pulley data.
constexpr std::size_t kCommonPartBytes = 42;

IndexPair read_index_pair(Reader& reader) {
    const auto first = reader.u16le();
    const auto second = reader.u16le();
    return {first, second};
}

Size read_size(Reader& reader) {
    const auto width = reader.u16le();
    const auto height = reader.u16le();
    return {width, height};
}

Position read_position(Reader& reader) {
    const auto x = reader.i16le();
    const auto y = reader.i16le();
    return {x, y};
}

BytePair read_byte_pair(Reader& reader) {
    const auto x = reader.u8();
    const auto y = reader.u8();
    return {x, y};
}

RopeData read_rope_data(Reader& reader) {
    RopeData result;
    result.part1_index = reader.u16le();
    result.part2_index = reader.u16le();
    result.part1_rope_slot = reader.u8();
    result.part2_rope_slot = reader.u8();
    return result;
}

void read_rope_slot(Reader& reader, BytePair& location,
                    std::optional<RopeData>& data) {
    const bool present = reader.u16le() != 0;
    location = read_byte_pair(reader);
    if (present) {
        data = read_rope_data(reader);
    }
}

std::size_t minimum_part_size(std::uint16_t version) {
    std::size_t result = kCommonPartBytes;
    if (version > 0x0100) {
        // flags3 and plug_part_indexes.
        result += 2 + 4;
    }
    if (version < 0x0102) {
        // The counted legacy extension has at least its count word.
        result += 2;
    }
    return result;
}

std::size_t checked_product(std::size_t left, std::size_t right) {
    if (right != 0 && left > std::numeric_limits<std::size_t>::max() / right) {
        throw FormatError("TIM size calculation overflows size_t");
    }
    return left * right;
}

Part read_part(Reader& reader, std::uint16_t version) {
    Part part;

    part.part_type = reader.u16le();
    part.flags1 = reader.u16le();
    part.flags2 = reader.u16le();
    if (version > 0x0100) {
        part.flags3 = reader.u16le();
    }

    part.state1 = reader.i16le();
    part.state2 = reader.i16le();
    part.size = read_size(reader);
    part.size_something2 = read_size(reader);
    part.original_pos = read_position(reader);
    part.extra1 = reader.i16le();

    // These fields are not conditional on part_type: every TIM part carries
    // the presence word, location, and width, even when the link is absent.
    const bool has_belt_data = reader.u16le() != 0;
    part.belt_loc = read_byte_pair(reader);
    part.belt_width = reader.u16le();
    if (has_belt_data) {
        part.belt_part_indexes = read_index_pair(reader);
    }

    read_rope_slot(reader, part.rope_1_loc, part.rope_1_data);
    read_rope_slot(reader, part.rope_2_loc, part.rope_2_data);

    part.links_to_part_indexes = read_index_pair(reader);
    if (version > 0x0100) {
        part.plug_part_indexes = read_index_pair(reader);
    }

    if (part.part_type == 7) {
        part.pulley_part_index = reader.u16le();
    }

    if (version < 0x0102) {
        const auto repetitions = static_cast<std::size_t>(reader.u16le());
        const auto byte_count = checked_product(repetitions, 2);
        if (byte_count > reader.remaining()) {
            throw FormatError("legacy TIM part extension exceeds remaining data");
        }
        part.legacy_extra = reader.bytes(byte_count);
    }

    return part;
}

std::vector<Part> read_parts(Reader& reader, std::uint16_t version,
                             std::uint16_t count) {
    const auto part_count = static_cast<std::size_t>(count);
    const auto minimum_size = minimum_part_size(version);

    // Check before reserve(): a corrupt count must not cause a large
    // allocation or a count * record_size overflow.  Using division also
    // avoids overflowing the multiplication on small size_t implementations.
    if (part_count > reader.remaining() / minimum_size) {
        throw FormatError("TIM part count exceeds the remaining input");
    }

    std::vector<Part> parts;
    if (part_count > parts.max_size()) {
        throw FormatError("TIM part count exceeds container capacity");
    }
    parts.reserve(part_count);
    for (std::size_t i = 0; i < part_count; ++i) {
        parts.push_back(read_part(reader, version));
    }
    return parts;
}

} // namespace

Level Level::parse(const Bytes& data, LevelMode mode) {
    Reader reader(data);
    Level level;

    const auto magic = reader.u16le();
    if (magic != kMagicA && magic != kMagicB) {
        throw FormatError("bad magic in TIM level file");
    }
    level.version = reader.u16le();

    const bool puzzle = mode == LevelMode::Puzzle;
    if (puzzle) {
        level.puzzle_title = reader.string_z(kMaximumStringBytes);
        level.puzzle_objective = reader.string_z(kMaximumStringBytes);
        level.bonus = read_index_pair(reader);
    } else if (level.version >= 0x0104) {
        // Later freeform files can carry an objective without a title.
        level.puzzle_objective = reader.string_z(kMaximumStringBytes);
    }

    level.air_pressure = reader.u16le();
    level.gravity = reader.u16le();
    if (puzzle) {
        level.unknown = read_index_pair(reader);
    }
    level.music_track = reader.u16le();

    const auto static_count = reader.u16le();
    const auto moving_count = reader.u16le();
    const auto bin_count = reader.u16le();

    level.static_parts = read_parts(reader, level.version, static_count);
    level.moving_parts = read_parts(reader, level.version, moving_count);

    // For TIM, the bin count is always in the header.  Actual bin records are
    // unconditional in puzzle mode; freeform files at 0x0105 and later use an
    // additional presence word after the moving parts.
    bool read_bin_parts = puzzle;
    if (level.version >= 0x0105) {
        const bool explicit_bin_parts = reader.u16le() != 0;
        if (!puzzle) {
            read_bin_parts = explicit_bin_parts;
        }
    }
    if (read_bin_parts) {
        level.bin_parts = read_parts(reader, level.version, bin_count);
    }

    // Do not mistake an undocumented appendix for truncation or reject a file
    // merely because the reference implementation did not specify EOF rules.
    level.trailing_bytes = reader.bytes(reader.remaining());
    return level;
}

namespace {

class Writer {
public:
    void u8(std::uint8_t value) { bytes_.push_back(value); }
    void u16(std::uint16_t value) {
        u8(static_cast<std::uint8_t>(value & 0xff));
        u8(static_cast<std::uint8_t>(value >> 8));
    }
    void i16(std::int16_t value) { u16(static_cast<std::uint16_t>(value)); }
    void pair(const IndexPair& value) {
        u16(value.first);
        u16(value.second);
    }
    void pair(const BytePair& value) {
        u8(value.first);
        u8(value.second);
    }
    void text(const std::string& value) {
        for (const char c : value) {
            u8(static_cast<std::uint8_t>(c));
        }
        u8(0);
    }
    void bytes(const Bytes& value) { bytes_.insert(bytes_.end(), value.begin(), value.end()); }
    Bytes take() { return std::move(bytes_); }

private:
    Bytes bytes_;
};

void write_rope_slot(Writer& writer, const BytePair& location, const std::optional<RopeData>& data) {
    writer.u16(data ? 1 : 0);
    writer.pair(location);
    if (data) {
        writer.u16(data->part1_index);
        writer.u16(data->part2_index);
        writer.u8(data->part1_rope_slot);
        writer.u8(data->part2_rope_slot);
    }
}

void write_part(Writer& writer, const Part& part, std::uint16_t version) {
    writer.u16(part.part_type);
    writer.u16(part.flags1);
    writer.u16(part.flags2);
    if (version > 0x0100) {
        writer.u16(part.flags3.value_or(0));
    }
    writer.i16(part.state1);
    writer.i16(part.state2);
    writer.pair(part.size);
    writer.pair(part.size_something2);
    writer.i16(part.original_pos.first);
    writer.i16(part.original_pos.second);
    writer.i16(part.extra1);
    writer.u16(part.belt_part_indexes ? 1 : 0);
    writer.pair(part.belt_loc);
    writer.u16(part.belt_width);
    if (part.belt_part_indexes) {
        writer.pair(*part.belt_part_indexes);
    }
    write_rope_slot(writer, part.rope_1_loc, part.rope_1_data);
    write_rope_slot(writer, part.rope_2_loc, part.rope_2_data);
    writer.pair(part.links_to_part_indexes);
    if (version > 0x0100) {
        writer.pair(part.plug_part_indexes.value_or(IndexPair{0xffff, 0xffff}));
    }
    if (part.part_type == 7) {
        writer.u16(part.pulley_part_index.value_or(0xffff));
    }
    if (version < 0x0102) {
        writer.u16(static_cast<std::uint16_t>(part.legacy_extra.size() / 2));
        writer.bytes(part.legacy_extra);
    }
}

} // namespace

Bytes serialize_level(const Level& level) {
    if (level.version > 0x0102) {
        throw FormatError("version de niveau non prise en charge en écriture");
    }
    const bool puzzle = level.puzzle_title.has_value();
    const std::vector<Part> none;
    const auto& bin = level.bin_parts ? *level.bin_parts : none;
    Writer writer;
    writer.u16(kMagicA);
    writer.u16(level.version);
    if (puzzle) {
        writer.text(*level.puzzle_title);
        writer.text(level.puzzle_objective.value_or(""));
        writer.pair(level.bonus.value_or(IndexPair{}));
    }
    writer.u16(level.air_pressure);
    writer.u16(level.gravity);
    if (puzzle) {
        writer.pair(level.unknown.value_or(IndexPair{0xfff8, 0xfff8}));
    }
    writer.u16(level.music_track);
    for (const auto* parts : {&level.static_parts, &level.moving_parts, &bin}) {
        if (parts->size() > 0xffff) {
            throw FormatError("trop de pièces pour un fichier TIM");
        }
        writer.u16(static_cast<std::uint16_t>(parts->size()));
    }
    for (const auto* parts : {&level.static_parts, &level.moving_parts, &bin}) {
        for (const auto& part : *parts) {
            write_part(writer, part, level.version);
        }
    }
    writer.bytes(level.trailing_bytes);
    return writer.take();
}

Level parse_level(const Bytes& data, LevelMode mode) {
    return Level::parse(data, mode);
}

} // namespace tim
