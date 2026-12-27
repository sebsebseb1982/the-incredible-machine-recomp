// Bounded, reproducible mutation fuzzing of every parser. The only acceptable
// outcomes are success and FormatError; meant to be run under ASan/UBSan too.
//
//   tim-fuzz-tests [--iterations N] [--seed N] [--data DIR]
//
// Seeds are synthetic. --data additionally mutates the resources of a local
// copy of the game; nothing derived from them is written to disk.

#include "../src/audio/sound_player.h"
#include "../src/core/bitmap.h"
#include "../src/core/compression.h"
#include "../src/core/font.h"
#include "../src/core/level.h"
#include "../src/core/palette.h"
#include "../src/core/resource.h"
#include "../src/game/level_sprites.h"
#include "../src/game/puzzle.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using tim::Bytes;

constexpr std::size_t pixel_limit = 1u << 18;

void u16(Bytes& data, unsigned value) {
    data.push_back(static_cast<std::uint8_t>(value));
    data.push_back(static_cast<std::uint8_t>(value >> 8));
}

void u32(Bytes& data, std::uint32_t value) {
    u16(data, value & 0xffffu);
    u16(data, value >> 16);
}

void append(Bytes& data, const Bytes& other) {
    data.insert(data.end(), other.begin(), other.end());
}

Bytes chunk(std::string_view id, const Bytes& payload, bool container = false) {
    Bytes result(id.begin(), id.end());
    result.push_back(':');
    u32(result, static_cast<std::uint32_t>(payload.size()) | (container ? 0x80000000u : 0u));
    append(result, payload);
    return result;
}

Bytes block(std::uint8_t type, std::uint32_t size, const Bytes& data) {
    Bytes result{type};
    u32(result, size);
    append(result, data);
    return result;
}

// Two tracks, the first of which has a loop, and a sampled effect.
Bytes sound_seed(bool packed) {
    const Bytes notes{2, 0x31, 0, 0xc2, 1, 0, 0xb2, 7, 127, 0, 0x0a, 64, 0,
                      0x92, 60, 100, 5, 60, 0, 0, 0xe2, 0, 70, 0xf8, 3, 0xfc};
    const Bytes orders{15, 0, 0, 0xcf, 0, 0, 0xbf, 7, 127, 0, 0x0a, 64, 4, 0xcf, 127, 0, 0xfc};
    Bytes samples{0xfe, 0};
    for (const unsigned value : {11025u, 6u, 0u, 6u}) {
        u16(samples, value);
    }
    append(samples, {0, 64, 128, 192, 255, 128});
    Bytes file;
    for (const bool sampled : {false, true}) {
        const auto& first = sampled ? samples : notes;
        const std::size_t tracks = sampled ? 1 : 2;
        const std::size_t start = 1 + 6 * tracks + 1 + 1;
        Bytes data{0x84, 0, 0};
        append(data, {0, 0});
        u16(data, static_cast<unsigned>(start));
        u16(data, static_cast<unsigned>(first.size()));
        if (!sampled) {
            append(data, {0, 0});
            u16(data, static_cast<unsigned>(start + first.size()));
            u16(data, static_cast<unsigned>(orders.size()));
        }
        append(data, {0xff, 0xff});
        append(data, first);
        if (!sampled) {
            append(data, orders);
        }
        Bytes sound{static_cast<std::uint8_t>(sampled ? 2 : 1), 0, 3,
                    static_cast<std::uint8_t>(sampled ? 0 : 3)};
        const auto size = static_cast<std::uint32_t>(data.size());
        append(sound, block(0, size, data));
        append(file, chunk("DAT", sound));
    }
    return packed ? block(3, 40, {0x10, 0xc6, 0x46, 0x00, 0x5a, 0x33, 0x91, 0x7f, 0x20, 0xee})
                  : chunk("SND", file, true);
}

