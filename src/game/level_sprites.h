#pragma once

#include "core/bitmap.h"
#include "core/level.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace tim {

// The board is shown shifted by this many pixels: position -8 is column 0.
inline constexpr int view_origin = -8;

struct SpritePlacement {
    std::size_t image = 0; // Index in PARTN.BMP.
    int x = 0;             // Board coordinates, before view_origin is applied.
    int y = 0;
    std::uint8_t layer = 0;
    bool flip_x = false;
    bool flip_y = false;
};

struct PartSprites {
    std::vector<SpritePlacement> placements;
    // False when the part cannot be drawn completely: belts and ropes (drawn as
    // lines by the original), unknown types, or a state without images.
    bool complete = false;
};

// Reproduces the original drawing routine (24DE:1FD1) for a part as stored in a
// level. Layers must be drawn from sprite_layer_count - 1 down to 0.
PartSprites place_part_sprites(const Part& part, const BitmapSet& bitmaps);

} // namespace tim
