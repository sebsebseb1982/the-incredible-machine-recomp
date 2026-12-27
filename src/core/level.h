#pragma once

#include "binary_reader.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace tim {

// The two TIM level layouts share the part representation, but not the
// header.  Freeform levels omit the puzzle text and the two unknown words.
enum class LevelMode {
    Freeform,
    Puzzle,
};

struct RopeData {
    std::uint16_t part1_index = 0;
    std::uint16_t part2_index = 0;
    std::uint8_t part1_rope_slot = 0;
    std::uint8_t part2_rope_slot = 0;
};

struct Part {
    using IndexPair = std::pair<std::uint16_t, std::uint16_t>;
    using BytePair = std::pair<std::uint8_t, std::uint8_t>;
    using Position = std::pair<std::int16_t, std::int16_t>;
    using Size = std::pair<std::uint16_t, std::uint16_t>;

    std::uint16_t part_type = 0;
    std::uint16_t flags1 = 0;
    std::uint16_t flags2 = 0;
    std::optional<std::uint16_t> flags3; // Present for versions > 0x0100.

    std::int16_t state1 = 0;
    std::int16_t state2 = 0;

    Size size{};
    Size size_something2{};
    Position original_pos{};
    std::int16_t extra1 = 0;

    // The location and width words are present even when there is no belt
    // link.  The optional indexes record whether the link word was non-zero.
    BytePair belt_loc{};
    std::uint16_t belt_width = 0;
    std::optional<IndexPair> belt_part_indexes;

    BytePair rope_1_loc{};
    std::optional<RopeData> rope_1_data;
    BytePair rope_2_loc{};
    std::optional<RopeData> rope_2_data;

    IndexPair links_to_part_indexes{};
    std::optional<IndexPair> plug_part_indexes; // Versions > 0x0100.

    // In the original TIM layout only part type 7 (pulley) has this word.
    std::optional<std::uint16_t> pulley_part_index;

    // These fields belong to the related Toons layout in the reference
    // format.  They are kept for users of the shared data model, but are
    // always empty when parsing an original TIM file.
    std::optional<std::uint16_t> tunnel_part_index;
    std::optional<std::uint8_t> toons_unknown1;
    std::optional<std::uint16_t> toons_programmable_field;

    // Versions before 0x0102 have a counted sequence of byte pairs after the
    // pulley word.  Its meaning is not documented; retain it instead of
    // silently throwing it away.
    Bytes legacy_extra;
};

struct Level {
    using IndexPair = Part::IndexPair;

    std::uint16_t version = 0;

    std::optional<std::string> puzzle_title;
    std::optional<std::string> puzzle_objective;
    std::optional<IndexPair> bonus;

    std::uint16_t air_pressure = 0;
    std::uint16_t gravity = 0;
    std::optional<IndexPair> unknown; // Puzzle header only.
    std::uint16_t music_track = 0;

    std::vector<Part> static_parts;
    std::vector<Part> moving_parts;
    std::optional<std::vector<Part>> bin_parts;

    // The reference format has no documented end marker and its reader does
    // not require EOF.  Consequently this parser preserves, rather than
    // rejects, bytes left after the last declared part.  This also makes the
    // bounded parser safe to use with files carrying an appendix.
    Bytes trailing_bytes;

    static Level parse(const Bytes& data,
                       LevelMode mode = LevelMode::Freeform);
};

Level parse_level(const Bytes& data,
                  LevelMode mode = LevelMode::Freeform);

// The file of a level: a puzzle when it has a title, a freeform machine otherwise.
// Only for the versions of the DOS 1.0 release, up to 0x0102.
Bytes serialize_level(const Level& level);

} // namespace tim