Bytes level_seed(bool puzzle, unsigned version) {
    Bytes data;
    u16(data, 0xaced);
    u16(data, version);
    if (puzzle) {
        append(data, {'T', 0, 'O', 0});
        u32(data, 0);
    } else if (version >= 0x0104) {
        data.push_back(0);
    }
    u32(data, 67 | (272u << 16));
    if (puzzle) {
        u32(data, 0);
    }
    for (const unsigned value : {1000u, 1u, 1u, 0u}) {
        u16(data, value);
    }
    data.resize(data.size() + 200);
    return data;
}

struct SeedPart {
    unsigned type, flags1, flags2, state, width, height;
    int x, y;
    unsigned flags3 = 0;
    unsigned activity = 0;
};

// Balls, a cage driving a conveyor, a trampoline, a seesaw lifting a bucket through
// a pulley, a glove, and a bin; then, on demand, most of the other parts at work.
Bytes machine_seed(bool everything = false) {
    std::vector<SeedPart> fixed{
        {6, 0xe400, 0x801, 0, 48, 32, 40, 200},  {5, 0xe000, 0x81, 28, 96, 16, 120, 200},
        {39, 0xe000, 0x1000, 0, 48, 28, 230, 300}, {2, 0xe600, 0x90, 1, 32, 32, 300, 250},
        {1, 0xe040, 0x180, 0, 240, 16, 40, 320}, {47, 0xe600, 0, 2, 32, 32, 280, 100},
        {3, 0xe400, 0xc, 0, 80, 36, 420, 200}, {8, 0xe000, 0, 0, 0, 0, -1, -1},
        {7, 0xe000, 4, 0, 16, 16, 420, 40}, {10, 0xe000, 0, 0, 0, 0, -1, -1},
        {35, 0xe400, 0, 0, 48, 31, 160, 80}};
    std::vector<SeedPart> moving{{0, 0x9000, 0, 0, 32, 32, 45, 160},
                                       {28, 0x9000, 0, 0, 15, 15, 150, 180},
                                       {9, 0x9000, 0, 0, 32, 32, 236, 200},
                                       {4, 0x9000, 0, 0, 32, 48, 330, 300},
                                       {43, 0x9000, 0, 0, 24, 23, 470, 150},
                                       {17, 0x9020, 4, 0, 40, 48, 360, 120}};
    std::vector<SeedPart> bin{{8, 0x4800, 0, 0, 0, 0, -1, -1},
                                    {10, 0x4800, 0, 0, 0, 0, -1, -1},
                                    {7, 0x4800, 4, 0, 16, 16, -1, -1},
                                    {35, 0x4c00, 0, 0, 48, 31, -1, -1},
                                    {6, 0x4c00, 0x801, 0, 48, 32, -1, -1},
                                    {2, 0x4e00, 0x80, 1, 32, 32, -1, -1},
                                    {1, 0x4840, 0x180, 0, 32, 16, -1, -1},
                                    {44, 0x0800, 0, 0, 15, 15, -1, -1}};
    if (everything) {
        fixed.insert(fixed.end(),
                     {{13, 0xe400, 0x801, 0, 32, 32, 20, 40, 0, 1},   {14, 0xe000, 1, 0, 35, 35, 60, 40, 0, 1},
                      {14, 0xe000, 1, 0, 35, 35, 92, 40},             {15, 0xe000, 0, 0, 48, 48, 140, 40},
                      {16, 0xe400, 0, 0, 64, 48, 180, 60, 0, 1},      {18, 0xe400, 0, 0, 64, 52, 20, 260, 4, 1},
                      {21, 0xe200, 0, 4, 48, 32, 200, 20, 2, 1},      {22, 0xe400, 0, 0, 135, 47, 60, 270, 0, 1},
                      {23, 0xe200, 4, 0, 16, 16, 260, 20},            {24, 0xe400, 0, 0, 32, 32, 246, 24, 1, 1},
                      {25, 0xe400, 0, 0, 32, 16, 300, 60, 0, 1},      {26, 0xe000, 1, 0, 72, 32, 340, 60, 2, 1},
                      {27, 0xe400, 4, 0, 64, 31, 60, 90, 0, 1},       {29, 0xe200, 4, 0, 32, 32, 330, 60, 0, 1},
                      {30, 0xe400, 0, 0, 16, 37, 364, 60},            {31, 0xe400, 5, 0, 92, 79, 470, 60, 0, 1},
                      {34, 0xe000, 0, 0, 41, 73, 500, 280},           {37, 0xe400, 0, 0, 40, 32, 440, 90, 0, 1},
                      {38, 0xe000, 0, 0, 72, 32, 340, 20, 2},         {40, 0xe400, 1, 0, 40, 48, 270, 40},
                      {48, 0xe040, 0x180, 0, 128, 16, 120, 140},      {50, 0xe400, 1, 0, 56, 47, 340, 24, 1, 1},
                      {56, 0xe000, 0, 0, 255, 182, 300, 180}});
        moving.insert(moving.begin(),
                      {{11, 0x9000, 4, 0, 48, 64, 450, 200},  {12, 0x9400, 0, 0, 40, 39, 200, 270},
                       {19, 0x9400, 0, 0, 48, 28, 130, 110, 4, 1}, {20, 0x9000, 0, 0, 40, 7, 90, 160},
                       {32, 0x9000, 0, 0, 39, 33, 250, 270},  {33, 0x9000, 4, 0, 37, 39, 400, 240},
                       {36, 0x9000, 0, 0, 16, 52, 390, 60, 4}, {41, 0x9000, 0, 0, 32, 32, 140, 120},
                       {42, 0x9400, 0, 0, 24, 11, 260, 300},  {45, 0x9000, 0, 0, 32, 32, 330, 140, 4, 1},
                       {55, 0x9000, 0, 0, 96, 16, 400, 300},  {57, 0x9000, 4, 0, 32, 16, 420, 300}});
        bin.insert(bin.end(), {{24, 0x4c00, 0, 0, 32, 32, -1, -1, 1}, {50, 0x4c00, 1, 0, 56, 47, -1, -1, 1},
                               {21, 0x4a00, 0, 0, 48, 32, -1, -1, 2}, {31, 0x4c00, 5, 0, 92, 79, -1, -1}});
    }
    Bytes data;
    for (const unsigned value : {0xacedu, 0x0102u}) {
        u16(data, value);
    }
    append(data, {'T', 0, 'O', 0});
    u32(data, 0);
    u32(data, 67 | (272u << 16));
    u32(data, 0);
    u16(data, 1000);
    for (const auto* parts : {&fixed, &moving, &bin}) {
        u16(data, static_cast<unsigned>(parts->size()));
    }
    for (const auto* parts : {&fixed, &moving, &bin}) {
        for (const auto& part : *parts) {
            for (const unsigned value : {part.type, part.flags1, part.flags2,
                                         part.flags3 | (parts == &moving ? 8u : 0u), part.state,
                                         part.activity, part.width,
                                         part.height, part.width, part.height,
                                         static_cast<unsigned>(part.x) & 0xffff,
                                         static_cast<unsigned>(part.y) & 0xffff, 0u}) {
                u16(data, value);
            }
            const bool linked = part.type == 8 && parts == &fixed;
            u16(data, linked ? 1 : 0);
            append(data, {30, 4});
            u16(data, 12);
            if (linked) {
                u32(data, 0 | (1u << 16));
            }
            // The rope goes from the seesaw (6) to the bucket, last moving part.
            const auto last = static_cast<unsigned>(fixed.size() + moving.size() - 1);
            const bool tied = part.type == 10 && parts == &fixed;
            u16(data, tied ? 1 : 0);
            append(data, {5, 27});
            if (tied) {
                u16(data, 6);
                u16(data, last);
                append(data, {1, 0});
            }
            u16(data, 0);
            append(data, {73, 3});
            const bool on_pulley = part.type == 7 && parts == &fixed;
            u16(data, on_pulley ? last : 0xffff);
            u16(data, on_pulley ? 6 : part.type == 3 ? 8 : 0xffff);
            u32(data, 0xffffffff); // Plugs.
            if (part.type == 7) {
                u16(data, on_pulley ? 9 : 0xffff);
            }
        }
    }
    return data;
}

