#pragma once

#include "fm_chip.h"
#include "sound_bank.h"

#include <array>
#include <cstdint>

namespace tim {

// The AdLib driver of the original (chunk ADL of SX.OVL): shares the nine voices of
// the chip between sixteen MIDI channels. The addresses in the source are its own.
class FmDriver {
public:
    static constexpr int channel_count = 16;
    static constexpr int voice_count = FmChip::channel_count;
    static constexpr int maximum_volume = 15;

    enum class Control : std::uint8_t {
        Volume = 0x07,
        Hold = 0x40,
        Voices = 0x4b, // Voices kept for a channel.
        NotesOff = 0x7b,
    };

    explicit FmDriver(FmPatches patches);

    void note_on(int channel, int note, int velocity);
    void note_off(int channel, int note);
    void control(int channel, Control control, int value);
    void set_program(int channel, int program);
    void bend(int channel, int value); // 0 to 16383; 8192 leaves the notes alone.
    void set_volume(int volume);

    int next_sample() { return chip_.next_sample(); }

private:
    static constexpr int none = -1;

    struct MidiChannel {
        int program = 0;
        int volume = 63;
        int bend = 0x2000;
        bool hold = false;
        int kept = 0;    // Voices reserved,
        int missing = 0; // and those still wanted.
        int playing = 0;
    };

    struct Voice {
        int channel = none; // Of the last note.
        int note = none;
        int velocity = 0;
        int patch = none;
        bool held = false; // Released, but its channel holds its notes.
        int owner = none;  // Channel which reserves this voice.
        bool additive = false;
        // Of the modulator, then of the carrier.
        std::array<int, 2> loudness{};
        std::array<int, 2> level_scaling{};
    };

    MidiChannel& channel_at(int index) { return channels_[static_cast<std::size_t>(index)]; }
    Voice& voice_at(int index) { return voices_[static_cast<std::size_t>(index)]; }

    int find_voice(int channel);
    void start(int voice, int note, int velocity);
    void stop(int voice);
    void touch(int voice);
    void play(int voice, int note, bool key);
    void write_levels(int voice, int velocity_volume);
    void load_patch(int voice, int patch);
    void load_operator(int voice, int index, ByteSpan values, int waveform);
    void refresh(int channel);

    void set_kept_voices(int channel, int count);
    void keep_voices(int channel, int count);
    void give_voices(int channel, int count);
    void share_free_voices();

    void write(int address, int value) {
        chip_.write(static_cast<std::uint8_t>(address), static_cast<std::uint8_t>(value));
    }

    FmPatches patches_;
    FmChip chip_;
    int volume_ = maximum_volume;
    std::array<MidiChannel, channel_count> channels_;
    std::array<Voice, voice_count> voices_;
    std::array<int, voice_count> oldest_first_{};
};

} // namespace tim
