#pragma once

#include "simulation.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

// Shared by the files that implement Simulation; not for its users.
namespace tim::detail {

constexpr std::uint16_t touching_flag = 0x000f;  // flags1, cleared at each step.
constexpr std::uint16_t sliding_flag = 0x0001;   // flags1
constexpr std::uint16_t on_fixed_flag = 0x0002;  // flags1
constexpr std::uint16_t on_moving_flag = 0x0004; // flags1
constexpr std::uint16_t handled_flag = 0x0008;   // flags1
constexpr std::uint16_t rough_flag = 0x0020;     // flags1
constexpr std::uint16_t tiled_flag = 0x0040;     // flags1
constexpr std::uint16_t in_play_flag = 0x0010;   // flags1: made while running.
constexpr std::uint16_t placed_moving = 0x1000;  // flags1
constexpr std::uint16_t placed_fixed = 0x2000;   // flags1
constexpr std::uint16_t fixed_flag = 0x4000;     // flags1
constexpr std::uint16_t flip_x_flag = 0x0010;    // flags2
constexpr std::uint16_t flip_y_flag = 0x0020;    // flags2
constexpr std::uint16_t updated_flag = 0x0040;   // flags2, cleared at each step.
constexpr std::uint16_t blocked_flag = 0x0200;   // flags2, idem: a rope holds the seesaw.
constexpr std::uint16_t pulled_flag = 0x0400;    // flags2, idem: a rope turns the seesaw.
constexpr std::uint16_t first_flag = 0x0800;     // flags2: updated before other parts.
constexpr std::uint16_t composed_flag = 0x1000;  // flags2
constexpr std::uint16_t removed_flag = 0x2000;   // flags2
constexpr std::uint16_t solid_flag = 0x8000;     // flags2
constexpr std::uint16_t fuse_flag = 0x0004;      // flags3: fire lights it.
constexpr std::uint16_t pushing_flag = 0x0010;   // flags3

// Flags given to a part pulled by a rope.
constexpr unsigned pull_loosens = 1;
constexpr unsigned pull_up = 2;
constexpr unsigned pull_down = 4;
constexpr unsigned pull_left = 8;
constexpr unsigned pull_right = 0x10;
constexpr unsigned pull_sides = 7;
constexpr unsigned pull_test = 0x8000; // Nothing moves, only the answer matters.

constexpr int fine_bits = 9;

enum : std::uint16_t {
    bowling_ball = 0,
    wall = 1,
    ramp = 2,
    seesaw = 3,
    balloon = 4,
    conveyor = 5,
    mouse_cage = 6,
    pulley = 7,
    belt = 8,
    basketball = 9,
    rope_type = 10,
    bird_cage = 11,
    cat = 12,
    jack_in_the_box = 13,
    gear = 14,
    fish_bowl = 15,
    bellows = 16,
    bucket = 17,
    cannon = 18,
    dynamite = 19,
    bullet = 20,
    power_switch = 21,
    detonator = 22,
    hook = 23,
    fan = 24,
    flashlight = 25,
    generator = 26,
    gun = 27,
    baseball = 28,
    lamp = 29,
    magnifier = 30,
    monkey = 31,
    pumpkin = 32,
    heart_balloon = 33,
    christmas_tree = 34,
    glove = 35,
    rocket = 36,
    scissors = 37,
    solar_panel = 38,
    trampoline = 39,
    windmill = 40,
    explosion = 41,
    mouse = 42,
    cannonball = 43,
    tennis_ball = 44,
    candle = 45,
    pipe = 46,
    curved_pipe = 47,
    wood_wall = 48,
    rope_end_type = 49,
    electric_motor = 50,
    part_55 = 55, // Names unknown: no puzzle has them.
    part_56 = 56,
    part_57 = 57,
};

constexpr std::int16_t s16(std::int64_t value) {
    return static_cast<std::int16_t>(static_cast<std::uint16_t>(value));
}

constexpr std::int32_t s32(std::int64_t value) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(value));
}

// Products of two words, then a shift: the original keeps 32 bits between both.
constexpr std::int16_t scale(std::int16_t a, std::int16_t b, int shift) {
    return s16((static_cast<std::int32_t>(a) * b) >> shift);
}

constexpr std::int16_t magnitude(std::int16_t value) {
    return s16(value < 0 ? -value : value);
}

constexpr std::int32_t fine(std::int16_t pixels) {
    return static_cast<std::int32_t>(pixels) * (1 << fine_bits);
}

