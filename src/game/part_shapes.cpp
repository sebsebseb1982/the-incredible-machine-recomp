#include "simulation_detail.h"

#include <initializer_list>
#include <span>

namespace tim::detail {
namespace {

// Sizes of the images, in the order of the states, for the parts made of a single
// image; the others have a list in the part table.
std::span<const PartSize> image_sizes(std::uint16_t type) {
    static constexpr std::array<PartSize, 1> none{{{0, 0}}};
    static constexpr std::array<PartSize, 1> large_ball{{{32, 32}}};
    static constexpr std::array<PartSize, 1> small_ball{{{16, 15}}};
    static constexpr std::array<PartSize, 1> small{{{16, 16}}};
    static constexpr std::array<PartSize, 4> ramps{{{16, 32}, {32, 32}, {48, 32}, {64, 32}}};
    static constexpr std::array<PartSize, 3> seesaws{{{80, 36}, {80, 23}, {80, 36}}};
    static constexpr std::array<PartSize, 7> balloons{
        {{32, 48}, {72, 71}, {80, 67}, {96, 61}, {88, 54}, {88, 46}, {88, 50}}};
    static constexpr std::array<PartSize, 1> cages{{{48, 32}}};
    static constexpr std::array<PartSize, 1> bird_cages{{{48, 64}}};
    static constexpr std::array<PartSize, 10> cats{{{40, 41}, {72, 57}, {56, 42}, {48, 41}, {56, 41},
                                                    {56, 41}, {56, 43}, {56, 43}, {56, 43}, {56, 44}}};
    static constexpr std::array<PartSize, 1> gears{{{40, 35}}};
    static constexpr std::array<PartSize, 3> all_bellows{{{64, 48}, {72, 32}, {80, 24}}};
    static constexpr std::array<PartSize, 1> buckets{{{40, 48}}};
    static constexpr std::array<PartSize, 3> bullets{{{40, 7}, {56, 14}, {64, 31}}};
    static constexpr std::array<PartSize, 2> flashlights{{{32, 17}, {56, 34}}};
    static constexpr std::array<PartSize, 1> magnifiers{{{16, 37}}};
    static constexpr std::array<PartSize, 1> pumpkins{{{40, 33}}};
    static constexpr std::array<PartSize, 1> hearts{{{40, 39}}};
    static constexpr std::array<PartSize, 1> trees{{{48, 73}}};
    static constexpr std::array<PartSize, 10> gloves{{{48, 31}, {48, 39}, {80, 28}, {136, 46}, {72, 28},
                                                      {80, 30}, {80, 34}, {72, 61}, {80, 70}, {72, 63}}};
    static constexpr std::array<PartSize, 4> windmills{{{40, 48}, {48, 51}, {48, 52}, {48, 51}}};
    static constexpr std::array<PartSize, 6> explosions{
        {{72, 61}, {80, 83}, {80, 76}, {48, 43}, {32, 30}, {40, 25}}};
    static constexpr std::array<PartSize, 2> mice{{{24, 11}, {24, 10}}};
    static constexpr std::array<PartSize, 1> cannonballs{{{24, 23}}};
    static constexpr std::array<PartSize, 1> motors{{{56, 47}}};
    static constexpr std::array<PartSize, 1> sizes_55{{{88, 33}}};
    static constexpr std::array<PartSize, 7> sizes_56{
        {{32, 67}, {96, 67}, {168, 67}, {112, 67}, {128, 116}, {160, 116}, {120, 116}}};
    static constexpr std::array<PartSize, 14> sizes_57{
        {{64, 12}, {64, 14}, {88, 12}, {96, 14}, {48, 12}, {104, 12}, {88, 12},
         {96, 13}, {112, 13}, {96, 13}, {136, 12}, {112, 12}, {144, 12}, {120, 9}}};
    switch (type) {
    case bowling_ball:
    case basketball:
    case curved_pipe:
        return large_ball;
    case ramp:
        return ramps;
    case seesaw:
        return seesaws;
    case balloon:
        return balloons;
    case mouse_cage:
        return cages;
    case pulley:
    case hook:
        return small;
    case bird_cage:
        return bird_cages;
    case cat:
        return cats;
    case gear:
        return gears;
    case bellows:
        return all_bellows;
    case bucket:
        return buckets;
    case bullet:
        return bullets;
    case flashlight:
        return flashlights;
    case baseball:
    case tennis_ball:
        return small_ball;
    case magnifier:
        return magnifiers;
    case pumpkin:
        return pumpkins;
    case heart_balloon:
        return hearts;
    case christmas_tree:
        return trees;
    case glove:
        return gloves;
    case windmill:
        return windmills;
    case explosion:
        return explosions;
    case mouse:
        return mice;
    case cannonball:
        return cannonballs;
    case electric_motor:
        return motors;
    case part_55:
        return sizes_55;
    case part_56:
        return sizes_56;
    case part_57:
        return sizes_57;
    default:
        return none;
    }
}

} // namespace

PartSize state_size(const Body& body) {
    if ((body.flags1 & tiled_flag) != 0) {
        const auto& size = body.initial.size_something2;
        return {size.first, size.second};
    }
    const auto index = static_cast<std::size_t>(std::max<std::int16_t>(body.state, 0));
    if (const auto* size = find_part_type(body.type)->state_size(index)) {
        return *size;
    }
    if (body.type == conveyor) { // Seven images per width.
        return {static_cast<std::uint16_t>(32 + 16 * std::min<std::size_t>(index / 7, 4)), 16};
    }
    const auto sizes = image_sizes(body.type);
    return sizes[std::min(index, sizes.size() - 1)];
}

namespace {

std::array<Point, 2> attachments(const Body& body) {
    const bool flipped = (body.flags2 & flip_x_flag) != 0;
    const auto at = [&](std::initializer_list<Point> points) {
        const auto last = static_cast<std::ptrdiff_t>(points.size()) - 1;
        return *(points.begin() + std::clamp<std::ptrdiff_t>(body.state, 0, last));
    };
    switch (body.type) {
    case seesaw: // 272C:40F0
        return {at({{5, 27}, {4, 2}, {6, 3}}), at({{73, 3}, {75, 2}, {74, 27}})};
    case detonator: // 272C:3294
        return {flipped ? at({{11, 0}, {11, 5}, {11, 10}}) : at({{114, 0}, {114, 5}, {114, 10}}),
                Point{}};
    case hook: // 272C:19DB
        return {Point{7, static_cast<std::int16_t>((body.flags2 & flip_y_flag) == 0 ? 1 : 14)},
                Point{}};
    case gun: // 272C:23B1
        return {Point{static_cast<std::int16_t>(flipped ? 42 : 18), 18}, Point{}};
    case lamp: // 272C:2B58
        return {at({{21, 51}, {29, 79}, {20, 25}, {28, 35}}), Point{}};
    case monkey: // 272C:2CCE
        return {Point{static_cast<std::int16_t>(flipped ? 16 : 75), 45}, Point{}};
    case part_55:
    case part_57: // 272C:1105
        return {Point{static_cast<std::int16_t>(body.size.width >> 1), 0}, Point{}};
    default:
        break;
    }
    const auto point = [](const Part::BytePair& pair) { return Point{pair.first, pair.second}; };
    return {point(body.initial.rope_1_loc), point(body.initial.rope_2_loc)};
}

using RawPoint = std::array<std::uint8_t, 2>;

// Outlines written by the original "border" functions, 272C:0001 and others.
std::vector<RawPoint> outline_points(const Body& body) {
    const auto width = static_cast<std::uint8_t>(body.size.width);
    const auto height = static_cast<std::uint8_t>(body.size.height);
    const auto state = static_cast<std::size_t>(std::max<std::int16_t>(body.state, 0));
    const bool flipped = (body.flags2 & flip_x_flag) != 0;
    using Points = std::vector<RawPoint>;
    switch (body.type) {
    case bowling_ball:
    case basketball: // 272C:0001
    case gear:       // 272C:2068
        return {{8, 0}, {23, 0}, {31, 8}, {31, 23}, {23, 31}, {8, 31}, {0, 23}, {0, 8}};
    case cannonball: // 272C:0065
        return {{7, 0}, {15, 0}, {22, 8}, {22, 15}, {14, 22}, {8, 22}, {0, 15}, {0, 8}};
    case baseball:
    case tennis_ball: // 272C:00C9
        return {{3, 0}, {11, 0}, {14, 4}, {14, 10}, {11, 14}, {3, 14}, {0, 10}, {0, 4}};
    case balloon: // 272C:012D
        return {{0, 10}, {12, 0}, {22, 0}, {31, 10}, {31, 28}, {19, 43}, {11, 43}, {0, 29}};
    case wall:
    case pipe:
    case wood_wall: { // 272C:48AB
        const auto right = static_cast<std::uint8_t>(width - 1);
        const auto bottom = static_cast<std::uint8_t>(height - 1);
        return {{0, 0}, {right, 0}, {right, bottom}, {0, bottom}};
    }
    case conveyor:
    case mouse_cage: // 272C:24D0, 272C:2EE1
        return {{0, 0}, {width, 0}, {width, height}, {0, height}};
    case ramp: { // 272C:2728
        const auto right = static_cast<std::uint8_t>(16 * (std::min<std::size_t>(state, 3) + 1) - 1);
        return flipped ? Points{{0, 15}, {right, 0}, {right, 16}, {0, 31}}
                       : Points{{0, 0}, {right, 15}, {right, 31}, {0, 16}};
    }
    case seesaw: // 272C:40F0
        switch (state) {
        case 0:
            return {{0, 32}, {79, 3}, {79, 8}, {44, 21}, {44, 34}, {36, 34}, {36, 24}, {0, 36}};
        case 1:
            return {{0, 17}, {79, 17}, {79, 21}, {44, 21}, {44, 34}, {36, 34}, {36, 21}, {0, 21}};
        default:
            return {{0, 3}, {79, 32}, {79, 36}, {44, 24}, {44, 34}, {36, 34}, {36, 21}, {0, 8}};
        }
    case bird_cage: // 272C:0F70
        return {{0, 24}, {19, 0}, {25, 0}, {45, 24}, {45, 63}, {43, 63},
                {43, 26}, {34, 16}, {11, 16}, {2, 26}, {2, 63}, {0, 63}};
    case cat: // 272C:0C1C
        return flipped ? Points{{3, 26}, {29, 0}, {39, 10}, {29, 40}, {3, 37}}
                       : Points{{0, 7}, {10, 0}, {36, 26}, {36, 37}, {10, 40}};
    case jack_in_the_box: // 272C:295D
        return {{0, 0}, {31, 0}, {31, 31}, {0, 31}};
    case fish_bowl: // 272C:1BE9
        return {{0, 18}, {11, 0}, {37, 0}, {47, 18}, {47, 35}, {39, 47}, {8, 47}, {0, 34}};
    case bellows: { // 272C:0371
        const auto low = static_cast<std::uint8_t>(5 * std::min<std::size_t>(state, 2));
        if (!flipped) {
            const auto top = static_cast<std::uint8_t>(state == 0 ? 0 : low + 5);
            const auto bottom = static_cast<std::uint8_t>(47 - top);
            return {{0, top}, {44, 18}, {63, 20}, {63, 27}, {44, 29}, {0, bottom}};
        }
        const auto right = static_cast<std::uint8_t>(state == 0 ? 63 : 71);
        const auto top = static_cast<std::uint8_t>(state == 0 ? 0 : low + 5);
        return {{0, 20}, {19, 18}, {right, top}, {right, static_cast<std::uint8_t>(47 - top)}, {19, 29}, {0, 27}};
    }
    case bucket: // 272C:07B2
        return {{0, 19}, {10, 40}, {25, 40}, {36, 20}, {27, 47}, {8, 47}};
    case cannon: // 272C:0B88
        return flipped ? Points{{0, 20}, {3, 0}, {45, 6}, {54, 37}, {41, 51}, {29, 51}, {16, 39}, {16, 30}}
                       : Points{{9, 37}, {18, 6}, {60, 0}, {63, 20}, {47, 30}, {47, 39}, {34, 51}, {22, 51}};
    case dynamite: // 272C:1261
        return flipped ? Points{{10, 18}, {42, 0}, {47, 14}, {27, 27}, {20, 27}}
                       : Points{{0, 14}, {5, 0}, {37, 18}, {27, 27}, {20, 27}};
    case bullet: // 272C:08A1
        return flipped ? Points{{0, 0}, {11, 1}, {11, 5}, {0, 6}}
                       : Points{{28, 0}, {39, 1}, {39, 5}, {28, 6}};
    case power_switch: // 272C:1556
        return state < 4 ? Points{{8, 8}, {15, 8}, {15, 9}, {8, 9}}
                         : Points{{15, 24}, {8, 24}, {8, 23}, {15, 23}};
    case detonator: { // 272C:3294
        const auto top = static_cast<std::uint8_t>(5 * std::min<std::size_t>(state, 2));
        return flipped ? Points{{0, top}, {31, top}, {24, 47}, {8, 47}}
                       : Points{{103, top}, {134, top}, {127, 47}, {111, 47}};
    }
    case fan: // 272C:1A32
        return flipped ? Points{{0, 14}, {9, 0}, {31, 11}, {28, 31}, {8, 31}}
                       : Points{{0, 11}, {22, 0}, {31, 14}, {23, 31}, {3, 31}};
    case flashlight: // 272C:1D28
        return flipped ? Points{{8, 4}, {31, 4}, {31, 12}, {8, 12}, {0, 16}, {0, 0}}
                       : Points{{0, 4}, {23, 4}, {31, 0}, {31, 16}, {23, 12}, {0, 12}};
    case generator: // 272C:1DFB
        return {{21, 0}, {71, 0}, {71, 31}, {21, 31}};
    case gun: // 272C:23B1
        return flipped ? Points{{0, 3}, {45, 1}, {56, 10}, {63, 30}, {51, 30}, {36, 16}, {0, 9}}
                       : Points{{0, 30}, {7, 10}, {18, 1}, {63, 3}, {63, 9}, {27, 16}, {12, 30}};
    case monkey: // 272C:2CCE
        return flipped ? Points{{49, 37}, {51, 13}, {58, 12}, {74, 42}, {91, 76}, {68, 67}, {35, 78}, {25, 68}, {25, 60}}
                       : Points{{17, 42}, {33, 12}, {40, 13}, {42, 37}, {66, 60}, {66, 68}, {56, 78}, {23, 67}, {0, 76}};
    case pumpkin: // 272C:35F4
        return {{0, 15}, {9, 9}, {29, 9}, {38, 18}, {38, 22}, {27, 32}, {11, 32}, {0, 22}};
    case heart_balloon: // 272C:2682
        return {{0, 8}, {6, 0}, {30, 0}, {36, 7}, {36, 16}, {17, 35}, {0, 16}};
    case christmas_tree: // 272C:1075
        return {{0, 53}, {20, 0}, {39, 55}, {25, 61}, {25, 72}, {16, 72}, {16, 61}};
    case glove: // 272C:065B
        if (!flipped) {
            return state == 0 ? Points{{0, 12}, {16, 0}, {47, 5}, {47, 20}, {26, 21}, {9, 27}}
                              : Points{{5, 21}, {17, 10}, {47, 5}, {47, 20}, {26, 21}, {9, 27}};
        }
        return state == 0 ? Points{{38, 27}, {21, 21}, {0, 20}, {0, 5}, {31, 0}, {47, 12}}
                          : Points{{38, 27}, {21, 21}, {0, 20}, {0, 5}, {30, 10}, {43, 21}};
    case rocket: // 272C:3737
        return {{4, 0}, {10, 0}, {14, 51}, {0, 51}};
    case scissors: // 272C:389B
        if (!flipped) {
            return state == 0 ? Points{{0, 4}, {10, 0}, {17, 11}, {39, 7}, {39, 26}, {17, 20}, {11, 33}, {0, 31}}
                              : Points{{0, 8}, {9, 4}, {16, 14}, {39, 16}, {39, 18}, {16, 20}, {9, 27}, {0, 24}};
        }
        return state == 0 ? Points{{0, 7}, {22, 11}, {29, 0}, {39, 4}, {39, 31}, {28, 33}, {22, 20}, {0, 26}}
                          : Points{{0, 16}, {23, 14}, {30, 4}, {39, 8}, {39, 24}, {30, 27}, {23, 30}, {0, 18}};
    case trampoline: // 272C:3F72
        return {{0, 11}, {47, 11}, {47, 27}, {0, 27}};
    case windmill: // 272C:496F
        return {{8, 47}, {18, 17}, {28, 47}};
    case mouse: // 272C:346F
        return {{0, 6}, {12, 0}, {23, 6}, {23, 10}, {0, 10}};
    case candle: // 272C:0950
        return {{8, 31}, {14, 22}, {21, 31}};
    case curved_pipe: // 272C:377B
        switch (state) {
        case 0:
            return {{0, 0}, {19, 1}, {30, 12}, {31, 31}, {16, 31}, {16, 20}, {11, 15}, {0, 15}};
        case 1:
            return {{0, 31}, {1, 12}, {12, 1}, {31, 0}, {31, 15}, {20, 15}, {15, 20}, {15, 31}};
        case 2:
            return {{0, 16}, {11, 16}, {16, 11}, {16, 0}, {31, 0}, {30, 19}, {19, 30}, {0, 31}};
        default:
            return {{0, 0}, {15, 0}, {15, 11}, {20, 16}, {31, 16}, {31, 31}, {12, 30}, {1, 19}};
        }
    case electric_motor: // 272C:1435
        return flipped ? Points{{0, 24}, {27, 0}, {53, 19}, {47, 46}, {5, 46}}
                       : Points{{0, 19}, {26, 0}, {53, 24}, {48, 46}, {6, 46}};
    case part_55:
    case part_57: { // 272C:1105
        const std::uint8_t top = body.type == part_57 && state == 8 ? 10 : 0;
        const auto right = body.type == part_55 ? std::uint8_t{84}
                           : state == 8         ? std::uint8_t{105}
                                                : static_cast<std::uint8_t>(width - 1);
        const auto bottom = body.type == part_57 && state == 0 ? std::uint8_t{1}
                                                                : static_cast<std::uint8_t>(height - 1);
        return {{0, top}, {right, top}, {right, bottom}, {0, bottom}};
    }
    case part_56: // 272C:10B6
        return state == 0 ? Points{{25, 0}, {25, 60}, {114, 60}, {114, 0}, {248, 0}, {248, 182}, {0, 182}}
                          : Points{{240, 0}, {248, 0}, {248, 16}, {246, 20}, {244, 20}, {242, 16}, {240, 16}};
    default:
        return {};
    }
}

} // namespace

// 1000:5D1E
void shape(Body& body) {
    const auto points = outline_points(body);
    body.outline.clear();
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& next = points[(i + 1) % points.size()];
        Segment edge{points[i][0], points[i][1], next[0], next[1]};
        include_end(edge);
        const auto angle = direction(s16(edge.x2 - edge.x1), s16(edge.y2 - edge.y1));
        body.outline.push_back({points[i][0], points[i][1], s16(-0x4000 - angle)});
    }
    // Only the lever of a switch can be touched.
    body.edges = body.type == power_switch ? 1 : body.outline.size();
    body.rope_points = attachments(body);
}