std::vector<Bytes> synthetic_seeds() {
    Bytes inf;
    for (const unsigned value : {2u, 4u, 2u, 2u, 1u}) {
        u16(inf, value);
    }
    const Bytes stream{0x10, 0x82, 0x05, 0xc2, 0x12, 0x02, 0x01, 0x41, 0x40};
    Bytes scn = stream;
    append(scn, {0x00, 0x82, 0x03, 0x40});
    Bytes offsets;
    u32(offsets, 0);
    u32(offsets, static_cast<std::uint32_t>(stream.size()));
    Bytes scn_bmp = chunk("INF", inf);
    append(scn_bmp, chunk("SCN", scn));
    append(scn_bmp, chunk("OFF", offsets));

    Bytes bin_bmp = chunk("INF", inf);
    append(bin_bmp, chunk("BIN", block(1, 5, {0x83, 0x12, 0x02, 0x34, 0x56})));

    Bytes dim;
    u16(dim, 8);
    u16(dim, 2);
    // LZW: 'a', 'b', 257, 259 then a clear and 'z'.
    const Bytes lzw{0x61, 0xc4, 0x04, 0x1c, 0x08, 0x10, 0x00, 0x00, 0x00, 0x7a, 0x00};
    Bytes scr = chunk("DIM", dim);
    append(scr, chunk("BIN", block(2, 8, lzw)));

    Bytes font{0xff, 8, 2, 1, 'A', 2};
    const Bytes body{0, 0, 2, 0, 3, 8, 0xa0, 0x40, 0x81, 0x18};
    u16(font, static_cast<unsigned>(body.size()));
    append(font, block(0, static_cast<std::uint32_t>(body.size()), body));

    return {
        chunk("BMP", scn_bmp, true),
        chunk("BMP", bin_bmp, true),
        chunk("SCR", scr, true),
        chunk("FNT", font),
        chunk("PAL", chunk("VGA", Bytes(768, 0x15)), true),
        level_seed(false, 0x0100),
        level_seed(false, 0x0102),
        level_seed(false, 0x0105),
        level_seed(true, 0x0102),
        machine_seed(),
        machine_seed(true),
        block(1, 5, {0x83, 0x12, 0x02, 0x34, 0x56}),
        block(2, 8, lzw),
        sound_seed(false),
        sound_seed(true),
    };
}

