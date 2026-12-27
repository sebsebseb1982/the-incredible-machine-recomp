#include "fm_driver.h"

#include <algorithm>
#include <cstdlib>
#include <numeric>
#include <utility>

namespace tim {
namespace {

constexpr int lowest_note = 12;
constexpr int highest_note = 107;
constexpr int drum_channel = 9;
constexpr int lowest_drum = 27;
constexpr int highest_drum = 88;
constexpr int first_drum_patch = 128;
constexpr int quarter_tones = 48; // Per octave.
constexpr int loudest = 63;

// Frequency numbers, by quarters of a semitone (ADL:003D).
constexpr std::array<int, quarter_tones> frequencies{
    343, 348, 353, 358, 363, 369, 374, 379, 385, 390, 396, 402, 408, 414, 420, 426,
    432, 438, 445, 451, 458, 464, 471, 478, 485, 492, 499, 506, 514, 521, 529, 536,
    544, 552, 560, 568, 577, 585, 594, 602, 611, 620, 629, 638, 647, 656, 666, 676};

// Velocities (ADL:009D), then levels of the chip (ADL:00DD).
constexpr std::array<int, 64> velocities{
    0,  12, 13, 14, 15, 17, 18, 19, 20, 22, 23, 24, 26, 27, 28, 29, 31, 32, 33, 34, 35, 36,
    37, 38, 39, 40, 41, 42, 43, 45, 45, 46, 47, 48, 49, 50, 50, 51, 52, 52, 53, 54, 54, 55,
    56, 56, 57, 58, 59, 59, 59, 60, 60, 60, 61, 61, 61, 62, 62, 62, 62, 63, 63, 63};
constexpr std::array<int, 64> levels{
    0,  20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 33, 34, 35, 36, 37, 38, 39,
    40, 41, 42, 43, 44, 45, 46, 47, 47, 48, 49, 50, 50, 51, 52, 52, 53, 54, 54, 55, 56, 56,
    57, 57, 58, 58, 59, 59, 59, 60, 60, 60, 61, 61, 61, 62, 62, 62, 62, 63, 63, 63};

// Address of the modulator (0) or carrier (1) of a voice.
int operator_address(int voice, int index) {
    return 8 * (voice / 3) + voice % 3 + 3 * index;
}

} // namespace

FmDriver::FmDriver(FmPatches patches) : patches_(std::move(patches)) {
    std::iota(oldest_first_.begin(), oldest_first_.end(), 0);
    write(0x01, 0x20); // Allows the four waveforms.
}

void FmDriver::note_off(int channel, int note) { // ADL:1952
    for (int i = 0; i < voice_count; ++i) {
        auto& voice = voice_at(i);
        if (voice.channel == channel && voice.note == note) {
            if (channel_at(channel).hold) {
                voice.held = true;
            } else {
                stop(i);
            }
        }
    }
}

void FmDriver::note_on(int channel, int note, int velocity) { // ADL:1988
    if (velocity == 0) {
        note_off(channel, note);
        return;
    }
    if (note < lowest_note || note > highest_note) {
        return;
    }
    for (int i = 0; i < voice_count; ++i) {
        if (voice_at(i).channel == channel && voice_at(i).note == note) {
            stop(i);
            start(i, note, velocity / 2);
            return;
        }
    }
    if (const int voice = find_voice(channel); voice != none) {
        start(voice, note, velocity / 2);
    }
}

void FmDriver::control(int channel, Control control, int value) { // ADL:19CF
    switch (control) {
    case Control::Volume:
        channel_at(channel).volume = value / 2;
        refresh(channel);
        break;
    case Control::Hold:
        channel_at(channel).hold = value != 0;
        for (int i = 0; value == 0 && i < voice_count; ++i) {
            if (voice_at(i).channel == channel && voice_at(i).held) {
                stop(i);
            }
        }
        break;
    case Control::Voices:
        set_kept_voices(channel, value);
        break;
    case Control::NotesOff:
        for (int i = 0; i < voice_count; ++i) {
            if (voice_at(i).channel == channel && voice_at(i).note != none) {
                stop(i);
            }
        }
        break;
    }
}

void FmDriver::set_program(int channel, int program) {
    channel_at(channel).program = program;
}

void FmDriver::bend(int channel, int value) {
    channel_at(channel).bend = value;
    refresh(channel);
}

void FmDriver::set_volume(int volume) {
    volume_ = std::clamp(volume, 0, maximum_volume);
    for (int channel = 0; channel < channel_count; ++channel) {
        refresh(channel);
    }
}

void FmDriver::refresh(int channel) {
    for (int i = 0; i < voice_count; ++i) {
        if (voice_at(i).channel == channel && voice_at(i).note != none) {
            play(i, voice_at(i).note, true);
        }
    }
}

// A free voice, else the oldest one of the channel which exceeds the most the voices
// it keeps, else the oldest one of this channel (ADL:1AD4).
int FmDriver::find_voice(int channel) {
    for (const int i : oldest_first_) {
        if (voice_at(i).note == none) {
            voice_at(i).channel = channel;
            return i;
        }
    }
    int source = channel;
    int most = 0;
    for (int i = 0; i < channel_count; ++i) {
        const int excess = channel_at(i).playing - channel_at(i).kept;
        if (excess > most) {
            most = excess;
            source = i;
        }
    }
    for (const int i : oldest_first_) {
        if (voice_at(i).channel == source) {
            stop(i);
            voice_at(i).channel = channel;
            return i;
        }
    }
    return none;
}

void FmDriver::start(int index, int note, int velocity) { // ADL:1D45
    auto& voice = voice_at(index);
    auto& channel = channel_at(voice.channel);
    ++channel.playing;
    touch(index);
    const int patch = voice.channel == drum_channel
                          ? first_drum_patch + std::clamp(note, lowest_drum, highest_drum) -
                                lowest_drum
                          : channel.program;
    if (patch != voice.patch) {
        voice.patch = patch;
        load_patch(index, patch);
    }
    voice.velocity = velocity;
    play(index, note, true);
}

void FmDriver::stop(int index) { // ADL:1DC4
    auto& voice = voice_at(index);
    voice.held = false;
    play(index, voice.note, false);
    voice.note = none;
    touch(index);
    --channel_at(voice.channel).playing;
}

void FmDriver::touch(int voice) {
    const auto place = std::ranges::find(oldest_first_, voice);
    std::rotate(place, place + 1, oldest_first_.end());
}

void FmDriver::play(int index, int note, bool key) { // ADL:1E23
    auto& voice = voice_at(index);
    const auto& channel = channel_at(voice.channel);
    voice.note = note;
    if (voice.patch >= first_drum_patch) {
        note = patches_.drum_note(
            static_cast<std::size_t>(std::clamp(note, lowest_drum, highest_drum) - lowest_drum));
    }
    // The bend covers twelve semitones, by quarters (ADL:1EEE).
    constexpr int bend_step = 171;
    constexpr int highest = 4 * 127;
    const int bend = (channel.bend - 0x2000) / bend_step;
    int pitch = 4 * note + bend;
    if (pitch < 0 || pitch > highest) {
        pitch = highest;
    }
    const int octave = std::max(pitch / quarter_tones - 1, 0);
    const int frequency = frequencies[static_cast<std::size_t>(pitch % quarter_tones)];
    write(0xa0 + index, frequency & 0xff);

    const int velocity = velocities[static_cast<std::size_t>(voice.velocity)];
    int loudness = (channel.volume + 1) * (velocity + 1) / 64;
    loudness = loudness * (volume_ + 1) / 16;
    write_levels(index, std::max(loudness - 1, 0));

    write(0xb0 + index, (key ? 0x20 : 0) | octave << 2 | frequency >> 8);
}

void FmDriver::write_levels(int index, int loudness) { // ADL:1F45
    const auto& voice = voice_at(index);
    const int level = levels[static_cast<std::size_t>(loudness)];
    // The level of the modulator is a matter of tone, unless it is heard too.
    for (const int i : {1, 0}) {
        if (i == 1 || voice.additive) {
            const auto slot = static_cast<std::size_t>(i);
            write(0x40 + operator_address(index, i),
                  voice.level_scaling[slot] << 6 |
                      (loudest - level * voice.loudness[slot] / loudest));
        }
    }
}

// Thirteen values for the modulator, thirteen for the carrier and two waveforms
// (ADL:1FE1).
void FmDriver::load_patch(int index, int patch) {
    auto& voice = voice_at(index);
    const auto data = patches_.patch(static_cast<std::size_t>(patch));
    voice.additive = data[12] == 0;
    for (const int i : {0, 1}) {
        const auto slot = static_cast<std::size_t>(i);
        const auto values = data.subspan(13 * slot, 13);
        voice.level_scaling[slot] = values[0] & 3;
        voice.loudness[slot] = loudest - (values[8] & loudest);
        load_operator(index, i, values, data[26 + slot]);
    }
}

void FmDriver::load_operator(int voice, int index, ByteSpan values, int waveform) { // ADL:2152
    const int address = operator_address(voice, index);
    write(0x40 + address, values[0] << 6 | (values[8] & loudest));
    if (index == 0) {
        write(0xc0 + voice, (values[2] << 1 | (values[12] == 0 ? 1 : 0)) & 0x0f);
    }
    write(0x60 + address, values[3] << 4 | (values[6] & 0x0f));
    write(0x80 + address, values[4] << 4 | (values[7] & 0x0f));
    write(0x20 + address, (values[9] != 0 ? 0x80 : 0) | (values[10] != 0 ? 0x40 : 0) |
                              (values[5] != 0 ? 0x20 : 0) | (values[11] != 0 ? 0x10 : 0) |
                              (values[1] & 0x0f));
    write(0xe0 + address, waveform & 3);
}

void FmDriver::set_kept_voices(int index, int count) { // ADL:1B52
    const auto& channel = channel_at(index);
    const int current = channel.kept + channel.missing;
    if (current < count) {
        keep_voices(index, count - current);
    } else if (current > count) {
        give_voices(index, current - count);
        share_free_voices();
    }
}

void FmDriver::keep_voices(int index, int count) { // ADL:1BEC
    auto& channel = channel_at(index);
    for (int i = 0; i < voice_count && count > 0; ++i) {
        if (voice_at(i).owner == none) {
            if (voice_at(i).note != none) {
                stop(i);
            }
            voice_at(i).owner = index;
            ++channel.kept;
            --count;
        }
    }
    channel.missing += count;
}

void FmDriver::give_voices(int index, int count) { // ADL:1C30
    auto& channel = channel_at(index);
    const int never_given = std::min(channel.missing, count);
    channel.missing -= never_given;
    count -= never_given;
    for (const bool silent : {true, false}) { // Those which play come last.
        for (int i = 0; i < voice_count && count > 0; ++i) {
            auto& voice = voice_at(i);
            if (voice.owner != index || (silent && voice.note != none)) {
                continue;
            }
            if (voice.note != none) {
                stop(i);
            }
            voice.owner = none;
            --channel.kept;
            --count;
        }
    }
}

void FmDriver::share_free_voices() { // ADL:1B92
    auto free = static_cast<int>(
        std::ranges::count_if(voices_, [](const Voice& voice) { return voice.owner == none; }));
    for (int i = 0; i < channel_count && free > 0; ++i) {
        const int given = std::min(channel_at(i).missing, free);
        channel_at(i).missing -= given;
        free -= given;
        keep_voices(i, given);
    }
}

} // namespace tim
