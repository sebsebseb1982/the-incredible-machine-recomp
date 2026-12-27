// Solves original puzzles through the same calls as the player's cursor. Needs
// the data of the game: tim-solution-tests DIRECTORY.
//
// The solutions of L6, L29, L31 and L35 are those their designers left in the files, as
// positions of the parts still in the bin: winning with them checks the simulation
// independently. Those of solutions.inc were found by a search around such positions;
// their number of steps detects any change of the simulation.

#include "../src/core/resource.h"
#include "../src/game/puzzle.h"

#include <algorithm>
#include <charconv>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using tim::Point;
using tim::Puzzle;

void require(bool condition, const std::string& what) {
    if (!condition) {
        throw std::runtime_error(what);
    }
}

void take(Puzzle& puzzle, std::uint16_t type) {
    const auto found = std::ranges::find(puzzle.bin(), type, &tim::Part::part_type);
    require(found != puzzle.bin().end() &&
                puzzle.take_from_bin(static_cast<std::size_t>(found - puzzle.bin().begin())),
            "part " + std::to_string(type) + " not available");
}

// `position` is the one stored in levels.
void place(Puzzle& puzzle, Point position) {
    Point cursor{static_cast<std::int16_t>(position.x + 16), static_cast<std::int16_t>(position.y + 16)};
    puzzle.move_held(cursor);
    const auto held = puzzle.held()->original_pos;
    cursor.x = static_cast<std::int16_t>(cursor.x + position.x - held.first);
    cursor.y = static_cast<std::int16_t>(cursor.y + position.y - held.second);
    require(puzzle.drop(cursor), "no room at " + std::to_string(position.x) + "," +
                                     std::to_string(position.y));
    const auto& bodies = puzzle.simulation().bodies();
    require(std::ranges::find(bodies, position, &tim::Body::position) != bodies.end(),
            "misplaced part");
}

void connect(Puzzle& puzzle, Point first, Point second) {
    take(puzzle, 8);
    require(puzzle.drop(first) && puzzle.drop(second), "belt refused");
}

void solve_1(Puzzle& puzzle) {
    for (const auto position : {Point{8, 296}, Point{152, 296}, Point{280, 184}}) {
        take(puzzle, 6);
        place(puzzle, position);
    }
    for (const auto position : {Point{344, 72}, Point{376, 88}}) {
        take(puzzle, 2);
        place(puzzle, position);
    }
    connect(puzzle, {30, 320}, {80, 296});
    connect(puzzle, {180, 320}, {190, 216});
    connect(puzzle, {300, 208}, {280, 88});
}

void solve_2(Puzzle& puzzle) {
    take(puzzle, 6);
    require(puzzle.flip_held(false), "cage not flipped");
    place(puzzle, {456, 104});
    take(puzzle, 9);
    place(puzzle, {465, 62});
    connect(puzzle, {480, 130}, {480, 216});
}

// Places the parts where the designer had them. Belts are not stored.
void place_stored(Puzzle& puzzle, std::size_t count) {
    std::size_t placed = 0;
    for (std::size_t i = 0; i < puzzle.bin().size();) {
        const auto& part = puzzle.bin()[i];
        const Point position{part.original_pos.first, part.original_pos.second};
        if (part.part_type == 8 || position.x <= 0) {
            ++i;
            continue;
        }
        require(puzzle.take_from_bin(i), "part not available");
        place(puzzle, position);
        ++placed;
    }
    require(placed == count, "unexpected bin");
}

// A chain of six seesaws, the pillars show where.
void solve_4(Puzzle& puzzle) {
    take(puzzle, 3);
    place(puzzle, {184, 88});
    for (const std::int16_t x : {72, 184, 296}) {
        take(puzzle, 3);
        require(puzzle.flip_held(false), "seesaw not flipped");
        place(puzzle, {x, 264});
    }
}

// The solution its text explains: a rope through the pulleys, a shorter incline.
void solve_20(Puzzle& puzzle) {
    take(puzzle, 3);
    require(puzzle.flip_held(false), "seesaw not flipped");
    place(puzzle, {152, 152});
    take(puzzle, 2);
    require(puzzle.resize_held(-1, 0), "incline not shorter");
    place(puzzle, {264, 184});
    take(puzzle, 10);
    for (const auto cursor : {Point{170, 190}, Point{248, 312}, Point{360, 312}, Point{376, 200}}) {
        require(puzzle.drop(cursor), "rope refused");
    }
    require(!puzzle.held(), "rope not tied");
}

