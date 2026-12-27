#include "machine.h"

#include "simulation_detail.h"

#include <algorithm>
#include <array>
#include <map>

namespace tim {

using namespace detail;

namespace {

struct Defaults {
    std::uint16_t type;
    std::uint16_t flags1;
    std::uint16_t flags2;
    std::uint16_t flags3;
    std::int16_t state;
    PartSize size;
    struct {
        std::uint8_t x;
        std::uint8_t y;
    } belt;
    std::uint16_t belt_width;
};

// DS:2966 and the 48 functions it points to, 1DFF:6246 to 1DFF:6CB0.
constexpr Defaults defaults[] = {
    {0, 0x0800, 0x0000, 8, 0, {32, 32}, {0, 0}, 0},
    {1, 0x4840, 0x0180, 0, 0, {32, 16}, {0, 0}, 0},
    {2, 0x4e00, 0x0080, 0, 1, {32, 32}, {0, 0}, 0},
    {3, 0x4c00, 0x000c, 0, 0, {80, 32}, {0, 0}, 0},
    {4, 0x0820, 0x0004, 8, 0, {32, 48}, {0, 0}, 0},
    {5, 0x4800, 0x0081, 0, 28, {96, 16}, {59, 0}, 14},
    {6, 0x4c00, 0x0801, 0, 0, {48, 32}, {30, 4}, 12},
    {7, 0x4800, 0x0004, 8, 0, {16, 16}, {0, 0}, 0},
    {8, 0x4800, 0x0000, 0, 0, {0, 0}, {0, 0}, 0},
    {9, 0x0800, 0x0000, 8, 0, {32, 32}, {0, 0}, 0},
    {10, 0x4800, 0x0000, 0, 0, {0, 0}, {0, 0}, 0},
    {11, 0x0820, 0x0004, 8, 0, {48, 64}, {0, 0}, 0},
    {12, 0x0c00, 0x8000, 8, 0, {40, 41}, {0, 0}, 0},
    {13, 0x4c00, 0x1001, 0, 0, {32, 32}, {8, 9}, 14},
    {14, 0x4800, 0x0001, 0, 0, {32, 32}, {13, 13}, 8},
    {15, 0x4800, 0x1000, 0, 0, {48, 48}, {0, 0}, 0},
    {16, 0x4c00, 0x0000, 8, 0, {64, 48}, {0, 0}, 0},
    {17, 0x0820, 0x0004, 8, 0, {37, 48}, {0, 0}, 0},
    {18, 0x4c00, 0x1000, 12, 0, {64, 52}, {0, 0}, 0},
    {19, 0x0c20, 0x1000, 12, 0, {48, 28}, {0, 0}, 0},
    {21, 0x4a00, 0x1000, 2, 0, {48, 32}, {0, 0}, 0},
    {22, 0x4c00, 0x1004, 8, 0, {135, 47}, {0, 0}, 0},
    {23, 0x4a00, 0x0004, 8, 0, {16, 16}, {0, 0}, 0},
    {24, 0x4c00, 0x1000, 9, 0, {32, 32}, {0, 0}, 0},
    {25, 0x4c00, 0x0000, 8, 0, {32, 16}, {0, 0}, 0},
    {26, 0x4800, 0x1001, 2, 0, {72, 32}, {56, 18}, 12},
    {27, 0x4c00, 0x1004, 8, 0, {64, 31}, {0, 0}, 0},
    {28, 0x0800, 0x0000, 8, 0, {15, 15}, {0, 0}, 0},
    {29, 0x4a00, 0x1004, 8, 0, {32, 32}, {0, 0}, 0},
    {30, 0x4c00, 0x0000, 8, 0, {16, 37}, {0, 0}, 0},
    {31, 0x4c00, 0x1805, 8, 0, {92, 79}, {47, 60}, 9},
    {32, 0x0800, 0x0000, 8, 0, {39, 33}, {0, 0}, 0},
    {33, 0x0820, 0x0004, 8, 0, {37, 39}, {0, 0}, 0},
    {34, 0x4800, 0x0000, 8, 0, {41, 73}, {0, 0}, 0},
    {35, 0x4c00, 0x0000, 8, 0, {48, 31}, {0, 0}, 0},
    {36, 0x0800, 0x1000, 12, 0, {16, 52}, {0, 0}, 0},
    {37, 0x4c00, 0x1000, 8, 0, {40, 32}, {0, 0}, 0},
    {38, 0x4800, 0x1000, 2, 0, {72, 32}, {0, 0}, 0},
    {39, 0x4800, 0x1000, 0, 0, {48, 28}, {0, 0}, 0},
    {40, 0x4c00, 0x0801, 8, 0, {40, 48}, {15, 15}, 8},
    {42, 0x0c00, 0x8000, 8, 0, {24, 11}, {0, 0}, 0},
    {43, 0x0800, 0x0000, 8, 0, {24, 23}, {0, 0}, 0},
    {44, 0x0800, 0x0000, 8, 0, {15, 15}, {0, 0}, 0},
    {45, 0x0820, 0x1000, 12, 0, {32, 32}, {0, 0}, 0},
    {46, 0x4840, 0x0180, 0, 0, {32, 16}, {0, 0}, 0},
    {47, 0x4e00, 0x0000, 0, 0, {32, 32}, {0, 0}, 0},
    {48, 0x4840, 0x0180, 0, 0, {32, 16}, {0, 0}, 0},
    {50, 0x4c00, 0x0001, 9, 0, {56, 47}, {0, 13}, 18},
};

constexpr std::uint16_t no_link = 0xffff;
constexpr std::uint16_t has_belt_flag = 0x0002; // flags2

} // namespace

std::vector<std::uint16_t> freeform_types(int month, int day) {
    std::vector<std::uint16_t> result;
    for (const auto& row : defaults) {
        const bool today = row.type == heart_balloon    ? month == 2 && day == 14
                           : row.type == pumpkin        ? month == 10 && day == 31
                           : row.type == christmas_tree ? month == 12 && day == 25
                                                        : true;
        if (today) {
            result.push_back(row.type);
        }
    }
    return result;
}

Part new_part(std::uint16_t type) {
    const auto* found = std::ranges::find(defaults, type, &Defaults::type);
    if (found == std::end(defaults)) {
        throw FormatError("pas de pièce neuve de type " + std::to_string(type));
    }
    Part part;
    part.part_type = type;
    part.flags1 = found->flags1;
    part.flags2 = found->flags2;
    part.flags3 = found->flags3;
    part.state1 = found->state;
    part.size = part.size_something2 = {found->size.width, found->size.height};
    part.original_pos = {std::int16_t{-1}, std::int16_t{-1}};
    part.belt_loc = {found->belt.x, found->belt.y};
    part.belt_width = found->belt_width;
    const auto bytes = [](int x, int y) {
        return Part::BytePair{static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y)};
    };
    part.rope_1_loc = type == balloon         ? bytes(16, 47)
                      : type == pulley        ? bytes(0, 8)
                      : type == bird_cage     ? bytes(21, 2)
                      : type == bucket        ? bytes(18, 0)
                      : type == heart_balloon ? bytes(18, 35)
                                              : bytes(0, 0);
    if (type == pulley) {
        part.rope_2_loc = bytes(15, 8);
    }
    if (type != belt && type != rope_type) {
        // 1000:5C77: the size of its image, and its attachments.
        Simulation alone(0, 0);
        const auto& body = alone.bodies()[alone.add(part)];
        if (body.belt != no_body) {
            part.flags2 |= has_belt_flag;
        }
        part.size = {body.first_size.width, body.first_size.height};
        part.rope_1_loc = bytes(body.rope_points[0].x, body.rope_points[0].y);
        part.rope_2_loc = bytes(body.rope_points[1].x, body.rope_points[1].y);
    }
    return part;
}