Bytes mutate(Bytes data, std::mt19937& random) {
    const auto below = [&random](std::size_t limit) {
        return static_cast<std::size_t>(random()) % limit;
    };
    static constexpr std::uint8_t edges[] = {0x00, 0x01, 0x3f, 0x40, 0x7f, 0x80, 0xc0, 0xff};
    for (std::size_t count = 1 + below(4); count != 0 && !data.empty(); --count) {
        // Headers decide sizes and counts, so half of the edits target them.
        const std::size_t range = below(2) == 0 ? std::min<std::size_t>(data.size(), 64) : data.size();
        const std::size_t position = below(range);
        const auto at = data.begin() + static_cast<std::ptrdiff_t>(position);
        switch (below(6)) {
        case 0: *at = static_cast<std::uint8_t>(*at ^ (1u << below(8))); break;
        case 1: *at = static_cast<std::uint8_t>(random()); break;
        case 2: *at = edges[below(std::size(edges))]; break;
        case 3: data.resize(position); break;
        case 4: data.insert(at, static_cast<std::uint8_t>(random())); break;
        default: data.erase(at); break;
        }
    }
    return data;
}

struct Totals {
    std::size_t accepted = 0;
    std::size_t rejected = 0;
};

template <typename Function>
void attempt(Totals& totals, Function function) {
    try {
        function();
        ++totals.accepted;
    } catch (const tim::FormatError&) {
        ++totals.rejected;
    }
}

