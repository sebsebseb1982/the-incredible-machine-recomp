#pragma once

// Shared by the tests that build machines.

#include "../src/game/simulation.h"

#include <cstdint>
#include <iostream>

namespace tim::test {

inline int failures = 0;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            ++failures;                                                        \
            std::cerr << "check failed: " #condition " at line " << __LINE__   \
                      << '\n';                                                 \
        }                                                                      \
    } while (false)

inline Part part(std::uint16_t type, std::int16_t state, Part::Size size,
               std::uint16_t flags1, std::uint16_t flags2) {
    Part result;
    result.part_type = type;
    result.state1 = state;
    result.size = size;
    result.flags1 = flags1;
    result.flags2 = flags2;
    result.original_pos = {100, 50};
    return result;
}

// Parts with the flags of the original levels.
inline Part ball(std::uint16_t type, int x, int y) {
    const std::uint16_t size = type == 28 || type == 44 ? 15 : 32;
    auto result = part(type, 0, {size, size}, 0x9000, 0);
    result.flags3 = 8;
    result.size_something2 = result.size;
    result.original_pos = {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y)};
    return result;
}

inline Part fixed(std::uint16_t type, int x, int y, Part::Size size, std::uint16_t flags1 = 0xe000,
                std::uint16_t flags2 = 0) {
    auto result = part(type, 0, size, flags1, flags2);
    result.flags3 = 0;
    result.size_something2 = size;
    result.original_pos = {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y)};
    return result;
}

inline Part wall(int x, int y, std::uint16_t width, std::uint16_t height) {
    return fixed(1, x, y, {width, height}, 0xe040, 0x180);
}

inline Part cage(int x, int y) {
    auto result = fixed(6, x, y, {48, 32}, 0xe400, 0x801);
    result.belt_loc = {30, 4};
    result.belt_width = 12;
    return result;
}

inline Part conveyor(int x, int y) {
    auto result = fixed(5, x, y, {96, 16}, 0xe000, 0x81);
    result.state1 = 28;
    result.belt_loc = {59, 0};
    result.belt_width = 14;
    return result;
}

inline void steps(Simulation& simulation, int count) {
    for (int i = 0; i < count; ++i) {
        simulation.step();
    }
}

} // namespace tim::test
