#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace tim {

// Static properties of the 58 part types of the DOS 1.0 release, read from its
// executable by tools/analysis/export_part_table.py.

inline constexpr std::size_t part_type_count = 58;
inline constexpr std::size_t sprite_layer_count = 6; // Drawn from 5 down to 0.

struct PartSize {
    std::uint16_t width = 0;
    std::uint16_t height = 0;
};

struct SpriteOffset {
    std::int8_t x = 0;
    std::int8_t y = 0;
};

struct SpriteImage {
    std::uint8_t image = 0; // Index in PARTN.BMP.
    std::int8_t x = 0;
    std::int8_t y = 0;
};

struct SpriteLayer {
    std::uint8_t layer = 0;
    std::uint8_t image_count = 0;
    std::array<SpriteImage, 4> images{};
};

struct PartType {
    std::int16_t density = 0;
    std::int16_t mass = 0;
    std::int16_t elasticity = 0; // 0x100 is 1.0; a contact uses the lower one.
    std::int16_t friction = 0;   // A contact uses the higher one.
    PartSize max_size;           // Zero where the part is not resizable.
    PartSize min_size;           // 0xF0 is stored where there is no minimum.
    std::uint8_t layer = 0xff;   // 0xFF: never drawn.
    std::uint16_t bin_order = 0;

    // Composed parts (flags2 & 0x1000): layers of a state, empty if out of range.
    std::span<const SpriteLayer> layers(std::size_t state) const noexcept;
    // Other parts: offset of the image of a state, zero when there is no table.
    SpriteOffset offset(std::size_t state) const noexcept;

    // Size of a state for the parts that list them, nullptr for the others: they
    // are as large as their image.
    const PartSize* state_size(std::size_t state) const noexcept;

    std::uint16_t first_state = 0;
    std::uint16_t state_count = 0;
    std::uint16_t first_offset = 0;
    std::uint16_t offset_count = 0;
    std::uint16_t first_size = 0;
    std::uint16_t size_count = 0;
};

// nullptr for an unknown type.
const PartType* find_part_type(std::uint16_t type) noexcept;

// Effect of the level's gravity and air pressure on one part type, computed as
// the original does (1000:2AC0), in 1/512 pixel units per tick.
struct FallParameters {
    std::int16_t acceleration = 0; // Positive is down; negative for balloons.
    std::int16_t terminal_velocity = 0;

    bool operator==(const FallParameters&) const = default;
};

FallParameters fall_parameters(std::uint16_t type, std::int16_t gravity,
                               std::int16_t air_pressure) noexcept;

} // namespace tim
