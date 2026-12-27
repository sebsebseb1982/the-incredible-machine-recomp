// What each part does to the others, on small machines.

#include "../src/game/puzzle.h"
#include "../src/game/simulation.h"
#include "parts.h"

#include <algorithm>
#include <iostream>
#include <vector>

namespace {

using namespace tim::test;
using tim::Body;
using tim::no_body;
using tim::Part;
using tim::Point;
using tim::Simulation;

constexpr std::uint16_t flipped = 0x10;
constexpr std::uint16_t removed = 0x2000;

Part running(Part part) {
    part.state2 = 1;
    return part;
}

Part flip(Part part) {
    part.flags2 ^= flipped;
    return part;
}

Part moving(std::uint16_t type, int x, int y, Part::Size size, std::uint16_t flags2 = 0,
            std::uint16_t flags3 = 8) {
    auto result = fixed(type, x, y, size, 0x9000, flags2);
    result.flags3 = flags3;
    return result;
}

Part balloon(int x, int y) {
    auto result = moving(4, x, y, {32, 48}, 4);
    result.rope_1_loc = {15, 47};
    return result;
}

Part gun(int x, int y) {
    return fixed(27, x, y, {64, 31}, 0xe400, 0x1004);
}

Part hook(int x, int y) {
    auto result = fixed(23, x, y, {16, 16}, 0xe200, 4);
    result.rope_1_loc = {8, 14};
    return result;
}

Part bucket(int x, int y) {
    auto result = moving(17, x, y, {40, 48}, 4);
    result.flags1 = 0x9020;
    result.size_something2 = {37, 48};
    result.rope_1_loc = {18, 0};
    return result;
}

Part gear(int x, int y) {
    auto result = fixed(14, x, y, {40, 35}, 0xe000, 1);
    result.size_something2 = {32, 32};
    result.belt_loc = {13, 13};
    result.belt_width = 8;
    return result;
}

Part with_fuse(Part part) {
    part.flags3 = static_cast<std::uint16_t>(part.flags3.value_or(0) | 4);
    return part;
}

bool is_removed(const Body& body) {
    return (body.flags2 & removed) != 0;
}

std::size_t count(const Simulation& simulation, std::uint16_t type) {
    return static_cast<std::size_t>(std::ranges::count_if(
        simulation.bodies(), [&](const Body& body) { return body.type == type && !is_removed(body); }));
}

// Steps until the condition holds, or -1.
template <typename Condition> int run_until(Simulation& simulation, int limit, Condition condition) {
    for (int i = 1; i <= limit; ++i) {
        simulation.step();
        if (condition()) {
            return i;
        }
    }
    return -1;
}

void test_gun_and_balloon() {
    for (const bool mirrored : {false, true}) {
        Simulation simulation(272, 67);
        const auto shooter = running(gun(200, 100));
        const auto pistol = simulation.add(mirrored ? flip(shooter) : shooter);
        const int target_x = mirrored ? 60 : 340;
        simulation.add(wall(target_x - 16, 64, 64, 16)); // Holds the balloon.
        const auto target = simulation.add(balloon(target_x, 80));
        CHECK(simulation.bodies().size() == 3);
        steps(simulation, 3);
        CHECK(simulation.bodies()[pistol].state == 3 && count(simulation, 20) == 1);
        CHECK(run_until(simulation, 30, [&] { return is_removed(simulation.bodies()[target]); }) > 6);
        steps(simulation, 30);
        CHECK(simulation.bodies()[pistol].state == 6); // One shot only.
        CHECK(count(simulation, 20) == 0);             // The bullet is lost.
        simulation.reset();
        CHECK(simulation.bodies().size() == 3 && !is_removed(simulation.bodies()[target]));
        CHECK(simulation.bodies()[pistol].state == 0 && simulation.moving().size() == 1);
    }
}

void test_scissors_cut_ropes() {
    Simulation simulation(272, 67);
    const auto anchor = simulation.add(hook(200, 40));
    const auto load = simulation.add(bucket(190, 120));
    const auto blades = simulation.add(fixed(37, 170, 70, {40, 34}, 0xe400, 0x1000));
    const auto rope =
        simulation.add_rope(fixed(10, -1, -1, {0, 0}), {anchor, load}, {0, 0}, {});
    CHECK(rope != no_body);
    steps(simulation, 60);
    const auto& bodies = simulation.bodies();
    CHECK(bodies[load].position.y < 130); // It hangs.
    CHECK(bodies.size() == 4 && bodies[blades].state == 0);

    simulation.reset();
    simulation.add(ball(43, 175, 20)); // Falls on the handles.
    CHECK(run_until(simulation, 60, [&] { return bodies[blades].state == 1; }) > 0);
    CHECK(count(simulation, 49) == 2 && count(simulation, 10) == 2);
    CHECK(run_until(simulation, 60, [&] { return bodies[load].position.y > 300; }) > 0);

    simulation.reset();
    CHECK(bodies.size() == 5 && bodies[load].ropes[0] == rope && bodies[anchor].ropes[0] == rope);
    CHECK(bodies[rope].rope.ends[0] == anchor && bodies[rope].rope.ends[1] == load);
}

void test_gears() {
    Simulation simulation(272, 67);
    const auto motor = simulation.add(running(cage(100, 40)));
    std::vector<std::size_t> wheels;
    for (const int x : {104, 136, 168}) {
        wheels.push_back(simulation.add(gear(x, 120)));
    }
    simulation.add_belt(fixed(8, -1, -1, {0, 0}), motor, wheels[0]);
    simulation.reset();
    steps(simulation, 5);
    std::vector<int> turns;
    for (const auto wheel : wheels) {
        const auto& body = simulation.bodies()[wheel];
        turns.push_back((body.state - body.older_state) & 3);
    }
    CHECK((turns == std::vector<int>{1, 3, 1})); // Neighbours turn the other way.

    // A second cage that turns against the first one stops everything.
    const auto other = simulation.add(running(cage(180, 40)));
    simulation.add_belt(fixed(8, -1, -1, {0, 0}), other, wheels[1]);
    simulation.reset();
    steps(simulation, 5);
    for (const auto wheel : wheels) {
        const auto& body = simulation.bodies()[wheel];
        CHECK(body.state == body.older_state);
    }
}

void test_gears_throw_and_pop() {
    Simulation simulation(272, 67);
    const auto motor = simulation.add(running(cage(100, 200)));
    const auto wheel = simulation.add(gear(104, 120));
    simulation.add_belt(fixed(8, -1, -1, {0, 0}), motor, wheel);
    const auto thrown = simulation.add(ball(28, 112, 80));
    steps(simulation, 60);
    CHECK(std::abs(simulation.bodies()[thrown].position.x - 112) > 20);
    const auto target = simulation.add(balloon(106, 200));
    simulation.remove(motor);
    simulation.reset();
    steps(simulation, 60);
    CHECK(simulation.bodies()[target].state == 0); // The gear does not turn.
}

void test_plugs() {
    Simulation simulation(272, 67);
    auto lever = fixed(21, 100, 100, {48, 32}, 0xe200, 0);
    lever.flags3 = 2;
    auto blower = fixed(24, 152, 104, {32, 32}, 0xe400, 0x1000);
    blower.flags3 = 1;
    const auto source = simulation.add(lever);
    const auto far = simulation.add(fixed(24, 250, 250, {32, 32}, 0xe400, 0x1000));
    const auto propeller = simulation.add(blower);
    CHECK(simulation.plug_in(propeller) && !simulation.plug_in(far));
    const auto& bodies = simulation.bodies();
    CHECK(bodies[source].plugs[0] == propeller && bodies[source].state == 1);
    simulation.add(wall(190, 136, 160, 16));
    const auto light = simulation.add(ball(44, 200, 121));
    simulation.reset();
    steps(simulation, 40);
    CHECK(bodies[propeller].activity == 0 && bodies[light].position.x == 200);

    // The same switch, moved by a ball that falls on it.
    auto on = lever;
    on.state1 = 0;
    simulation.remove(source);
    CHECK(bodies[propeller].plugs[0] == no_body);
    const auto second = simulation.add(on);
    CHECK(simulation.plug_in(propeller) && bodies[second].state == 1);
    const auto thrown = simulation.add(ball(28, 108, 40));
    simulation.reset();
    CHECK(run_until(simulation, 60, [&] { return bodies[second].activity != 0; }) > 0);
    CHECK(bodies[second].state == 5 && bodies[thrown].moving);
    steps(simulation, 40);
    CHECK(bodies[propeller].activity == 1 && bodies[light].position.x > 200);
}

void test_wind() {
    for (const std::uint16_t type : {16, 24}) {
        Simulation simulation(272, 67);
        const auto size = type == 16 ? Part::Size{64, 48} : Part::Size{32, 32};
        const auto source =
            simulation.add(running(fixed(type, 100, 100, size, 0xe400, type == 24 ? 0x1000 : 0)));
        const int floor = 100 + size.second;
        simulation.add(wall(100 + size.first, floor, 240, 16));
        const auto light = simulation.add(ball(44, 180, floor - 15));
        const auto heavy = simulation.add(ball(0, 220, floor - 32));
        auto sails = fixed(40, 300, floor - 48, {40, 48}, 0xe400, 0x801);
        const auto mill = simulation.add(sails);
        steps(simulation, 5);
        const auto& bodies = simulation.bodies();
        CHECK(bodies[light].position.x > 180);
        CHECK(bodies[light].position.x - 180 > bodies[heavy].position.x - 220);
        CHECK(bodies[mill].activity == 1);
        CHECK(bodies[source].state != 0);
    }
}

void test_candle_and_dynamite() {
    Simulation simulation(272, 67);
    const auto floor = simulation.add(wall(40, 200, 96, 16));
    const auto bomb = simulation.add(with_fuse(moving(19, 104, 172, {48, 28})));
    steps(simulation, 40);
    CHECK(!is_removed(simulation.bodies()[bomb]) && simulation.bodies()[bomb].state == 0);
    // A candle under the wick.
    const auto candle_floor = simulation.add(wall(136, 224, 64, 16));
    const auto flame = simulation.add(running(with_fuse(moving(45, 138, 190, {32, 32}))));
    simulation.reset();
    CHECK(run_until(simulation, 60, [&] { return is_removed(simulation.bodies()[bomb]); }) > 5);
    CHECK(simulation.bodies()[flame].state != 0);
    steps(simulation, 6);
    CHECK(count(simulation, 41) == 0);
    CHECK(simulation.bodies()[floor].size.width == 64); // The end is gone.
    CHECK(simulation.bodies()[floor].position.x == 40);
    CHECK(simulation.bodies()[candle_floor].size.width <= 64);
    simulation.reset();
    CHECK(simulation.bodies()[floor].size.width == 96);
    CHECK(!is_removed(simulation.bodies()[bomb]));
}

void test_magnifier_and_cannon() {
    // Flashlight, magnifier, cannon, as in L14.
    Simulation simulation(272, 67);
    simulation.add(running(fixed(25, 56, 82, {32, 17}, 0xe400, 0)));
    const auto lens = simulation.add(fixed(30, 96, 80, {16, 37}, 0xe400, 0));
    const auto barrel = simulation.add(with_fuse(fixed(18, 122, 90, {64, 52}, 0xe400, 0x1000)));
    steps(simulation, 10);
    const auto& bodies = simulation.bodies();
    CHECK(bodies[lens].focus == barrel && bodies[barrel].activity == 0);
    CHECK(bodies[barrel].heat > 5 && count(simulation, 43) == 0);
    CHECK(run_until(simulation, 60, [&] { return count(simulation, 43) == 1; }) > 20);
    const auto shot = bodies.size() - 1;
    CHECK(bodies[shot].type == 43 && bodies[shot].velocity.x > 0x2000 && bodies[shot].velocity.y < 0);
    steps(simulation, 30);
    CHECK(bodies[barrel].state == 11 && count(simulation, 43) == 1);

    // Without light, nothing.
    Simulation dark(272, 67);
    dark.add(fixed(25, 56, 82, {32, 17}, 0xe400, 0));
    dark.add(fixed(30, 96, 80, {16, 37}, 0xe400, 0));
    const auto cold = dark.add(with_fuse(fixed(18, 122, 90, {64, 52}, 0xe400, 0x1000)));
    steps(dark, 100);
    CHECK(dark.bodies()[cold].heat == 0 && dark.bodies()[cold].state == 0);
}

void test_solar_panel() {
    for (const bool lit : {false, true}) {
        Simulation simulation(272, 67);
        auto panel = fixed(38, 100, 100, {72, 32}, 0xe000, 0);
        panel.flags3 = 2;
        const auto source = simulation.add(panel);
        const auto bulb = fixed(29, 120, 130, {32, 54}, 0xe200, 0x1004);
        simulation.add(lit ? running(bulb) : bulb);
        auto engine = fixed(50, 30, 100, {56, 47}, 0xe400, 0x1);
        engine.flags3 = 1;
        engine.original_pos = {40, 100};
        const auto motor = simulation.add(engine);
        CHECK(simulation.plug_in(motor));
        steps(simulation, 20);
        CHECK(simulation.bodies()[source].activity == (lit ? 1 : 0));
        CHECK((simulation.bodies()[motor].activity != 0) == lit);
    }
}

void test_animals() {
    Simulation simulation(272, 67);
    simulation.add(wall(40, 200, 240, 16));
    simulation.add(wall(280, 200, 240, 16));
    const auto hunter = simulation.add(moving(12, 60, 159, {40, 41}, 0x8010));
    const auto prey = simulation.add(moving(42, 240, 189, {24, 11}));
    const auto& bodies = simulation.bodies();
    steps(simulation, 30);
    CHECK(bodies[hunter].position.x == 60); // Too far.
    simulation.add(moving(42, 180, 189, {24, 11}));
    simulation.reset();
    const auto close = bodies.size() - 1;
    steps(simulation, 5);
    CHECK(bodies[close].position.x > 180); // It runs away,
    CHECK(run_until(simulation, 200, [&] { return is_removed(bodies[close]); }) > 0 ||
          bodies[close].position.x > 300);
    CHECK(bodies[hunter].position.x > 60); // chased by the cat.
    CHECK(bodies[prey].moving);
}

void test_fish_bowl() {
    Simulation simulation(272, 67);
    simulation.add(wall(80, 200, 96, 16));
    const auto bowl = simulation.add(fixed(15, 100, 152, {48, 48}, 0xe000, 0x1000));
    const auto weight = simulation.add(ball(0, 108, 40));
    CHECK(simulation.bodies()[bowl].edges == simulation.bodies()[bowl].outline.size());
    CHECK(run_until(simulation, 60, [&] { return simulation.bodies()[bowl].state > 10; }) > 5);
    CHECK(simulation.bodies()[bowl].edges == 3);
    steps(simulation, 100);
    CHECK(simulation.bodies()[bowl].state > 10); // Forever.
    CHECK(simulation.bodies()[weight].position.y > 152);
}

void test_detonator() {
    Simulation simulation(272, 67);
    const auto plunger = simulation.add(fixed(22, 100, 200, {135, 47}, 0xe400, 0x1004));
    simulation.add(ball(0, 220, 60));
    const auto& bodies = simulation.bodies();
    steps(simulation, 1);
    CHECK(bodies[plunger].state == 0);
    const int pushed = run_until(simulation, 80, [&] { return bodies[plunger].state == 2; });
    CHECK(pushed > 5 && count(simulation, 41) == 1);
    steps(simulation, 10);
    CHECK(count(simulation, 41) == 0 && bodies[plunger].state == 2);
}

void test_jack_in_the_box() {
    Simulation simulation(272, 67);
    const auto motor = simulation.add(running(cage(20, 100)));
    auto box = fixed(13, 120, 100, {32, 32}, 0xe400, 0x1001);
    box.belt_loc = {8, 9};
    box.belt_width = 14;
    const auto jack = simulation.add(box);
    simulation.add_belt(fixed(8, -1, -1, {0, 0}), motor, jack);
    const auto thrown = simulation.add(ball(28, 128, 85));
    const auto& bodies = simulation.bodies();
    const int opened = run_until(simulation, 120, [&] { return bodies[jack].state >= 8; });
    CHECK(opened >= 48 && opened <= 52); // Six turns of eight images.
    CHECK(bodies[thrown].velocity.y < 0 && bodies[thrown].velocity.x < 0);
    steps(simulation, 15);
    CHECK(bodies[jack].state == 18);
}

void test_monkey() {
    Simulation simulation(272, 67);
    auto rider = fixed(31, 100, 100, {92, 79}, 0xe400, 5);
    rider.belt_loc = {47, 40};
    rider.belt_width = 14;
    rider.rope_1_loc = {80, 20};
    const auto monkey = simulation.add(rider);
    const auto carpet = simulation.add(conveyor(110, 220));
    simulation.add_belt(fixed(8, -1, -1, {0, 0}), monkey, carpet);
    const auto load = simulation.add(ball(28, 150, 205));
    const auto& bodies = simulation.bodies();
    steps(simulation, 20);
    CHECK(bodies[monkey].activity == 0 && bodies[load].position.x == 150);

    // A weight on the rope raises the shade.
    const auto weight = simulation.add(bucket(bodies[monkey].position.x + 70, 200));
    CHECK(simulation.add_rope(fixed(10, -1, -1, {0, 0}), {monkey, weight}, {0, 0}, {}) != no_body);
    simulation.reset();
    CHECK(run_until(simulation, 100, [&] { return bodies[monkey].activity != 0; }) > 0);
    steps(simulation, 20);
    CHECK(bodies[load].position.x != 150);

    // A blow on the head stuns it for a while.
    simulation.add(ball(0, 130, 0));
    simulation.reset();
    CHECK(run_until(simulation, 100, [&] { return bodies[monkey].state > 4; }) > 0);
}

void test_rocket() {
    Simulation simulation(272, 67);
    simulation.add(wall(80, 252, 64, 16));
    const auto rocket = simulation.add(running(with_fuse(moving(36, 100, 200, {16, 52}, 0x1000))));
    const auto candle = simulation.add(with_fuse(moving(45, 92, 280, {32, 32})));
    simulation.add(wall(80, 312, 64, 16));
    const auto& bodies = simulation.bodies();
    CHECK(run_until(simulation, 200, [&] { return bodies[rocket].position.y < -48; }) > 7);
    CHECK(bodies[candle].activity == 0);
}

void test_explosion() {
    Simulation simulation(272, 67);
    const auto floor = simulation.add(wall(40, 200, 240, 16));
    const auto light = simulation.add(ball(44, 180, 185));
    const auto heavy = simulation.add(ball(0, 60, 168));
    simulation.add(running(with_fuse(moving(19, 110, 172, {48, 28}))));
    const auto& bodies = simulation.bodies();
    steps(simulation, 8);
    CHECK(bodies[light].velocity.x > 0 && bodies[heavy].velocity.x < 0);
    CHECK(bodies[light].velocity.x > -bodies[heavy].velocity.x);
    // The hole leaves both ends of the floor, on the grid.
    CHECK(count(simulation, 1) == 2 && bodies[floor].size.width < 100);
    const auto& rest = bodies.back();
    CHECK(rest.type == 1 && rest.temporary && (rest.position.x & 15) == 8);
    CHECK(rest.position.x + rest.size.width == 280);
    simulation.reset();
    CHECK(count(simulation, 1) == 1 && bodies[floor].size.width == 240);
}

tim::Level workshop() {
    tim::Level level;
    level.gravity = 272;
    level.air_pressure = 67;
    level.bin_parts.emplace();
    const auto in_bin = [&level](Part part, std::uint16_t flips) {
        part.flags1 = static_cast<std::uint16_t>((part.flags1 & 0x7000) | 0x0800 | flips);
        level.bin_parts->push_back(part);
    };
    for (const std::uint16_t type : {12, 13, 16, 18, 19, 22, 24, 25, 27, 30, 31, 37, 40, 42, 50}) {
        auto part = fixed(type, -1, -1, {32, 32});
        if (type == 31 || type == 50) {
            part.belt_loc.first = type == 31 ? 0x2f : 0;
        }
        in_bin(part, 0x0400);
    }
    for (const std::uint16_t type : {21, 23, 29}) {
        in_bin(fixed(type, -1, -1, {32, 32}), 0x0200);
    }
    return level;
}

void test_flips() {
    tim::Puzzle puzzle(workshop(), 3);
    CHECK(puzzle.is_complete() && puzzle.bin().size() == 18);
    for (std::size_t i = 0; i < 18; ++i) {
        const auto before = puzzle.bin()[i];
        const bool vertically = (before.flags1 & 0x0200) != 0;
        CHECK(puzzle.take_from_bin(i) && !puzzle.flip_held(!vertically));
        CHECK(puzzle.flip_held(vertically));
        const auto& held = *puzzle.held();
        CHECK(held.flags2 != before.flags2 || held.state1 != before.state1);
        CHECK(puzzle.flip_held(vertically));
        CHECK(held.flags2 == before.flags2 && held.state1 == before.state1 &&
              held.belt_loc == before.belt_loc);
        puzzle.return_to_bin();
    }
}

void test_plugs_of_the_player() {
    tim::Level level;
    level.gravity = 272;
    level.air_pressure = 67;
    auto lever = fixed(21, -1, -1, {48, 32}, 0x4a00, 0);
    lever.flags3 = 2;
    auto blower = fixed(24, -1, -1, {32, 32}, 0x4c00, 0x1000);
    blower.flags3 = 9;
    level.bin_parts = {blower};
    level.bin_parts->push_back(lever);
    tim::Puzzle puzzle(level, 11);
    const auto place = [&puzzle](std::uint16_t type, Point cursor) {
        const auto found = std::ranges::find(puzzle.bin(), type, &Part::part_type);
        return puzzle.take_from_bin(static_cast<std::size_t>(found - puzzle.bin().begin())) &&
               puzzle.drop(cursor);
    };
    CHECK(place(21, {120, 112}) && place(24, {168, 112}));
    const auto& bodies = puzzle.simulation().bodies();
    CHECK(bodies.size() == 2 && bodies[0].state == 1 && bodies[0].plugs[0] == 1);
    CHECK(puzzle.pick_up({120, 112})); // The switch leaves without the plug.
    CHECK(puzzle.held()->part_type == 21 && puzzle.held()->state1 == 0);
    CHECK(bodies[1].plugs[0] == no_body);
}

} // namespace

int main() {
    test_gun_and_balloon();
    test_scissors_cut_ropes();
    test_gears();
    test_gears_throw_and_pop();
    test_plugs();
    test_wind();
    test_candle_and_dynamite();
    test_magnifier_and_cannon();
    test_solar_panel();
    test_animals();
    test_fish_bowl();
    test_detonator();
    test_jack_in_the_box();
    test_monkey();
    test_rocket();
    test_explosion();
    test_flips();
    test_plugs_of_the_player();
    if (failures == 0) {
        std::cout << "All mechanism tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
