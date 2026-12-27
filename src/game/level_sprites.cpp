#include "level_sprites.h"

#include "part_table.h"

namespace tim {
namespace {

constexpr std::uint16_t tiled_flag = 0x0040;    // flags1
constexpr std::uint16_t flip_x_flag = 0x0010;   // flags2
constexpr std::uint16_t flip_y_flag = 0x0020;   // flags2
constexpr std::uint16_t composed_flag = 0x1000; // flags2
constexpr int tile_size = 16;

// Bars one tile thick: images 0 to 3 are left end, two middles, right end, and
// 4 to 7 the same downwards. The middle depends on the position on the screen,
// so that adjacent bars keep a regular pattern.
void place_tiles(const Part& part, std::uint8_t layer, const BitmapSet& bitmaps,
                 PartSprites& result) {
    const int columns = part.size.first / tile_size;
    const int rows = part.size.second / tile_size;
    if (columns <= 0 || rows <= 0) {
        // Some original levels store bars of size zero: nothing is drawn.
        result.complete = true;
        return;
    }
    if (columns != 1 && rows != 1) {
        return;
    }
    const bool horizontal = rows == 1;
    const int count = horizontal ? columns : rows;
    const auto base = static_cast<std::size_t>(part.state1) + (horizontal ? 0 : 4);
    if (base + 4 > bitmaps.images.size()) {
        return;
    }
    const int start = (horizontal ? part.original_pos.first : part.original_pos.second) - view_origin;
    for (int i = 0; i < count; ++i) {
        const int offset = i * tile_size;
        std::size_t image = base;
        if (i != 0) {
            image += i == count - 1 ? 3 : 1 + (((start + offset) >> 4) & 1);
        }
        result.placements.push_back({image,
                                     part.original_pos.first + (horizontal ? offset : 0),
                                     part.original_pos.second + (horizontal ? 0 : offset),
                                     layer, false, false});
    }
    result.complete = true;
}

} // namespace

PartSprites place_part_sprites(const Part& part, const BitmapSet& bitmaps) {
    PartSprites result;
    const auto* type = find_part_type(part.part_type);
    if (type == nullptr || part.state1 < 0) {
        return result;
    }
    if ((part.flags1 & tiled_flag) != 0) {
        place_tiles(part, type->layer, bitmaps, result);
        return result;
    }

    const bool flip_x = (part.flags2 & flip_x_flag) != 0;
    const bool flip_y = (part.flags2 & flip_y_flag) != 0;
    bool missing = false;
    const auto add = [&](std::uint8_t layer, std::size_t index, int x, int y) {
        if (index >= bitmaps.images.size()) {
            missing = true;
            return;
        }
        // A mirrored part is mirrored as a whole, inside its own size.
        const auto& image = bitmaps.images[index];
        result.placements.push_back(
            {index,
             part.original_pos.first + (flip_x ? part.size.first - x - image.width : x),
             part.original_pos.second + (flip_y ? part.size.second - y - image.height : y),
             layer, flip_x, flip_y});
    };

    const auto state = static_cast<std::size_t>(part.state1);
    if ((part.flags2 & composed_flag) != 0) {
        for (const auto& layer : type->layers(state)) {
            for (std::size_t i = 0; i < layer.image_count; ++i) {
                add(layer.layer, layer.images[i].image, layer.images[i].x, layer.images[i].y);
            }
        }
    } else {
        const auto offset = type->offset(state);
        add(type->layer, state, offset.x, offset.y);
    }
    result.complete = !missing && !result.placements.empty();
    return result;
}

} // namespace tim
