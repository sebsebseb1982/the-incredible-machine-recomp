// The synthesizer against the figures of its data sheet, its driver, and the sequencer
// with sounds made for the occasion. With the directory of the game as an argument,
// also plays every sound of TIM.SX.

#include "audio/fm_chip.h"
#include "audio/fm_driver.h"
#include "audio/sound_bank.h"
#include "audio/sound_player.h"
#include "core/resource.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using tim::Bytes;
using tim::FmChip;
using tim::FmDriver;
using tim::SoundPlayer;

#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            throw std::runtime_error(                                          \
                std::string("check failed: ") + #condition + " at line " +    \
                std::to_string(__LINE__));                                     \
        }                                                                      \
    } while (false)

bool near(double value, double expected, double tolerance) {
    if (std::abs(value - expected) <= tolerance) {
        return true;
    }
    std::cerr << "  " << value << " instead of " << expected << '\n';
    return false;
}

struct Measure {
    double frequency = 0;
    int peak = 0;
};

template <typename Source>
Measure measure(Source& source, double seconds) {
    Measure result;
    const int count = static_cast<int>(seconds * FmChip::sample_rate);
    int crossings = 0;
    int previous = 0;
    int first = 0;
    int last = 0;
    for (int i = 0; i < count; ++i) {
        const int value = source.next_sample();
        result.peak = std::max(result.peak, std::abs(value));
        if (previous < 0 && value >= 0) {
            (crossings++ == 0 ? first : last) = i;
        }
        previous = value;
    }
    if (crossings > 1) {
        result.frequency = (crossings - 1) * FmChip::sample_rate / (last - first);
    }
    return result;
}

// A lone carrier on the first channel, with a silent modulator.
FmChip sine_chip(int attack_decay, int sustain_release, int level = 0) {
    FmChip chip;
    chip.write(0x01, 0x20);
    chip.write(0x40, 0x3f);
    chip.write(0x23, 0x21);
    chip.write(0x43, static_cast<std::uint8_t>(level));
    chip.write(0x63, static_cast<std::uint8_t>(attack_decay));
    chip.write(0x83, static_cast<std::uint8_t>(sustain_release));
    chip.write(0xa0, 577 & 0xff);
    chip.write(0xb0, 0x20 | 4 << 2 | 577 >> 8);
    return chip;
}

double seconds_until(FmChip& chip, bool louder, int level) {
    constexpr int period = 128; // More than one period of the note.
    for (int i = 1; i < 4000; ++i) {
        int peak = 0;
        for (int k = 0; k < period; ++k) {
            peak = std::max(peak, std::abs(chip.next_sample()));
        }
        if (louder ? peak >= level : peak <= level) {
            return i * period / FmChip::sample_rate;
        }
    }
    return -1;
}

void test_chip() {
    // Frequency: F-number * 49716 / 2^(20 - block).
    auto chip = sine_chip(0xf0, 0x00);
    const auto loud = measure(chip, 1);
    CHECK(near(loud.frequency, 577 * FmChip::sample_rate / (1 << 16), 0.5));
    CHECK(near(loud.peak, FmChip::channel_peak, 2));
    // Total level: 0.75 dB per step.
    auto quieter = sine_chip(0xf0, 0x00, 8);
    CHECK(near(20 * std::log10(measure(quieter, 0.1).peak / double(loud.peak)), -6, 0.1));
    // Data sheet, for rates 4: attack in 353 ms, decay of 96 dB in 4.91 s. The octave
    // of this note adds two quarters of a rate, which makes it one and a half times
    // faster.
    auto attack = sine_chip(0x40, 0x00);
    CHECK(near(seconds_until(attack, true, FmChip::channel_peak - 20), 0.353 / 1.5, 0.03));
    auto decay = sine_chip(0xf4, 0xf4);
    CHECK(near(seconds_until(decay, false, FmChip::channel_peak / 100), 4.91 / 1.5 * 40 / 96,
               0.12));
    // The sustain level: 3 dB per step.
    auto sustain = sine_chip(0xff, 0x40);
    measure(sustain, 0.2);
    CHECK(near(20 * std::log10(measure(sustain, 0.1).peak / double(loud.peak)), -12, 0.2));
    // Released notes fade out.
    chip.write(0x83, 0x0f);
    chip.write(0xb0, 4 << 2 | 577 >> 8);
    measure(chip, 0.1);
    CHECK(measure(chip, 0.1).peak == 0);
}

