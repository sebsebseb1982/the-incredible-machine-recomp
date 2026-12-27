// Freeform machines, their files, passwords and progress. With the data of the game,
// also checks them on its levels: tim-machine-tests [DIRECTORY].

#include "../src/core/resource.h"
#include "../src/game/machine.h"
#include "../src/game/progress.h"
#include "parts.h"

#include <algorithm>
#include <iostream>
#include <map>
#include <set>
#include <string>

using namespace tim;
using namespace tim::test;

namespace {

// Everything the original reads again.
bool same_part(const Part& a, const Part& b) {
    // Flag 2, set on parts with a belt, is missing in the file of L21; those of L11 and
    // L12 show a socket as free although a part is plugged into it.
    const bool socket = a.part_type == 21;
    return a.part_type == b.part_type && a.flags1 == b.flags1 && ((a.flags2 ^ b.flags2) & ~2) == 0 &&
           a.flags3.value_or(0) == b.flags3.value_or(0) && (socket || a.state1 == b.state1) &&
           a.state2 == b.state2 && a.size_something2 == b.size_something2 &&
           a.original_pos == b.original_pos && a.belt_loc == b.belt_loc &&
           a.belt_width == b.belt_width;
}

bool same_run(Simulation first, Simulation second, int steps) {
    // Lists are in the opposite order in the second one: compare as sets.
    const auto state = [](const Simulation& simulation) {
        std::multiset<std::array<int, 5>> result;
        for (const auto& body : simulation.bodies()) {
            result.insert({body.type, body.position.x, body.position.y, body.state, body.activity});
        }
        return result;
    };
    first.reset();
    second.reset();
    for (int i = 0; i < steps; ++i) {
        if (state(first) != state(second)) {
            return false;
        }
        first.step();
        second.step();
    }
    return state(first) == state(second);
}

void test_new_parts() {
    CHECK(freeform_types(1, 1).size() == 45);
    const auto has = [](int month, int day, std::uint16_t type) {
        return std::ranges::count(freeform_types(month, day), type) == 1;
    };
    CHECK(has(2, 14, 33) && has(10, 31, 32) && has(12, 25, 34));
    CHECK(!has(2, 13, 33) && !has(12, 31, 32) && !has(11, 25, 34));
    for (std::uint16_t type = 0; type <= 50; ++type) {
        if (type == 20 || type == 41 || type == 49) {
            continue;
        }
        const auto part = new_part(type);
        CHECK(part.part_type == type);
        CHECK((part.flags1 & 0x8800) == 0x0800); // In the bin, not locked.
        CHECK(find_part_type(type) != nullptr);
    }
    try {
        (void)new_part(41);
        CHECK(false);
    } catch (const FormatError&) {
    }
}

void test_round_trip() {
    Simulation simulation(0x110, 0x43);
    const auto place = [](std::uint16_t type, int x, int y) {
        auto part = new_part(type);
        part.flags1 = static_cast<std::uint16_t>(
            (part.flags1 & ~0x0800) | ((part.flags1 & 0x4000) != 0 ? 0x2000 : 0x1000));
        part.original_pos = {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y)};
        return part;
    };
    simulation.add(place(1, 0, 300));
    const auto motor = simulation.add(place(50, 100, 250));
    simulation.add(place(21, 100, 216));
    const auto belt_wheel = simulation.add(place(14, 200, 250));
    simulation.add_belt(place(8, 0, 0), motor, belt_wheel);
    CHECK(simulation.plug_in(motor) );
    const auto weight = simulation.add(place(17, 300, 100));
    const auto other = simulation.add(place(17, 400, 100));
    const auto wheel = simulation.add(place(7, 340, 20));
    const auto second_wheel = simulation.add(place(7, 380, 20));
    CHECK(simulation.add_rope(place(10, 0, 0), {weight, other}, {0, 0}, {wheel, second_wheel}) !=
          no_body);
    const auto bytes = serialize_level(to_level(simulation, first_music));
    const auto level = Level::parse(bytes);
    CHECK(level.static_parts.size() == simulation.fixed().size());
    CHECK(level.moving_parts.size() == 2);
    CHECK(level.gravity == 0x110 && level.air_pressure == 0x43 && level.music_track == 0x3e9);
    CHECK(serialize_level(level) == bytes);
    const Simulation again(level);
    CHECK(again.bodies().size() == simulation.bodies().size());
    CHECK(same_run(simulation, again, 400));
}