// 1000:3B17
inline void rotate(std::int16_t& x, std::int16_t& y, Angle angle) {
    const std::int32_t c = cosine(angle);
    const std::int32_t s = sine(angle);
    const auto new_x = s16(s32(std::int64_t{x} * c - std::int64_t{y} * s) >> 14);
    y = s16(s32(std::int64_t{x} * s + std::int64_t{y} * c) >> 14);
    x = new_x;
}

struct Segment {
    std::int16_t x1, y1, x2, y2;
};

// 1000:3D2E: the end point is included.
inline void include_end(Segment& segment) {
    const auto extend = [](std::int16_t from, std::int16_t& to) {
        const auto difference = s16(to - from);
        if (difference != 0) {
            to = s16(to + (difference > 0 ? 1 : -1));
        }
    };
    extend(segment.x1, segment.x2);
    extend(segment.y1, segment.y2);
}

// 1000:3D67
inline bool between(std::int16_t value, std::int16_t a, std::int16_t b) {
    const auto low = std::min(a, b);
    const auto high = std::max(a, b);
    return static_cast<std::uint16_t>(value - low) <= static_cast<std::uint16_t>(high - low);
}

// 1000:3BA9. Intermediate results wrap to 16 bits exactly where the original does.
inline bool intersect(const Segment& a, const Segment& b, Point& result) {
    const auto a_y = s16(a.y1 - a.y2);
    const auto a_x = s16(a.x1 - a.x2);
    const auto a_c = s16(std::int32_t{a.x2} * a_y - std::int32_t{a.y2} * a_x);
    const auto b_y = s16(b.y2 - b.y1);
    const auto b_x = s16(b.x2 - b.x1);
    const auto b_c = s16(std::int32_t{b.x1} * b_y - std::int32_t{b.y1} * b_x);
    const auto determinant = s16(std::int32_t{b_y} * a_x - std::int32_t{a_y} * b_x);
    if (determinant == 0) {
        const bool same_line = s16(std::int32_t{a.x1} * b_y + std::int32_t{a.y1} * b_x) == 0;
        result = same_line ? Point{a.x2, a.y2} : Point{};
    } else {
        result.x = s16(std::int64_t{s32(std::int64_t{b_c} * a_x - std::int64_t{a_c} * b_x)} /
                       determinant);
        result.y = s16(std::int64_t{s32(std::int64_t{a_y} * b_c - std::int64_t{b_y} * a_c)} /
                       determinant);
    }
    return between(result.x, a.x1, a.x2) && between(result.x, b.x1, b.x2) &&
           between(result.y, a.y1, a.y2) && between(result.y, b.y1, b.y2);
}

// 1000:04D1: 0 floor, 1 left wall, 2 ceiling, 3 right wall.
inline int side(Angle normal) {
    if (normal == 0x2000) {
        return 0;
    }
    if (normal == -0x6000) {
        return 2;
    }
    return static_cast<std::uint16_t>(normal + 0x2000) >> 14;
}

// 1000:5C77
PartSize state_size(const Body& body);
// Size of the image shown now. The original calls it only at some changes of state.
inline void show(Body& body) {
    body.size = state_size(body);
}

// Functions at +2A of the part table, then 1000:5D1E: outline and attachments.
void shape(Body& body);
// Where the flame or the light reaches a part that burns; from its position.
Point fuse_of(const Body& body);

constexpr bool has_sockets(std::uint16_t type) {
    return type == power_switch || type == generator || type == solar_panel;
}

constexpr bool has_plug(std::uint16_t type) {
    return type == fan || type == electric_motor;
}

// State of a part with sockets, whose image shows what is plugged.
std::int16_t socket_state(std::uint16_t type, std::int16_t state, bool first, bool second);

// Length of a line as the original estimates it: no square root.
inline std::int16_t rough_length(Point from, Point to) {
    const auto x = magnitude(s16(from.x - to.x));
    const auto y = magnitude(s16(from.y - to.y));
    const auto small = std::min(x, y);
    return s16((small >> 2) + (small >> 3) + std::max(x, y));
}

// Speed given by a part that hits another one: the heavier, the slower.
template <std::size_t N>
std::int16_t speed_for(const std::array<std::array<std::int16_t, 2>, N>& speeds, std::int16_t mass,
                       std::int16_t slowest) {
    const auto found = std::ranges::find_if(speeds, [&](const auto& row) { return mass < row[0]; });
    return found == speeds.end() ? slowest : (*found)[1];
}

} // namespace tim::detail
