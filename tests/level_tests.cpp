#include "../src/core/level.h"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

using tim::Bytes;
using tim::Level;
using tim::LevelMode;
using tim::Part;
using tim::RopeData;
using IndexPair = Part::IndexPair;
using BytePair = Part::BytePair;
using Position = Part::Position;
using Size = Part::Size;

void check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <typename Function>
void expect_format_error(Function&& function, const char* message) {
    try {
        function();
    } catch (const tim::FormatError&) {
        return;
    }
    throw std::runtime_error(message);
}

void append_u8(Bytes& output, std::uint8_t value) {
    output.push_back(value);
}

void append_u16(Bytes& output, std::uint16_t value) {
    output.push_back(static_cast<std::uint8_t>(value & 0xff));
    output.push_back(static_cast<std::uint8_t>(value >> 8));
}

void append_i16(Bytes& output, std::int16_t value) {
    append_u16(output, static_cast<std::uint16_t>(value));
}

void append_string(Bytes& output, const std::string& value) {
    output.insert(output.end(), value.begin(), value.end());
    output.push_back(0);
}

Part make_part(std::uint16_t type) {
    Part part;
    part.part_type = type;
    part.flags1 = 0x1111;
    part.flags2 = 0x2222;
    part.flags3 = 0x3333;
    part.state1 = -12;
    part.state2 = 34;
    part.size = {320, 200};
    part.size_something2 = {16, 24};
    part.original_pos = {-10, 20};
    part.extra1 = -3;
    part.belt_loc = {1, 2};
    part.belt_width = 0x4567;
    part.rope_1_loc = {3, 4};
    part.rope_2_loc = {5, 6};
    part.links_to_part_indexes = {0xffff, 0xfffe};
    part.plug_part_indexes = IndexPair{0x1234, 0x5678};
    if (type == 7) {
        part.pulley_part_index = 0x2345;
    }
    return part;
}

void append_rope(Bytes& output, const BytePair& location,
                 const std::optional<RopeData>& data) {
    append_u16(output, data ? 1 : 0);
    append_u8(output, location.first);
    append_u8(output, location.second);
    if (data) {
        append_u16(output, data->part1_index);
        append_u16(output, data->part2_index);
        append_u8(output, data->part1_rope_slot);
        append_u8(output, data->part2_rope_slot);
    }
}

// Serialize a synthetic part using the documented layout, independently of
// the parser's read routines.  Optional values describe presence words.
void append_part(Bytes& output, std::uint16_t version, const Part& part) {
    append_u16(output, part.part_type);
    append_u16(output, part.flags1);
    append_u16(output, part.flags2);
    if (version > 0x0100) {
        append_u16(output, part.flags3.value_or(0));
    }
    append_i16(output, part.state1);
    append_i16(output, part.state2);
    append_u16(output, part.size.first);
    append_u16(output, part.size.second);
    append_u16(output, part.size_something2.first);
    append_u16(output, part.size_something2.second);
    append_i16(output, part.original_pos.first);
    append_i16(output, part.original_pos.second);
    append_i16(output, part.extra1);

    append_u16(output, part.belt_part_indexes ? 1 : 0);
    append_u8(output, part.belt_loc.first);
    append_u8(output, part.belt_loc.second);
    append_u16(output, part.belt_width);
    if (part.belt_part_indexes) {
        append_u16(output, part.belt_part_indexes->first);
        append_u16(output, part.belt_part_indexes->second);
    }

    append_rope(output, part.rope_1_loc, part.rope_1_data);
    append_rope(output, part.rope_2_loc, part.rope_2_data);

    append_u16(output, part.links_to_part_indexes.first);
    append_u16(output, part.links_to_part_indexes.second);
    if (version > 0x0100) {
        append_u16(output, part.plug_part_indexes.value_or(IndexPair{}).first);
        append_u16(output, part.plug_part_indexes.value_or(IndexPair{}).second);
    }
    if (part.part_type == 7) {
        append_u16(output, part.pulley_part_index.value_or(0));
    }
    if (version < 0x0102) {
        check(part.legacy_extra.size() % 2 == 0,
              "synthetic legacy extension must contain byte pairs");
        append_u16(output, static_cast<std::uint16_t>(part.legacy_extra.size() / 2));
        output.insert(output.end(), part.legacy_extra.begin(), part.legacy_extra.end());
    }
}

