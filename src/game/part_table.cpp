#include "part_table.h"

#include <iterator>

namespace tim {
namespace {

struct StateLayers {
    std::uint16_t first = 0;
    std::uint16_t count = 0;
};

using PartRow = PartType;

#include "part_table_data.inc"

static_assert(std::size(part_rows) == part_type_count);

constexpr std::uint16_t type_without_gravity = 20;
constexpr std::uint16_t cannonball_type = 43;

} // namespace

std::span<const SpriteLayer> PartType::layers(std::size_t state) const noexcept {
    if (state >= state_count) {
        return {};
    }
    const auto& range = state_layers[first_state + state];
    return std::span(sprite_layers).subspan(range.first, range.count);
}

SpriteOffset PartType::offset(std::size_t state) const noexcept {
    return state < offset_count ? sprite_offsets[first_offset + state] : SpriteOffset{};
}

const PartSize* PartType::state_size(std::size_t state) const noexcept {
    return state < size_count ? &state_sizes[first_size + state] : nullptr;
}

const PartType* find_part_type(std::uint16_t type) noexcept {
    return type < part_type_count ? &part_rows[type] : nullptr;
}

FallParameters fall_parameters(std::uint16_t type, std::int16_t gravity,
                               std::int16_t air_pressure) noexcept {
    const auto* part = find_part_type(type);
    if (part == nullptr) {
        return {};
    }
    // The settings are not linear: both ends of each slider are exaggerated.
    int g = gravity;
    if (g < 140) {
        g = (g >> 2) + 1;
    } else if (g > 278) {
        g = static_cast<std::int16_t>(g * 2);
    }
    const int air = static_cast<std::int16_t>(air_pressure < 70 ? air_pressure >> 1
                                                                : air_pressure * 16);

    // Buoyancy. Divisions truncate toward zero, results wrap to 16 bits.
    const int density = part->density;
    int acceleration = 0;
    if (density > air) {
        acceleration = density == 0 ? 0 : g - g * air / density;
    } else if (density < air) {
        acceleration = air == 0 ? 0 : g * density / air - g;
    }

    FallParameters result;
    result.acceleration = static_cast<std::int16_t>(acceleration);
    result.terminal_velocity = static_cast<std::int16_t>(0x2600 - air);
    if (type == type_without_gravity || type == cannonball_type) {
        result.terminal_velocity = 0x3000;
        if (type == type_without_gravity) {
            result.acceleration = 0;
        }
    }
    return result;
}

} // namespace tim