Point fuse_of(const Body& body) {
    const bool flipped = (body.flags2 & flip_x_flag) != 0;
    switch (body.type) {
    case cannon: // 272C:0B88
        return {static_cast<std::int16_t>(flipped ? 62 : 1), 3};
    case dynamite: // 272C:1261
        return {static_cast<std::int16_t>(flipped ? 1 : 45), 15};
    case rocket: // 272C:3737
        return {11, 60};
    case candle: // 272C:0950
        return {15, 2};
    default:
        return {};
    }
}

std::int16_t socket_state(std::uint16_t type, std::int16_t state, bool first, bool second) {
    const int plugged = (first ? 1 : 0) | (second ? 2 : 0);
    switch (type) {
    case power_switch: // 272C:1556
        return s16((state & 4) | plugged);
    case generator: // 272C:1DFB
        return s16((state & 3) | (plugged << 2));
    case solar_panel: // 272C:3DE5
        return s16(plugged);
    default:
        return state;
    }
}

} // namespace tim::detail

tim::Point tim::image_position(const Body& body) noexcept {
    using namespace detail;
    if ((body.flags2 & composed_flag) != 0) {
        return body.position;
    }
    const auto offset = find_part_type(body.type)->offset(
        static_cast<std::size_t>(std::max<std::int16_t>(body.state, 0)));
    const auto x = (body.flags2 & flip_x_flag) == 0
                       ? offset.x
                       : body.first_size.width - offset.x - body.size.width;
    const auto y = (body.flags2 & flip_y_flag) == 0
                       ? offset.y
                       : body.first_size.height - offset.y - body.size.height;
    return {s16(body.position.x + x), s16(body.position.y + y)};
}

tim::Point tim::fuse_position(const Body& body) noexcept {
    const auto offset = detail::fuse_of(body);
    return {detail::s16(body.position.x + offset.x), detail::s16(body.position.y + offset.y)};
}