void append_freeform_header(Bytes& output, std::uint16_t version,
                            std::uint16_t static_count,
                            std::uint16_t moving_count,
                            std::uint16_t bin_count,
                            const std::string& objective = {}) {
    append_u16(output, 0xaced);
    append_u16(output, version);
    if (version >= 0x0104) {
        append_string(output, objective);
    }
    append_u16(output, 67);   // air pressure
    append_u16(output, 272);  // gravity
    append_u16(output, 1001); // music
    append_u16(output, static_count);
    append_u16(output, moving_count);
    append_u16(output, bin_count);
}

Bytes freeform_fixture() {
    Bytes output;
    append_freeform_header(output, 0x0102, 3, 1, 0);

    const auto ordinary = make_part(1);
    append_part(output, 0x0102, ordinary);

    auto belt = make_part(8);
    belt.belt_part_indexes = IndexPair{7, 3};
    belt.rope_1_data = RopeData{11, 12, 1, 0};
    append_part(output, 0x0102, belt);

    auto pulley = make_part(7);
    pulley.rope_1_data = RopeData{21, 22, 0, 1};
    pulley.rope_2_data = RopeData{23, 24, 1, 0};
    append_part(output, 0x0102, pulley);

    auto moving = make_part(10);
    moving.rope_2_data = RopeData{31, 32, 0, 1};
    append_part(output, 0x0102, moving);
    return output;
}

void test_freeform_and_conditional_parts() {
    const auto data = freeform_fixture();
    const auto level = Level::parse(data);

    check(level.version == 0x0102, "freeform version");
    check(!level.puzzle_title && !level.puzzle_objective && !level.bonus &&
              !level.unknown && !level.bin_parts,
          "freeform optional header fields");
    check(level.air_pressure == 67 && level.gravity == 272 &&
              level.music_track == 1001,
          "freeform header values");
    check(level.static_parts.size() == 3 && level.moving_parts.size() == 1,
          "freeform part counts");
    check(level.trailing_bytes.empty(), "freeform trailing bytes");

    const auto& ordinary = level.static_parts[0];
    check(ordinary.part_type == 1 && ordinary.flags1 == 0x1111 &&
              ordinary.flags2 == 0x2222 && ordinary.flags3 == 0x3333,
          "ordinary part flags");
    check(ordinary.state1 == -12 && ordinary.state2 == 34 &&
              ordinary.size == Size{320, 200} &&
              ordinary.size_something2 == Size{16, 24} &&
              ordinary.original_pos == Position{-10, 20} && ordinary.extra1 == -3,
          "ordinary part scalar fields");
    check(!ordinary.belt_part_indexes && !ordinary.rope_1_data &&
              !ordinary.rope_2_data && !ordinary.pulley_part_index,
          "absent conditional part data");
    check(ordinary.plug_part_indexes == IndexPair{0x1234, 0x5678},
          "plug links");

    const auto& belt = level.static_parts[1];
    check(belt.belt_part_indexes == IndexPair{7, 3} && belt.belt_width == 0x4567,
          "belt link");
    check(belt.rope_1_data && belt.rope_1_data->part1_index == 11 &&
              belt.rope_1_data->part2_index == 12 &&
              belt.rope_1_data->part1_rope_slot == 1 &&
              belt.rope_1_data->part2_rope_slot == 0 && !belt.rope_2_data,
          "rope one link");

    const auto& pulley = level.static_parts[2];
    check(pulley.pulley_part_index == 0x2345 && pulley.rope_1_data &&
              pulley.rope_2_data && pulley.rope_2_data->part2_index == 24,
          "pulley and rope two links");
    check(!level.moving_parts[0].pulley_part_index &&
              level.moving_parts[0].rope_2_data->part1_index == 31,
          "non-pulley has no pulley word");

    const auto via_free_function = tim::parse_level(data, LevelMode::Freeform);
    check(via_free_function.static_parts.size() == 3,
          "free parse_level entry point");

    auto alternate_magic = data;
    alternate_magic[0] = 0xee;
    alternate_magic[1] = 0xac;
    check(Level::parse(alternate_magic).version == 0x0102,
          "0xacee magic");
}