// A few moves of a player, then a few steps of the machine.
void play(const tim::Level& level) {
    // Any goal must cope with a machine that is not made for it.
    const auto parts = level.static_parts.size() + level.moving_parts.size();
    tim::Puzzle puzzle(level, static_cast<int>(1 + (parts + level.gravity + level.music_track) % 87));
    std::int16_t x = 40;
    for (std::size_t i = 0; i < 6; ++i, x = static_cast<std::int16_t>(x + 80)) {
        if (!puzzle.take_from_bin(i % (puzzle.bin().size() + 1))) {
            puzzle.pick_up({x, 100});
        }
        puzzle.flip_held(i % 2 == 0);
        puzzle.resize_held(1, -1);
        puzzle.drop({x, 200});
        puzzle.drop({static_cast<std::int16_t>(x + 60), 120});
        puzzle.return_to_bin();
    }
    puzzle.run();
    for (int i = 0; i < 60; ++i) {
        puzzle.step();
    }
    const auto& bodies = puzzle.simulation().bodies();
    for (std::size_t index = 0; index < bodies.size(); ++index) {
        const auto& body = bodies[index];
        body.drawn();
        if (body.ends[0] != tim::no_body) {
            tim::belt_lines(bodies.at(body.ends[0]), bodies.at(body.ends[1]));
        }
        tim::rope_lines(puzzle.simulation(), index);
    }
    puzzle.stop();
}

void listen(tim::SoundBank bank) {
    bank.patches.data.assign(
        tim::FmPatches::count * tim::FmPatches::patch_size + tim::FmPatches::drum_count, 60);
    tim::SoundPlayer player(std::move(bank));
    for (std::uint16_t id = 0; id < 4; ++id) {
        player.play(id);
    }
    std::array<std::int16_t, 50> samples{};
    player.render(samples, 8000);
    for (int i = 0; i < 400; ++i) { // Without computing the sound.
        player.tick();
    }
    player.stop(1);
    player.set_volume(0);
    player.render(samples, 8000);
}

void run_parsers(const Bytes& data, Totals& totals) {
    attempt(totals, [&] { listen({tim::decode_sounds(data), {}}); });
    attempt(totals, [&] { tim::decode_fm_patches(data); });
    attempt(totals, [&] { tim::parse_chunks(data); });
    attempt(totals, [&] {
        const auto set = tim::decode_bmp(data, pixel_limit);
        tim::Part part;
        part.size = {32, 16};
        for (std::uint16_t type = 0; type < 60; ++type) {
            part.part_type = type;
            part.state1 = static_cast<std::int16_t>(type % 7);
            for (const std::uint16_t flags : {0x0000, 0x0040, 0x1030}) {
                part.flags1 = part.flags2 = flags;
                tim::place_part_sprites(part, set);
            }
        }
    });
    attempt(totals, [&] { tim::decode_scr(data, pixel_limit); });
    attempt(totals, [&] { tim::decode_scn(data, 16, 16, pixel_limit); });
    attempt(totals, [&] { tim::parse_font(data).text_width("ABC"); });
    attempt(totals, [&] { tim::parse_vga_palette(data); });
    attempt(totals, [&] { tim::decompress_block(data, pixel_limit); });
    attempt(totals, [&] { tim::decode_lzw(data, 512); });
    attempt(totals, [&] { play(tim::Level::parse(data, tim::LevelMode::Freeform)); });
    attempt(totals, [&] { play(tim::Level::parse(data, tim::LevelMode::Puzzle)); });
}

void write(const std::filesystem::path& path, const Bytes& data) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(reinterpret_cast<const char*>(data.data()),
                 static_cast<std::streamsize>(data.size()));
    if (!output) {
        throw std::runtime_error("cannot write " + path.string());
    }
}