// Every patch is a plain sine which lasts as long as its note, drums included.
tim::FmPatches sine_patches() {
    Bytes patch(tim::FmPatches::patch_size);
    patch[3] = 15;
    patch[8] = 63; // Silent modulator.
    patch[12] = 1; // Not mixed with the carrier.
    patch[13 + 1] = 1;
    patch[13 + 3] = 15;
    patch[13 + 5] = 1;
    patch[13 + 7] = 15;
    tim::FmPatches patches;
    for (std::size_t i = 0; i < tim::FmPatches::count; ++i) {
        patches.data.insert(patches.data.end(), patch.begin(), patch.end());
    }
    patches.data.resize(patches.data.size() + tim::FmPatches::drum_count, 45);
    return patches;
}

void test_driver() {
    FmDriver driver(sine_patches());
    CHECK(measure(driver, 0.01).peak == 0);
    driver.control(0, FmDriver::Control::Volume, 127);
    driver.note_on(0, 69, 127);
    const auto note = measure(driver, 1);
    CHECK(near(note.frequency, 440, 3));
    CHECK(near(note.peak, FmChip::channel_peak, 2));
    driver.bend(0, 0x2000 + 8 * 171); // Eight quarters of a semitone.
    CHECK(near(measure(driver, 1).frequency, 440 * std::exp2(2 / 12.0), 5));
    driver.bend(0, 0x2000);
    // The volume of the channel, then that of the card.
    driver.control(0, FmDriver::Control::Volume, 64);
    const int half = measure(driver, 0.1).peak;
    CHECK(half < note.peak && half > 0);
    driver.set_volume(5);
    CHECK(measure(driver, 0.1).peak < half);
    driver.set_volume(FmDriver::maximum_volume);
    // A held note outlives its key.
    driver.control(0, FmDriver::Control::Hold, 127);
    driver.note_off(0, 69);
    CHECK(measure(driver, 0.1).peak > 0);
    driver.control(0, FmDriver::Control::Hold, 0);
    measure(driver, 0.1);
    CHECK(measure(driver, 0.1).peak == 0);
    // Out of range notes are dropped, drums have a note of their own.
    driver.note_on(0, 11, 127);
    driver.note_on(0, 108, 127);
    CHECK(measure(driver, 0.1).peak == 0);
    driver.note_on(9, 30, 127);
    CHECK(near(measure(driver, 1).frequency, 110, 1));
    driver.control(9, FmDriver::Control::NotesOff, 0);
    // Ten notes for nine voices: the oldest one gives way, unless it is reserved.
    driver.control(1, FmDriver::Control::Voices, 1);
    driver.note_on(1, 33, 127);
    for (int note_number = 60; note_number < 70; ++note_number) {
        driver.note_on(2, note_number, 127);
    }
    for (int note_number = 60; note_number < 70; ++note_number) {
        driver.note_off(2, note_number);
    }
    measure(driver, 0.1);
    CHECK(near(measure(driver, 1).frequency, 55, 1));
}

// Notes of 10 ticks, on this channel.
tim::SoundTrack track(std::uint8_t channel, std::uint8_t priority, std::uint8_t note,
                      int note_count) {
    const auto status = [channel](int kind) { return static_cast<std::uint8_t>(kind | channel); };
    tim::SoundTrack result;
    result.channel = channel;
    result.priority = priority;
    result.voices = 1;
    result.data = {channel, 0x01, 0, status(0xc0), 0, 0, status(0xb0), 7, 127, 0, 10, 64, 0};
    for (int i = 0; i < note_count; ++i) {
        result.data.insert(result.data.end(), {status(0x90), note, 127, 10, note, 0, 0});
    }
    result.data.push_back(0xfc);
    return result;
}

tim::SoundBank make_bank() {
    tim::SoundBank bank;
    bank.patches = sine_patches();
    const auto add = [&bank](std::uint16_t id, bool music, bool loops,
                             std::vector<tim::SoundTrack> tracks) -> tim::SoundResource& {
        auto& sound = bank.sounds[id];
        sound = {static_cast<std::uint8_t>(music ? 3 : 7), music, loops, std::move(tracks), {}};
        return sound;
    };
    add(1, false, true, {track(1, 3, 69, 2)});
    add(5, false, false, {track(1, 3, 81, 1), track(2, 0, 57, 3)});
    auto& sampled = add(16, false, false, {track(1, 3, 69, 1)});
    sampled.sampled = {11025, Bytes(5512, 255)};
    add(18, false, false, {}).sampled = {11025, Bytes(5512, 0)};
    std::vector<tim::SoundTrack> tune;
    for (std::uint8_t channel = 1; channel < 10; ++channel) {
        tune.push_back(track(channel, static_cast<std::uint8_t>(channel - 1), 45, 4));
    }
    add(1001, true, true, tune);
    add(1002, true, true, {track(12, 0, 93, 1)});
    return bank;
}

struct Listener {
    SoundPlayer& player;