Level to_level(const Simulation& simulation, std::uint16_t music) {
    const auto& bodies = simulation.bodies();
    Level level;
    level.version = 0x0102;
    level.gravity = static_cast<std::uint16_t>(simulation.gravity());
    level.air_pressure = static_cast<std::uint16_t>(simulation.air_pressure());
    level.music_track = music;

    // Links count the parts in file order.
    std::map<std::size_t, std::uint16_t> numbers;
    for (const auto* list : {&simulation.fixed(), &simulation.moving()}) {
        for (const auto index : *list) {
            numbers.emplace(index, static_cast<std::uint16_t>(numbers.size()));
        }
    }
    const auto number = [&](std::size_t index) {
        const auto found = numbers.find(index);
        return found == numbers.end() ? no_link : found->second;
    };
    const auto save = [&](std::size_t index) {
        const auto& body = bodies[index];
        auto part = body.initial;
        part.legacy_extra.clear();
        part.flags3 = part.flags3.value_or(0);
        if (body.belt != no_body) {
            part.flags2 |= has_belt_flag;
        }
        part.size = {body.first_size.width, body.first_size.height};
        part.belt_part_indexes.reset();
        part.rope_1_data.reset();
        part.rope_2_data.reset();
        part.links_to_part_indexes = {no_link, no_link};
        part.plug_part_indexes = {number(body.plugs[0]), number(body.plugs[1])};
        if (body.type == belt) {
            part.belt_part_indexes = {number(body.ends[0]), number(body.ends[1])};
        } else if (body.type == rope_type) {
            const auto& rope = body.tied;
            part.rope_1_data = RopeData{number(rope.ends[0]), number(rope.ends[1]),
                                        static_cast<std::uint8_t>(rope.slots[0]),
                                        static_cast<std::uint8_t>(rope.slots[1])};
        }
        // Each part names the next one along the rope, pulleys the previous one too.
        for (std::size_t slot = 0; slot < 2; ++slot) {
            const auto rope_index = body.ropes[slot];
            if (rope_index == no_body) {
                continue;
            }
            const auto& rope = bodies[rope_index].tied;
            std::vector<std::size_t> way{rope.ends[0]};
            way.insert(way.end(), rope.pulleys.begin(), rope.pulleys.end());
            way.push_back(rope.ends[1]);
            if (body.type == pulley) {
                const auto place = std::ranges::find(way, index);
                part.links_to_part_indexes = {number(*std::next(place)), number(*std::prev(place))};
                part.pulley_part_index = number(rope_index);
            } else {
                const bool first = rope.ends[0] == index;
                auto& link = slot == 0 ? part.links_to_part_indexes.first
                                       : part.links_to_part_indexes.second;
                link = number(first ? way[1] : way[way.size() - 2]);
            }
        }
        if (body.type == pulley && !part.pulley_part_index) {
            part.pulley_part_index = no_link;
        }
        return part;
    };
    for (const auto index : simulation.fixed()) {
        level.static_parts.push_back(save(index));
    }
    for (const auto index : simulation.moving()) {
        level.moving_parts.push_back(save(index));
    }
    return level;
}

} // namespace tim
