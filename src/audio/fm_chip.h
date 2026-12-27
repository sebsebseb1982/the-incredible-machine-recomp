#pragma once

#include <array>
#include <cstdint>

namespace tim {

// The FM synthesizer of the AdLib card (Yamaha YM3812), driven through its registers.
// Its percussion mode, which the game never selects, is left out.
class FmChip {
public:
    static constexpr double sample_rate = 3579545.0 / 72;
    static constexpr int channel_count = 9;
    static constexpr int channel_peak = 4084;

    FmChip();

    void write(std::uint8_t address, std::uint8_t value);

    // Sum of the nine channels.
    int next_sample();

private:
    enum class Stage { Attack, Decay, Sustain, Release };

    struct Operator {
        // Registers.
        int multiple = 1; // In halves.
        bool tremolo = false;
        bool vibrato = false;
        bool sustained = false;
        bool scaled_rates = false;
        int level = 0;
        int level_scaling = 0;
        int attack = 0;
        int decay = 0;
        int sustain = 0;
        int release = 0;
        int waveform = 0;
        // State.
        Stage stage = Stage::Release;
        int attenuation = 511; // In steps of 0.1875 dB.
        std::uint32_t phase = 0;
        int output = 0;
        int previous_output = 0;
    };

    struct Channel {
        int frequency = 0;
        int octave = 0;
        bool key = false;
        int feedback = 0;
        bool additive = false;
        std::array<Operator, 2> operators; // Modulator, carrier.
    };

    int rate(const Channel& channel, const Operator& op, int value) const;
    void advance_envelope(const Channel& channel, Operator& op);
    void advance_phase(const Channel& channel, Operator& op) const;
    int synthesize(const Channel& channel, Operator& op, int modulation) const;

    std::array<Channel, channel_count> channels_;
    std::uint32_t time_ = 0; // In samples.
    int tremolo_ = 0;        // In steps of 0.1875 dB.
    int vibrato_position_ = 0;
    bool waveforms_ = false;
    bool deep_tremolo_ = false;
    bool deep_vibrato_ = false;
    bool keyboard_split_ = false;
};

} // namespace tim
