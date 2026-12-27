#pragma once

#include "simulation.h"

#include <cstdint>
#include <vector>

namespace tim {

// Settings of a new freeform machine (1DFF:606B).
inline constexpr std::int16_t earth_air_pressure = 0x43;
inline constexpr std::int16_t earth_gravity = 0x110;
inline constexpr std::int16_t maximum_air_pressure = 0x80; // Of the control panel,
inline constexpr std::int16_t maximum_gravity = 0x200;     // idem.
inline constexpr std::uint16_t first_music = 0x3e9;

// 1DFF:6143. A part as the parts bin of the freeform mode provides it. Throws
// FormatError for a type that has none.
Part new_part(std::uint16_t type);

// Types in the parts bin of the freeform mode, for a day of the year: three of them
// are only there one day a year (1000:8259).
std::vector<std::uint16_t> freeform_types(int month, int day);

// 1DFF:472C. What the original would store for this machine, except its name: the
// parts and their links, but no parts bin.
Level to_level(const Simulation& simulation, std::uint16_t music);

} // namespace tim