void test_passwords() {
    const std::string text = "ONE\r\nTWO\r\nTHREE\r\n\r\nNOT READ\r\n";
    const Passwords passwords(Bytes(text.begin(), text.end()));
    CHECK(passwords.after(1) == "ONE" && passwords.after(3) == "THREE" && passwords.after(4).empty());
    CHECK(passwords.puzzle("one") == 2 && passwords.puzzle("THREE-Z") == 4);
    CHECK(!passwords.puzzle("FOUR") && !passwords.puzzle("") && !passwords.puzzle("-12345"));

    CHECK(score_of("ONE") == 0u);
    for (const std::uint32_t score : {0u, 1u, 700u, 4660u, 100000u, 0xfffffu}) {
        const auto code = with_score("ONE", score);
        CHECK(score_of(code) == score);
        CHECK(code.find('0') == std::string::npos && code.find('O', 3) == std::string::npos);
        CHECK(score_of(ascii_upper(code)) == score);
        CHECK(passwords.puzzle(code) == 2);
        auto wrong = code;
        wrong[4] = wrong[4] == '1' ? '2' : '1';
        CHECK(score_of(wrong) != score);
    }
    // Worked out by hand: the score in base 16, then 226 or 225 times the score in base 34.
    CHECK(with_score("ONE", 1000) == "ONE-ZZ3E85PH2");
    CHECK(with_score("SIERRA", 700) == "SIERRA-ZZ2BC4Z8C");
    CHECK(!score_of("ONE-") && !score_of("ONE-12"));
}

void test_progress() {
    const Progress progress{12, 3};
    CHECK(progress.serialize() == (Bytes{12, 0, 3, 0}));
    CHECK(Progress::parse(progress.serialize(), 87) == progress);
    CHECK(Progress::parse({200, 0, 6, 0}, 87)->unlocked == 87);
    CHECK(!Progress::parse({0, 0, 6, 0}, 87) && !Progress::parse({1, 0, 7, 0}, 87));
    CHECK(!Progress::parse({1, 0}, 87));
}

void test_data(const std::string& directory) {
    const auto archive = ResourceArchive::open(directory);
    std::map<std::uint16_t, int> bin_parts;
    for (int number = 1; number <= 87; ++number) {
        const auto name = "L" + std::to_string(number) + ".LEV";
        const auto bytes = archive.load(name);
        const auto level = Level::parse(bytes, LevelMode::Puzzle);
        const auto written = serialize_level(level);
        const auto again = Level::parse(written, LevelMode::Puzzle);
        // Links are written as 1; the original stored addresses.
        CHECK(written.size() == bytes.size());
        CHECK(serialize_level(again) == written);

        const Simulation simulation(level);
        const auto saved = to_level(simulation, level.music_track);
        CHECK(saved.static_parts.size() == level.static_parts.size());
        // Fixed parts are read in the opposite order, by the original too.
        const Simulation twice(to_level(Simulation(saved), level.music_track));
        std::size_t different = 0;
        for (std::size_t i = 0; i < saved.static_parts.size(); ++i) {
            const auto& before = level.static_parts[level.static_parts.size() - 1 - i];
            different += same_part(saved.static_parts[i], before) ? 0 : 1;
        }
        if (different != 0 || !same_run(simulation, twice, 300)) {
            ++failures;
            std::cerr << name << ": saved machine differs (" << different << " parts)\n";
        }
        for (const auto& part : *level.bin_parts) {
            const auto fresh = new_part(part.part_type);
            // Those that the designer did not turn nor resize.
            if (part.flags2 == fresh.flags2 && part.state1 == fresh.state1 &&
                part.size_something2 == fresh.size_something2) {
                ++bin_parts[part.part_type];
                CHECK(part.belt_loc == fresh.belt_loc && part.flags1 == fresh.flags1);
                CHECK(part.size == fresh.size || part.part_type == 5);
                if (part.part_type != 7) {
                    CHECK(part.rope_1_loc == fresh.rope_1_loc &&
                          part.rope_2_loc == fresh.rope_2_loc);
                }
            }
        }
    }
    std::cout << bin_parts.size() << " types of new parts compared with the bins of the puzzles\n";
    const Passwords passwords(archive.load("PASSWORD.TXT"));
    std::set<std::string> words;
    for (int number = 1; number < 87; ++number) {
        words.insert(passwords.after(number));
        CHECK(passwords.puzzle(passwords.after(number)) == number + 1);
    }
    CHECK(words.size() == 86);
}

} // namespace

int main(int argc, char** argv) {
    try {
        test_new_parts();
        test_round_trip();
        test_passwords();
        test_progress();
        if (argc == 2) {
            test_data(argv[1]);
        }
    } catch (const std::exception& error) {
        std::cerr << "machine test failed: " << error.what() << '\n';
        return 1;
    }
    if (failures != 0) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "machine tests passed\n";
    return 0;
}