void test_puzzle_and_bin_parts() {
    Bytes data;
    append_u16(data, 0xacee);
    append_u16(data, 0x0102);
    append_string(data, "A puzzle");
    append_string(data, "Build a machine");
    append_u16(data, 100);
    append_u16(data, 200);
    append_u16(data, 67);
    append_u16(data, 272);
    append_u16(data, 0xaaaa);
    append_u16(data, 0xbbbb);
    append_u16(data, 1001);
    append_u16(data, 0); // static
    append_u16(data, 0); // moving
    append_u16(data, 1); // bin
    append_part(data, 0x0102, make_part(4));

    const auto level = Level::parse(data, LevelMode::Puzzle);
    check(level.puzzle_title == std::optional<std::string>{"A puzzle"} &&
              level.puzzle_objective == std::optional<std::string>{"Build a machine"},
          "puzzle strings");
    check(level.bonus == IndexPair{100, 200} &&
              level.unknown == IndexPair{0xaaaa, 0xbbbb},
          "puzzle bonus and unknown words");
    check(level.bin_parts && level.bin_parts->size() == 1 &&
              (*level.bin_parts)[0].part_type == 4,
          "puzzle bin parts");
    check(level.trailing_bytes.empty(), "puzzle trailing bytes");
}

void test_version_conditionals() {
    // 0x0100 omits flags3/plug links and has a counted legacy extension.
    Bytes old_data;
    append_freeform_header(old_data, 0x0100, 1, 0, 0);
    auto old_part = make_part(1);
    old_part.legacy_extra = Bytes{0xde, 0xad, 0xbe, 0xef};
    append_part(old_data, 0x0100, old_part);
    const auto old_level = Level::parse(old_data);
    check(!old_level.static_parts[0].flags3 &&
              !old_level.static_parts[0].plug_part_indexes &&
              old_level.static_parts[0].legacy_extra == old_part.legacy_extra,
          "version 0x0100 conditionals");

    // Freeform 0x0104 adds an objective string before the numeric header.
    Bytes objective_data;
    append_freeform_header(objective_data, 0x0104, 0, 0, 0, "Objective");
    const auto objective_level = Level::parse(objective_data);
    check(objective_level.puzzle_objective ==
              std::optional<std::string>{"Objective"} &&
              !objective_level.puzzle_title,
          "freeform objective");

    // At 0x0105 the freeform bin presence word controls whether bin_count is
    // followed by records.  A false word leaves the declared bin empty.
    Bytes no_bin_data;
    append_freeform_header(no_bin_data, 0x0105, 0, 0, 1, "Objective");
    append_u16(no_bin_data, 0);
    const auto no_bin_level = Level::parse(no_bin_data);
    check(!no_bin_level.bin_parts && no_bin_level.trailing_bytes.empty(),
          "freeform explicit empty bin");

    Bytes with_bin_data;
    append_freeform_header(with_bin_data, 0x0105, 0, 0, 1, "Objective");
    append_u16(with_bin_data, 1);
    append_part(with_bin_data, 0x0105, make_part(2));
    const auto with_bin_level = Level::parse(with_bin_data);
    check(with_bin_level.bin_parts && with_bin_level.bin_parts->size() == 1 &&
              (*with_bin_level.bin_parts)[0].part_type == 2,
          "freeform explicit bin");
}

void test_malformed_input_and_trailing_bytes() {
    auto bad_magic = freeform_fixture();
    bad_magic[0] = 0;
    bad_magic[1] = 0;
    expect_format_error([&] { (void)Level::parse(bad_magic); },
                        "bad magic was accepted");

    // Every strict prefix of a nonempty fixture must be rejected, including
    // prefixes ending in each variable-length conditional field.
    const auto data = freeform_fixture();
    for (std::size_t length = 0; length < data.size(); ++length) {
        const Bytes prefix(data.begin(), data.begin() + length);
        expect_format_error([&] { (void)Level::parse(prefix); },
                            "truncated fixture was accepted");
    }

    Bytes excessive_count;
    append_freeform_header(excessive_count, 0x0102, 0xffff, 0, 0);
    expect_format_error([&] { (void)Level::parse(excessive_count); },
                        "overflowing part count was accepted");

    // No EOF rule is documented by the reference, so unconsumed bytes are
    // retained for the caller rather than silently discarded or rejected.
    auto with_trailing = Bytes{};
    append_freeform_header(with_trailing, 0x0102, 0, 0, 0);
    with_trailing.push_back(0xde);
    with_trailing.push_back(0xad);
    const auto trailing_level = Level::parse(with_trailing);
    check(trailing_level.trailing_bytes == Bytes{0xde, 0xad},
          "trailing bytes were not preserved");
}

} // namespace

int main() {
    try {
        test_freeform_and_conditional_parts();
        test_puzzle_and_bin_parts();
        test_version_conditionals();
        test_malformed_input_and_trailing_bytes();
        std::cout << "level_tests: all tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "level_tests: " << error.what() << '\n';
        return 1;
    }
}
