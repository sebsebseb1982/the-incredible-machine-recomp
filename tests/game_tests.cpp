#include "../src/game/level_sprites.h"
#include "../src/game/part_table.h"
#include "../src/game/puzzle.h"
#include "../src/game/simulation.h"
#include "parts.h"

#include <algorithm>
#include <initializer_list>
#include <iostream>

namespace {

using namespace tim::test;

tim::BitmapSet bitmaps(std::initializer_list<tim::Part::Size> sizes) {
    tim::BitmapSet result;
    for (const auto& size : sizes) {
        tim::IndexedBitmap image;
        image.width = size.first;
        image.height = size.second;
        result.images.push_back(image);
    }
    return result;
}

void test_part_table() {
    CHECK(tim::find_part_type(58) == nullptr && tim::find_part_type(0xffff) == nullptr);
    const auto* bowling = tim::find_part_type(0);
    CHECK(bowling->density == 2832 && bowling->mass == 200);
    CHECK(tim::find_part_type(4)->density == 9 && tim::find_part_type(4)->mass == 1);
    CHECK(tim::find_part_type(1)->max_size.width == 240 && tim::find_part_type(1)->min_size.width == 16);
    for (std::uint16_t type = 0; type < tim::part_type_count; ++type) {
        const auto* row = tim::find_part_type(type);
        CHECK(row->layer < tim::sprite_layer_count || row->layer == 0xff);
        CHECK(row->layers(row->state_count).empty());
        CHECK(row->offset(row->offset_count).x == 0 && row->offset(row->offset_count).y == 0);
        for (std::size_t state = 0; state < row->state_count; ++state) {
            CHECK(!row->layers(state).empty());
            for (const auto& layer : row->layers(state)) {
                CHECK(layer.layer < tim::sprite_layer_count);
                CHECK(layer.image_count >= 1 && layer.image_count <= 4);
            }
        }
    }
}

void test_fall_parameters() {
    using tim::fall_parameters;
    // Default settings (gravity 272, air 67): air becomes 33.
    CHECK((fall_parameters(0, 272, 67) == tim::FallParameters{269, 0x2600 - 33}));  // 272 - 8976/2832
    CHECK((fall_parameters(4, 272, 67) == tim::FallParameters{-198, 0x2600 - 33})); // 2448/33 - 272
    CHECK((fall_parameters(43, 272, 67).terminal_velocity == 0x3000));
    CHECK((fall_parameters(20, 272, 67) == tim::FallParameters{0, 0x3000}));
    // Slider thresholds.
    CHECK(fall_parameters(0, 139, 0).acceleration == 35);
    CHECK(fall_parameters(0, 140, 0).acceleration == 140);
    CHECK(fall_parameters(0, 278, 0).acceleration == 278);
    CHECK(fall_parameters(0, 279, 0).acceleration == 558);
    CHECK(fall_parameters(0, 0, 0).acceleration == 1);
    CHECK(fall_parameters(0, 272, 69).terminal_velocity == 0x2600 - 34);
    CHECK(fall_parameters(0, 272, 70).terminal_velocity == 0x2600 - 1120);
    // Exactly as dense as the air (177 * 16 = 2832): it floats.
    CHECK(fall_parameters(0, 272, 177).acceleration == 0);
    CHECK((fall_parameters(58, 272, 67) == tim::FallParameters{}));
}

void test_simple_sprites() {
    const auto ramps = bitmaps({{16, 32}, {32, 32}});
    auto result = tim::place_part_sprites(part(2, 1, {32, 32}, 0, 0x90), ramps);
    CHECK(result.complete && result.placements.size() == 1);
    CHECK(result.placements[0].image == 1 && result.placements[0].flip_x);
    CHECK(!result.placements[0].flip_y && result.placements[0].layer == 4);
    CHECK(result.placements[0].x == 100 && result.placements[0].y == 50);

    // Balloon state 1 is drawn at (-15, -9); mirroring happens inside 32x48.
    const auto balloon = bitmaps({{32, 48}, {72, 71}});
    result = tim::place_part_sprites(part(4, 1, {32, 48}, 0, 0), balloon);
    CHECK(result.placements[0].x == 85 && result.placements[0].y == 41);
    result = tim::place_part_sprites(part(4, 1, {32, 48}, 0, 0x30), balloon);
    CHECK(result.placements[0].x == 100 + 32 + 15 - 72);
    CHECK(result.placements[0].y == 50 + 48 + 9 - 71 && result.placements[0].flip_y);

    CHECK(!tim::place_part_sprites(part(2, 2, {16, 32}, 0, 0), ramps).complete);
    CHECK(!tim::place_part_sprites(part(2, -1, {16, 32}, 0, 0), ramps).complete);
    CHECK(!tim::place_part_sprites(part(99, 0, {16, 32}, 0, 0), ramps).complete);
    CHECK(!tim::place_part_sprites(part(8, 0, {0, 0}, 0, 0), {}).complete);
}

void test_composed_sprites() {
    // Type 39: the frame of image 0 in layer 4, image 1 in front in layer 0.
    const auto images = bitmaps({{48, 9}, {48, 19}});
    auto result = tim::place_part_sprites(part(39, 0, {48, 28}, 0, 0x1000), images);
    CHECK(result.complete && result.placements.size() == 2);
    CHECK(result.placements[0].layer == 4 && result.placements[0].y == 50);
    CHECK(result.placements[1].layer == 0 && result.placements[1].y == 59);
    CHECK(!tim::place_part_sprites(part(39, 1, {48, 28}, 0, 0x1000), images).complete);
    CHECK(!tim::place_part_sprites(part(39, 90, {48, 28}, 0, 0x1000), images).complete);
}

void test_tiles() {
    const auto tiles = bitmaps({{16, 16}, {16, 16}, {16, 16}, {16, 16},
                                {16, 16}, {16, 16}, {16, 16}, {16, 16}});
    auto bar = part(1, 0, {80, 16}, 0x40, 0);
    bar.original_pos = {72, 8}; // Screen column 80, tile 5.
    const auto images = [&tiles](const tim::Part& value) {
        std::vector<std::size_t> indexes;
        for (const auto& placement : tim::place_part_sprites(value, tiles).placements) {
            indexes.push_back(placement.image);
        }
        return indexes;
    };
    CHECK((images(bar) == std::vector<std::size_t>{0, 1, 2, 1, 3}));
    bar.original_pos = {56, 8};
    CHECK((images(bar) == std::vector<std::size_t>{0, 2, 1, 2, 3}));
    bar.size = {16, 48};
    CHECK((images(bar) == std::vector<std::size_t>{4, 5, 7}));
    CHECK(tim::place_part_sprites(bar, tiles).placements[2].y == 40);
    bar.size = {16, 16};
    CHECK((images(bar) == std::vector<std::size_t>{0}));
    bar.size = {32, 32};
    CHECK(images(bar).empty());
    CHECK(!tim::place_part_sprites(bar, tiles).complete);
    bar.size = {0, 16};
    CHECK(images(bar).empty() && tim::place_part_sprites(bar, tiles).complete);
    bar.size = {32, 16};
    bar.state1 = 5;
    CHECK(images(bar).empty());
}

void test_trigonometry() {
    CHECK(tim::cosine(0) == 0x4000 && tim::cosine(0x4000) == 0 && tim::cosine(-0x8000) == -0x4000);
    CHECK(tim::sine(0) == 0 && tim::sine(0x4000) == 0x4000 && tim::sine(-0x4000) == -0x4000);
    CHECK(tim::cosine(0x2000) == 11585 && tim::cosine(0x6000) == -11586); // Rounded down.
    CHECK(tim::direction(0, 1) == 0 && tim::direction(0, -1) == -0x8000);
    CHECK(tim::direction(1, 0) == -0x4000 && tim::direction(-1, 0) == 0x4000);
    CHECK(tim::direction(5, 5) == -0x2000 && tim::direction(0, 0) == 0);
}

void test_fall_and_rest() {
    tim::Simulation simulation(272, 67);
    const auto index = simulation.add(ball(0, 100, 0));
    const auto& body = simulation.bodies()[index];
    steps(simulation, 3);
    CHECK(body.velocity.y == 3 * 269 && body.fine_y == 6 * 269 && body.position.y == 3);
    steps(simulation, 100);
    CHECK(body.velocity.y == 0x2600 - 33);
    steps(simulation, 1000);
    CHECK(body.position.y == 6000);

    tim::Simulation floor(272, 67);
    floor.add(wall(0, 200, 240, 16));
    const auto resting = floor.add(ball(0, 100, 100));
    steps(floor, 300);
    CHECK(floor.bodies()[resting].position == (tim::Point{100, 168}));
    CHECK(floor.bodies()[resting].velocity == tim::Point{});
    // Same start, same end.
    floor.reset();
    CHECK(floor.steps() == 0 && floor.bodies()[resting].position == (tim::Point{100, 100}));
    steps(floor, 300);
    CHECK(floor.bodies()[resting].position == (tim::Point{100, 168}));
}

void test_slope_and_sides() {
    tim::Simulation simulation(272, 67);
    auto slope = fixed(2, 100, 100, {64, 32}, 0xe600, 0x80); // Goes down to the right.
    slope.state1 = 3;
    simulation.add(slope);
    simulation.add(wall(200, 40, 16, 200));
    const auto index = simulation.add(ball(28, 104, 70));
    steps(simulation, 40);
    const auto& body = simulation.bodies()[index];
    CHECK(body.position.x > 164 && body.velocity.x > 0);
    int furthest = 0;
    for (int i = 0; i < 80; ++i) {
        simulation.step();
        furthest = std::max<int>(furthest, body.position.x);
    }
    CHECK(furthest > 180 && furthest <= 200 - 15); // The wall stops it.
}

void test_trampoline() {
    tim::Simulation simulation(272, 67);
    simulation.add(fixed(39, 100, 300, {48, 28}, 0xe000, 0x1000));
    const auto index = simulation.add(ball(9, 108, 200));
    const auto& body = simulation.bodies()[index];
    int highest = 1000;
    bool bounced = false;
    for (int i = 0; i < 80; ++i) {
        simulation.step();
        bounced = bounced || body.velocity.y < 0;
        if (bounced) {
            highest = std::min<int>(highest, body.position.y);
        }
    }
    CHECK(bounced && highest < 200); // Higher than where it came from.
}

void test_seesaw() {
    tim::Simulation simulation(272, 67);
    const auto board = simulation.add(fixed(3, 200, 200, {80, 36}, 0xe400, 0xc));
    const auto under = simulation.add(cage(256, 233)); // Below the right end once down.
    simulation.add(wall(184, 216, 16, 32)); // Keeps the light ball on the left end.
    const auto light = simulation.add(ball(28, 205, 200));
    const auto heavy = simulation.add(ball(0, 250, 100));
    const auto& bodies = simulation.bodies();
    CHECK(bodies[board].size.height == 36);
    int highest = 1000;
    bool level_seen = false;
    int pushed = 0;
    for (int i = 1; i <= 60; ++i) {
        const auto before = bodies[board].state;
        simulation.step();
        // One image at a time: left end down, level, right end down.
        CHECK(bodies[board].state - before == 0 || bodies[board].state - before == 1);
        level_seen = level_seen || (bodies[board].state == 1 && bodies[board].size.height == 23);
        highest = std::min<int>(highest, bodies[light].position.y);
        if (pushed == 0 && bodies[under].activity != 0) {
            pushed = i;
            CHECK(bodies[board].state == 2);
        }
    }
    CHECK(level_seen && bodies[board].state == 2 && pushed != 0);
    CHECK(highest < 100 && bodies[light].position.x < 205); // Thrown up, outwards.
    CHECK(bodies[heavy].position.y > 190);
    simulation.reset();
    CHECK(bodies[board].state == 0 && bodies[board].size.height == 36);
    // On the side already down, nothing moves.
    tim::Simulation other(272, 67);
    const auto still = other.add(fixed(3, 200, 200, {80, 36}, 0xe400, 0xc));
    other.add(ball(0, 200, 100));
    steps(other, 60);
    CHECK(other.bodies()[still].state == 0);
}

tim::Part knot(std::int16_t x, std::int16_t y, std::uint16_t type, tim::Part::Size size,
               std::uint16_t flags1, tim::Part::BytePair first) {
    auto result = fixed(type, x, y, size, flags1, 0x4);
    result.rope_1_loc = first;
    return result;
}

tim::Part bucket(std::int16_t x, std::int16_t y) {
    return knot(x, y, 17, {40, 48}, 0x9020, {18, 0});
}

void test_rope_and_pulleys() {
    // Two buckets, one rope over two pulleys: the loaded one goes down.
    tim::Simulation simulation(272, 67);
    const auto left = simulation.add(bucket(100, 150));
    const auto right = simulation.add(bucket(300, 150));
    const auto first = simulation.add(knot(110, 20, 7, {16, 16}, 0xe000, {0, 0}));
    const auto second = simulation.add(knot(310, 20, 7, {16, 16}, 0xe000, {0, 0}));
    const auto& bodies = simulation.bodies();
    const auto line = fixed(10, -1, -1, {0, 0});
    CHECK(simulation.add_rope(line, {left, left}, {0, 0}, {}) == tim::no_body);
    CHECK(simulation.add_rope(line, {left, right}, {0, 0}, {left}) == tim::no_body);
    const auto rope = simulation.add_rope(line, {left, right}, {0, 0}, {first, second});
    CHECK(rope != tim::no_body && bodies[left].ropes[0] == rope && bodies[second].ropes[0] == rope);
    CHECK(simulation.add_rope(line, {right, left}, {0, 0}, {}) == tim::no_body); // Already used.
    CHECK(tim::rope_lines(simulation, rope).size() == 3);
    const auto length = [&] {
        const auto& lengths = bodies[rope].rope.lengths;
        return lengths[0] + lengths[1];
    };
    const auto total = length();
    steps(simulation, 60);
    CHECK(std::abs(bodies[left].position.y - 150) < 4 && std::abs(bodies[right].position.y - 150) < 4);
    simulation.add(ball(0, 304, 158));
    simulation.reset();
    steps(simulation, 30);
    CHECK(bodies[right].load.size() == 1 && bodies[right].mass == 300);
    CHECK(bodies[left].position.y < 130 && bodies[right].position.y > 170);
    CHECK(std::abs(length() - total) <= 2);
    simulation.remove(second);
    CHECK(bodies[left].ropes[0] == tim::no_body && bodies[first].ropes[0] == tim::no_body);
    CHECK(tim::rope_lines(simulation, rope).empty());

    // The left end of a seesaw goes up and pulls the left end of another one down,
    // unless it is down already: then nothing can turn.
    for (const bool free : {true, false}) {
        tim::Simulation other(272, 67);
        const auto driver = other.add(fixed(3, 100, 200, {80, 36}, 0xe400, 0xc));
        auto far_seesaw = fixed(3, 300, 200, {80, 36}, 0xe400, 0xc);
        far_seesaw.state1 = free ? 2 : 0;
        const auto driven = other.add(far_seesaw);
        const auto wheel = other.add(knot(100, 280, 7, {16, 16}, 0xe000, {0, 0}));
        const auto wheel2 = other.add(knot(300, 280, 7, {16, 16}, 0xe000, {0, 0}));
        CHECK(other.add_rope(line, {driver, driven}, {0, 0}, {wheel, wheel2}) != tim::no_body);
        other.add(ball(0, 150, 100));
        steps(other, 40);
        CHECK(other.bodies()[driver].state == (free ? 2 : 0));
        CHECK(other.bodies()[driven].state == 0);
    }
}

void test_glove() {
    tim::Simulation simulation(272, 67);
    const auto glove = simulation.add(fixed(35, 200, 100, {48, 31}, 0xe400, 0));
    simulation.add(wall(100, 131, 90, 16));
    auto slope = fixed(2, 250, 96, {64, 32}, 0xe600, 0x90); // Goes down to the left.
    slope.state1 = 3;
    simulation.add(slope);
    const auto target = simulation.add(ball(9, 160, 99));
    const auto& bodies = simulation.bodies();
    steps(simulation, 20);
    CHECK(bodies[glove].state == 0 && bodies[target].position.x == 160);
    const auto hammer = simulation.add(ball(28, 270, 76));
    steps(simulation, 80);
    CHECK(bodies[hammer].position.x < 270);
    CHECK(bodies[glove].state == 9 && bodies[target].position.x < 100);
}

void test_belt_and_conveyor() {
    tim::Simulation simulation(272, 67);
    const auto belt = simulation.add(fixed(1, 0, 400, {16, 16}, 0xe040, 0));
    simulation.remove(belt); // Indexes do not move.
    const auto wheel = simulation.add(cage(100, 200));
    const auto carpet = simulation.add(conveyor(200, 200));
    simulation.add(ball(0, 108, 100));
    const auto load = simulation.add(ball(28, 210, 185));
    steps(simulation, 60);
    CHECK(simulation.bodies()[load].position.x == 210); // Not connected.
    simulation.reset();
    const auto link = simulation.add_belt(fixed(8, -1, -1, {0, 0}), wheel, carpet);
    CHECK(simulation.belt_of(wheel) == link && simulation.belt_of(carpet) == link);
    CHECK(simulation.belt_of(load) == tim::no_body);
    steps(simulation, 60);
    CHECK(simulation.bodies()[wheel].activity == 1 && simulation.bodies()[carpet].activity == 1);
    CHECK(simulation.bodies()[load].position.x > 296);
    const auto lines = tim::belt_lines(simulation.bodies()[wheel], simulation.bodies()[carpet]);
    CHECK(lines[0].from == (tim::Point{136, 204}) && lines[1].from == (tim::Point{136, 216}));
    CHECK(lines[0].to == (tim::Point{266, 200}) && lines[1].to == (tim::Point{266, 214}));
    simulation.remove(wheel);
    CHECK(simulation.bodies()[carpet].belt == tim::no_body);
    CHECK(std::ranges::find(simulation.fixed(), link) == simulation.fixed().end());
}

void test_order_and_overlap() {
    tim::Simulation simulation(272, 67);
    const auto heavy = simulation.add(ball(0, 300, 0));
    const auto light = simulation.add(ball(28, 100, 0));
    const auto same = simulation.add(ball(0, 200, 0));
    CHECK((simulation.moving() == std::vector<std::size_t>{light, heavy, same}));
    const auto first = simulation.add(wall(0, 100, 48, 16));
    const auto second = simulation.add(wall(48, 100, 48, 16));
    CHECK((simulation.fixed() == std::vector<std::size_t>{second, first}));
    CHECK(simulation.overlaps(wall(80, 100, 48, 16)) && !simulation.overlaps(wall(96, 100, 48, 16)));
    CHECK(simulation.overlaps(ball(0, 10, 80)) && !simulation.overlaps(ball(0, 10, 60)));
    // Bounding boxes meet at the corners, outlines do not.
    CHECK(!simulation.overlaps(ball(0, 300 + 28, 28)));
    bool refused = false;
    try {
        simulation.add(part(58, 0, {16, 16}, 0, 0));
    } catch (const tim::FormatError&) {
        refused = true;
    }
    CHECK(refused);
}

void test_goals() {
    CHECK(tim::Goal::is_known(6) && tim::Goal::is_known(87) && !tim::Goal::is_known(0) &&
          !tim::Goal::is_known(88));
    tim::Simulation simulation(272, 67);
    simulation.add(cage(100, 200));
    simulation.add(ball(0, 108, 168));
    tim::Goal goal(6);
    int won = 0;
    for (int i = 1; i <= 20 && won == 0; ++i) {
        simulation.step();
        won = goal.reached(simulation) ? i : 0;
    }
    CHECK(won == 6); // Touched at the second step, then five steps in a row.
}

tim::Level puzzle_level() {
    tim::Level level;
    level.gravity = 272;
    level.air_pressure = 67;
    level.static_parts = {cage(104, 200), conveyor(200, 200)};
    level.moving_parts = {ball(28, 210, 185)};
    auto bin_cage = cage(-1, -1);
    bin_cage.flags1 = 0x4c00;
    auto bin_ramp = fixed(2, -1, -1, {32, 32}, 0x4e00, 0x80);
    bin_ramp.state1 = 1;
    auto bin_wall = wall(-1, -1, 32, 16);
    bin_wall.flags1 = 0x4840;
    auto bin_ball = ball(0, -1, -1);
    bin_ball.flags1 = 0x0800;
    level.bin_parts = {fixed(8, -1, -1, {0, 0}, 0x4800), bin_cage, bin_ramp, bin_wall, bin_ball};
    return level;
}

std::size_t in_bin(const tim::Puzzle& puzzle, std::uint16_t type) {
    const auto found = std::ranges::find(puzzle.bin(), type, &tim::Part::part_type);
    return static_cast<std::size_t>(found - puzzle.bin().begin());
}

void test_puzzle_editing() {
    using Status = tim::Puzzle::Status;
    tim::Puzzle puzzle(puzzle_level(), 6);
    CHECK(puzzle.is_complete() && puzzle.bin().size() == 5);
    CHECK(std::ranges::is_sorted(puzzle.bin(), {}, [](const tim::Part& value) {
        return tim::find_part_type(value.part_type)->bin_order;
    }));
    CHECK(!tim::Puzzle(puzzle_level(), 88).is_complete());

    // Parts of the designer stay in place.
    CHECK(!puzzle.pick_up({150, 220}) && !puzzle.drop({300, 100}) && !puzzle.take_from_bin(5));

    // The grid starts 8 pixels before the screen.
    CHECK(puzzle.take_from_bin(in_bin(puzzle, 6)));
    CHECK(!puzzle.take_from_bin(0) && !puzzle.run());
    puzzle.move_held({120, 210});
    CHECK((puzzle.held()->original_pos == tim::Part::Position{88, 184}));
    CHECK(!puzzle.can_drop({120, 210}) && !puzzle.drop({120, 210}));
    CHECK(puzzle.flip_held(false) && !puzzle.flip_held(true));
    CHECK(puzzle.held()->belt_loc.first == 3 && puzzle.held()->flags2 == 0x811);
    CHECK(puzzle.flip_held(false) && !puzzle.resize_held(1, 0));
    CHECK(puzzle.drop({330, 110}) && !puzzle.held() && puzzle.bin().size() == 4);
    CHECK(puzzle.simulation().bodies().back().initial.flags1 == 0x6400);
    CHECK((puzzle.simulation().bodies().back().position == tim::Point{296, 72}));

    // Belt: two parts that take one, near enough.
    CHECK(puzzle.take_from_bin(in_bin(puzzle, 8)));
    CHECK(!puzzle.drop({216, 200}) && puzzle.drop({120, 220})); // Not on a ball.
    CHECK(puzzle.path().front() == 0);
    CHECK(!puzzle.drop({120, 220}) && !puzzle.drop({330, 110})); // Itself, too far (192).
    CHECK(puzzle.drop({230, 212}) && !puzzle.held() && puzzle.bin().size() == 3);
    CHECK(puzzle.simulation().bodies()[0].belt == 1);
    // Detached at one end, still attached at the other one.
    CHECK(puzzle.pick_up({275, 215}) && puzzle.path().front() == 0);
    CHECK(puzzle.simulation().bodies()[0].belt == tim::no_body);
    CHECK(puzzle.drop({230, 212}));

    // Running gives the board back as it was.
    CHECK(puzzle.run() && !puzzle.run() && puzzle.status() == Status::Running);
    CHECK(!puzzle.take_from_bin(0) && !puzzle.pick_up({330, 110}));
    puzzle.step();
    CHECK(puzzle.simulation().steps() == 1);
    puzzle.stop();
    CHECK(puzzle.status() == Status::Editing && puzzle.simulation().steps() == 0);

    CHECK(puzzle.pick_up({330, 110}) && puzzle.held()->part_type == 6);
    puzzle.return_to_bin();
    CHECK(!puzzle.held() && puzzle.bin().size() == 4);
    CHECK(puzzle.bin()[in_bin(puzzle, 6)].flags1 == 0x4c00);
}

void test_puzzle_belt_follows() {
    tim::Puzzle puzzle(puzzle_level(), 6);
    CHECK(puzzle.take_from_bin(in_bin(puzzle, 6)) && puzzle.drop({330, 110}));
    const auto place_belt = [&] {
        CHECK(puzzle.take_from_bin(in_bin(puzzle, 8)));
        CHECK(puzzle.drop({230, 212}) && puzzle.drop({330, 110}));
    };
    place_belt();
    const auto linked = [&] { return puzzle.simulation().bodies()[1].belt != tim::no_body; };
    CHECK(linked() && puzzle.pick_up({310, 110}) && !linked());
    CHECK(puzzle.drop({310, 142}) && linked() && in_bin(puzzle, 8) == puzzle.bin().size());
    CHECK(puzzle.pick_up({310, 142}) && puzzle.drop({500, 40})); // Too far: back to the bin.
    CHECK(!linked() && in_bin(puzzle, 8) != puzzle.bin().size());
}

void test_puzzle_resizing() {
    tim::Puzzle puzzle(puzzle_level(), 6);
    CHECK(puzzle.take_from_bin(in_bin(puzzle, 2)));
    CHECK(puzzle.resize_held(1, 0) && puzzle.held()->state1 == 2 && puzzle.held()->size.first == 48);
    CHECK(!puzzle.resize_held(0, 1) && puzzle.resize_held(9, 0) && puzzle.held()->state1 == 3);
    CHECK(!puzzle.resize_held(1, 0));
    CHECK(puzzle.flip_held(true) && (puzzle.held()->flags2 & 0x30) == 0x10);
    puzzle.return_to_bin();
    CHECK(puzzle.take_from_bin(in_bin(puzzle, 1)));
    // Bars are one tile thick.
    CHECK(!puzzle.resize_held(0, 1) && puzzle.resize_held(-1, 0) && puzzle.resize_held(0, 2));
    CHECK((puzzle.held()->size == tim::Part::Size{16, 48}) && !puzzle.resize_held(1, 0));
    puzzle.return_to_bin();
    // Free position, but never entirely outside.
    CHECK(puzzle.take_from_bin(in_bin(puzzle, 0)));
    puzzle.move_held({103, 57});
    CHECK((puzzle.held()->original_pos == tim::Part::Position{79, 33}));
    puzzle.move_held({-500, 2000});
    CHECK((puzzle.held()->original_pos == tim::Part::Position{-28, 349}));
}

} // namespace

int main() {
    test_trigonometry();
    test_fall_and_rest();
    test_slope_and_sides();
    test_trampoline();
    test_seesaw();
    test_rope_and_pulleys();
    test_glove();
    test_belt_and_conveyor();
    test_order_and_overlap();
    test_goals();
    test_puzzle_editing();
    test_puzzle_belt_follows();
    test_puzzle_resizing();
    test_part_table();
    test_fall_parameters();
    test_simple_sprites();
    test_composed_sprites();
    test_tiles();
    if (failures == 0) {
        std::cout << "All game tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