    int next_sample() {
        std::int16_t value = 0;
        player.render({&value, 1}, static_cast<int>(FmChip::sample_rate));
        return value;
    }
};

void test_player() {
    SoundPlayer player(make_bank());
    Listener listener{player};
    const double tick = 1 / SoundPlayer::ticks_per_second;
    CHECK(near(1 / tick, 59.17, 0.01));
    CHECK(measure(listener, 0.1).peak == 0);
    player.play(999); // Unknown.
    CHECK(!player.playing(999));

    // An effect ends by itself, a lasting one when asked to.
    player.play(5);
    CHECK(player.playing(5));
    measure(listener, 28 * tick);
    CHECK(player.playing(5));
    measure(listener, 6 * tick);
    CHECK(!player.playing(5));
    player.play(1);
    CHECK(near(measure(listener, 5).frequency, 440 * 20 / 21.0, 6)); // Silent for the last tick.
    CHECK(player.playing(1));
    player.stop(1);
    measure(listener, 0.1);
    CHECK(measure(listener, 0.1).peak == 0);

    // The second sampled effect replaces the first one.
    player.play(16);
    CHECK(measure(listener, 0.1).peak > 10000);
    player.play(18);
    measure(listener, 2 * tick);
    CHECK(player.playing(18) && !player.playing(16));
    measure(listener, 0.6);
    CHECK(!player.playing(18));

    // Another music replaces the first one; the effects have their own life.
    player.play(1001);
    player.play(1);
    measure(listener, 0.5);
    player.play(1002);
    CHECK(!player.playing(1001) && player.playing(1002) && player.playing(1));
    player.stop_effects();
    CHECK(!player.playing(1) && player.playing(1002));
    CHECK(near(measure(listener, 3).frequency, 1760 * 10 / 11.0, 20));
    // The volume.
    const int loud = measure(listener, 1).peak;
    player.set_volume(0);
    listener.next_sample(); // Already computed.
    CHECK(measure(listener, 1).peak < loud / 4);
    player.play(16);
    CHECK(!player.playing(16));
    player.stop_all();
    measure(listener, 0.1);
    CHECK(measure(listener, 0.1).peak == 0);
}

// The music starts again from its mark, not from its beginning.
void test_loop_mark() {
    auto bank = make_bank();
    auto& music = bank.sounds[1002];
    music.tracks = {track(1, 0, 57, 1), track(15, 0, 0, 0)};
    // An A3, then A4 from tick 10 to tick 30.
    auto& notes = music.tracks[0].data;
    notes.pop_back();
    notes.insert(notes.end(), {0x91, 69, 127, 20, 69, 0, 0, 0xfc});
    music.tracks[1].data = {15, 0x01, 0, 0xcf, 0, 0, 0xbf, 7, 127, 0, 10, 64, 11, 0xcf, 127, 0, 0xfc};
    SoundPlayer player(std::move(bank));
    Listener listener{player};
    player.play(1002);
    CHECK(near(measure(listener, 0.15).frequency, 220, 8));
    measure(listener, 0.1);
    CHECK(near(measure(listener, 3).frequency, 440, 20));
}

void test_data(const std::string& directory) {
    const auto archive = tim::ResourceArchive::open(directory);
    const auto bank = tim::load_sound_bank(archive);
    CHECK(bank.sounds.size() == 36);
    for (const auto& [id, sound] : bank.sounds) {
        CHECK(sound.music == (id > 1000));
        CHECK(!sound.tracks.empty() || !sound.sampled.samples.empty());
        CHECK(sound.sampled.samples.empty() == (id != 16 && id != 18 && id != 19 && id != 20));
        SoundPlayer player(bank);
        player.play(id);
        std::vector<std::int16_t> samples(8 * 48000);
        player.render(samples, 48000);
        CHECK(player.playing(id) == sound.loops);
        const auto clipped = std::ranges::count_if(
            samples, [](int value) { return value == 32767 || value == -32768; });
        double energy = 0;
        for (const double value : samples) {
            energy += value * value;
        }
        const double level = std::sqrt(energy / static_cast<double>(samples.size()));
        if (clipped > 480 || level < 50) {
            throw std::runtime_error("sound " + std::to_string(id) + ": level " +
                                     std::to_string(level) + ", clipped " +
                                     std::to_string(clipped));
        }
    }
    std::cout << "[PASS] " << bank.sounds.size() << " sounds of the game\n";
}

} // namespace

int main(int argc, char** argv) {
    try {
        test_chip();
        test_driver();
        test_player();
        test_loop_mark();
        std::cout << "[PASS] synthesizer, driver, sequencer\n";
        if (argc > 1) {
            test_data(argv[1]);
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "sound test failed: " << error.what() << '\n';
        return 1;
    }
}