// Two ropes, each holding two buckets, and balls in the buckets.
void solve_29(Puzzle& puzzle) {
    place_stored(puzzle, 4);
    const auto connect = [&puzzle](std::initializer_list<Point> cursors) {
        take(puzzle, 10);
        for (const auto cursor : cursors) {
            require(puzzle.drop(cursor), "rope refused");
        }
        require(!puzzle.held(), "rope not tied");
    };
    connect({{205, 250}, {207, 27}, {278, 23}, {285, 222}});
    connect({{387, 282}, {389, 121}, {487, 115}, {494, 230}});
}

void solve_31(Puzzle& puzzle) {
    place_stored(puzzle, 4);
    connect(puzzle, {150, 190}, {250, 184});
}

struct Solution {
    int level;
    unsigned long long steps;
    std::string_view moves;
};

constexpr Solution solutions[] = {
#include "solutions.inc"
};

void replay(Puzzle& puzzle, std::string_view moves) {
    while (!moves.empty()) {
        const auto end = std::min(moves.find(' '), moves.size());
        const auto move = moves.substr(0, end);
        moves.remove_prefix(std::min(end + 1, moves.size()));
        const char* next = move.data() + 1;
        const char* last = move.data() + move.size();
        const auto number = [&] {
            std::int16_t value = 0;
            next = std::from_chars(next, last, value).ptr;
            next += next != last ? 1 : 0;
            return value;
        };
        if (move[0] == 't') {
            take(puzzle, static_cast<std::uint16_t>(number()));
        } else if (move[0] == 'd') {
            const auto x = number();
            const auto y = number();
            require(puzzle.drop({x, y}), "refused: " + std::string(move));
        } else {
            require(puzzle.flip_held(move[0] == 'v'), "not flipped");
        }
    }
    require(!puzzle.held(), "part left in hand");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: tim-solution-tests DATA_DIRECTORY\n";
        return 2;
    }
    try {
        const auto archive = tim::ResourceArchive::open(argv[1]);
        const auto check = [&archive](int number, const std::function<void(Puzzle&)>& solve) {
            const auto name = "L" + std::to_string(number) + ".LEV";
            const auto level = tim::Level::parse(archive.load(name), tim::LevelMode::Puzzle);
            const auto play = [](Puzzle& puzzle) {
                require(puzzle.run(), "cannot run");
                for (int i = 0; i < 1200 && puzzle.status() == Puzzle::Status::Running; ++i) {
                    puzzle.step();
                }
                return puzzle.status() == Puzzle::Status::Solved;
            };
            Puzzle puzzle(level, number);
            solve(puzzle);
            require(play(puzzle), name + ": not solved");
            const auto steps = puzzle.simulation().steps();
            puzzle.stop();
            // The time limit of L70 goes on from one run to the next.
            require(play(puzzle) && (number == 70 || puzzle.simulation().steps() == steps),
                    name + ": second run differs");
            std::cout << name << " solved in " << steps << " steps\n";
            return steps;
        };
        check(1, solve_1);
        check(2, solve_2);
        check(4, solve_4);
        check(6, [](Puzzle& puzzle) { place_stored(puzzle, 3); });
        check(20, solve_20);
        check(29, solve_29);
        check(31, solve_31);
        check(35, [](Puzzle& puzzle) { place_stored(puzzle, 8); });
        for (const auto& solution : solutions) {
            const auto steps = check(solution.level, [&solution](Puzzle& puzzle) {
                replay(puzzle, solution.moves);
            });
            require(steps == solution.steps, "L" + std::to_string(solution.level) +
                                                 ": the simulation has changed");
        }
        // The other puzzles must at least be complete, and not won by themselves.
        for (int number = 1; number <= 87; ++number) {
            const auto level = tim::Level::parse(
                archive.load("L" + std::to_string(number) + ".LEV"), tim::LevelMode::Puzzle);
            Puzzle puzzle(level, number);
            require(puzzle.is_complete() && puzzle.run(), "L" + std::to_string(number));
            for (int i = 0; i < 1000; ++i) {
                puzzle.step();
            }
            require(puzzle.status() == Puzzle::Status::Running,
                    "L" + std::to_string(number) + ": solved without any part");
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "solution test failed: " << error.what() << '\n';
        return 1;
    }
}