struct TemporaryDirectory {
    std::filesystem::path path;
    explicit TemporaryDirectory(unsigned seed) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() /
               ("tim-fuzz-" + std::to_string(seed) + "-" + std::to_string(stamp));
        if (!std::filesystem::create_directory(path)) {
            throw std::runtime_error("temporary directory already exists");
        }
    }
    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

void fuzz_archive(std::size_t iterations, unsigned seed, std::mt19937& random, Totals& totals) {
    const TemporaryDirectory directory(seed);
    const tim::ResourceHashIndexes indexes{0, 1, 5, 7};
    const auto fixed_name = [](std::string_view name) {
        Bytes result(name.begin(), name.end());
        result.resize(13);
        return result;
    };
    Bytes archive;
    Bytes map{0, 1, 5, 7};
    u16(map, 1);
    append(map, fixed_name("RESOURCE.001"));
    u16(map, 2);
    for (const std::string_view name : {"PART0.BMP", "TIM.PAL"}) {
        u32(map, tim::tim_hash_filename(indexes, name));
        u32(map, static_cast<std::uint32_t>(archive.size()));
        append(archive, fixed_name(name));
        u32(archive, 4);
        append(archive, {1, 2, 3, 4});
    }
    const auto map_path = directory.path / "RESOURCE.MAP";
    const auto archive_path = directory.path / "RESOURCE.001";
    const auto open_all = [&] {
        const auto opened = tim::ResourceArchive::open(directory.path);
        for (const auto& entry : opened.entries()) {
            opened.read(entry);
        }
    };
    write(map_path, map);
    write(archive_path, archive);
    open_all(); // The unmodified seed must be valid, or this fuzzes nothing.
    for (std::size_t i = 0; i < iterations; ++i) {
        const bool change_map = i % 2 == 0;
        write(map_path, change_map ? mutate(map, random) : map);
        write(archive_path, change_map ? archive : mutate(archive, random));
        attempt(totals, open_all);
    }
}

} // namespace

int main(int argc, char** argv) {
    std::size_t iterations = 2000;
    unsigned seed = 1;
    std::string data_directory;
    try {
        for (int i = 1; i < argc; i += 2) {
            const std::string_view option = argv[i];
            if (i + 1 >= argc) {
                throw std::invalid_argument("missing value");
            }
            if (option == "--iterations") {
                iterations = std::stoul(argv[i + 1]);
            } else if (option == "--seed") {
                seed = static_cast<unsigned>(std::stoul(argv[i + 1]));
            } else if (option == "--data") {
                data_directory = argv[i + 1];
            } else {
                throw std::invalid_argument("unknown option");
            }
        }

        auto seeds = synthetic_seeds();
        if (!data_directory.empty()) {
            const auto archive = tim::ResourceArchive::open(data_directory);
            for (const auto& entry : archive.entries()) {
                seeds.push_back(archive.read(entry));
            }
        }
        for (const bool everything : {false, true}) {
            const auto machine =
                tim::Level::parse(machine_seed(everything), tim::LevelMode::Puzzle);
            if (!machine.trailing_bytes.empty() || !tim::Puzzle(machine, 6).is_complete() ||
                tim::Simulation(machine).bodies().at(9).rope.pulleys.size() != 1) {
                throw std::runtime_error("the synthetic machine is not valid");
            }
        }
        std::mt19937 random(seed);
        Totals totals;
        for (const auto& original : seeds) {
            run_parsers(original, totals);
            for (std::size_t i = 0; i < iterations; ++i) {
                run_parsers(mutate(original, random), totals);
            }
        }
        // Rewrites small files each time, hence the smaller share.
        fuzz_archive(std::min<std::size_t>(iterations / 10, 500), seed, random, totals);
        std::cout << "seed=" << seed << " inputs=" << seeds.size() * (iterations + 1)
                  << " accepted=" << totals.accepted << " rejected=" << totals.rejected << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED seed=" << seed << ": " << error.what() << '\n';
        return 1;
    }
}
