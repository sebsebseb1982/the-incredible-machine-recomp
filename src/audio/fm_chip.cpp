#include "fm_chip.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace tim {
namespace {

constexpr int silent = 511;
constexpr int sustain_steps = 16; // 3 dB.
constexpr int tremolo_length = 210;

// The two tables of the chip: the logarithm of a quarter of a sine, and the matching
// exponential, both in steps of 1/256 of an octave.
struct Tables {
    std::array<int, 256> log_sine{};
    std::array<int, 256> exponential{};

    Tables() {
        for (int i = 0; i < 256; ++i) {
            const auto index = static_cast<std::size_t>(i);
            const double sine = std::sin((i + 0.5) * std::numbers::pi / 512);
            log_sine[index] = static_cast<int>(std::lround(-256 * std::log2(sine)));
            exponential[index] =
                static_cast<int>(std::lround(1024 * std::exp2((255 - i) / 256.0)));
        }
    }
};

const Tables& tables() {
    static const Tables result;
    return result;
}

// Index of the operator of a register, from its low five bits: groups of six, whose
// first three are modulators and last three their carriers; -1 for the holes.
struct Slot {
    int channel = -1;
    int index = 0;
};

Slot slot_of(int address) {
    const int group = address / 8;
    const int position = address % 8;
    if (group > 2 || position > 5) {
        return {};
    }
    return {3 * group + position % 3, position / 3};
}

} // namespace

FmChip::FmChip() {
    tables();
}

void FmChip::write(std::uint8_t address, std::uint8_t value) {
    const int group = address & 0xe0;
    if (address < 0x20) {
        if (address == 0x01) {
            waveforms_ = (value & 0x20) != 0;
        } else if (address == 0x08) {
            keyboard_split_ = (value & 0x40) != 0;
        }
        return;
    }
    if (address == 0xbd) {
        deep_tremolo_ = (value & 0x80) != 0;
        deep_vibrato_ = (value & 0x40) != 0;
        return;
    }
    if (group == 0xa0 || group == 0xc0) {
        const int number = address & 0x0f;
        if (number >= channel_count || address >= 0xd0) {
            return;
        }
        auto& channel = channels_[static_cast<std::size_t>(number)];
        if (group == 0xc0) {
            channel.feedback = value >> 1 & 7;
            channel.additive = (value & 1) != 0;
        } else if (address < 0xb0) {
            channel.frequency = (channel.frequency & 0x300) | value;
        } else {
            channel.frequency = (channel.frequency & 0xff) | (value & 3) << 8;
            channel.octave = value >> 2 & 7;
            const bool key = (value & 0x20) != 0;
            if (key != channel.key) {
                channel.key = key;
                for (auto& op : channel.operators) {
                    op.stage = key ? Stage::Attack : Stage::Release;
                    if (key) {
                        op.phase = 0;
                    }
                }
            }
        }
        return;
    }
    const auto slot = slot_of(address & 0x1f);
    if (slot.channel < 0) {
        return;
    }
    auto& op = channels_[static_cast<std::size_t>(slot.channel)]
                   .operators[static_cast<std::size_t>(slot.index)];
    switch (group) {
    case 0x20: {
        constexpr std::array<int, 16> multiples{1,  2,  4,  6,  8,  10, 12, 14,
                                                16, 18, 20, 20, 24, 24, 30, 30};
        op.multiple = multiples[value & 0x0f];
        op.scaled_rates = (value & 0x10) != 0;
        op.sustained = (value & 0x20) != 0;
        op.vibrato = (value & 0x40) != 0;
        op.tremolo = (value & 0x80) != 0;
        break;
    }
    case 0x40:
        op.level = value & 0x3f;
        op.level_scaling = value >> 6;
        break;
    case 0x60:
        op.attack = value >> 4;
        op.decay = value & 0x0f;
        break;
    case 0x80:
        op.sustain = value >> 4;
        op.release = value & 0x0f;
        break;
    case 0xe0:
        op.waveform = value & 3;
        break;
    default:
        break;
    }
}

int FmChip::rate(const Channel& channel, const Operator& op, int value) const {
    if (value == 0) {
        return 0;
    }
    const int split = channel.frequency >> (keyboard_split_ ? 8 : 9) & 1;
    const int key = 2 * channel.octave + split;
    return std::min(4 * value + (op.scaled_rates ? key : key / 4), 63);
}

void FmChip::advance_envelope(const Channel& channel, Operator& op) {
    if (op.stage == Stage::Attack && op.attenuation == 0) {
        op.stage = Stage::Decay;
    }
    if (op.stage == Stage::Decay) {
        const int sustain = op.sustain == 15 ? 31 : op.sustain;
        if (op.attenuation >= sustain * sustain_steps) {
            op.stage = Stage::Sustain;
        }
    }
    int value = 0;
    switch (op.stage) {
    case Stage::Attack:
        value = op.attack;
        break;
    case Stage::Decay:
        value = op.decay;
        break;
    case Stage::Sustain:
        value = op.sustained ? 0 : op.release;
        break;
    case Stage::Release:
        value = op.release;
        break;
    }
    const int speed = rate(channel, op, value);
    if (speed < 4) {
        return;
    }
    // Each group of four rates is twice as fast as the one before: at first by moving
    // more often, then by longer steps.
    constexpr std::array<std::array<int, 8>, 4> patterns{{
        {0, 1, 0, 1, 0, 1, 0, 1},
        {0, 1, 0, 1, 1, 1, 0, 1},
        {0, 1, 1, 1, 0, 1, 1, 1},
        {0, 1, 1, 1, 1, 1, 1, 1},
    }};
    constexpr std::array<std::array<int, 4>, 4> doubled{{
        {0, 0, 0, 0},
        {0, 0, 0, 1},
        {0, 1, 0, 1},
        {0, 1, 1, 1},
    }};
    const auto fraction = static_cast<std::size_t>(speed % 4);
    const int group = speed / 4;
    int step = 0;
    if (group < 12) {
        const int shift = 12 - group;
        if ((time_ & ((1u << shift) - 1)) != 0) {
            return;
        }
        step = patterns[fraction][time_ >> shift & 7];
    } else if (group < 15) {
        step = 1 << (group - 12 + doubled[fraction][time_ & 3]);
    } else {
        step = 8;
    }
    if (op.stage == Stage::Attack) {
        op.attenuation =
            speed >= 60 ? 0 : std::max(op.attenuation + (~op.attenuation * step >> 3), 0);
    } else {
        op.attenuation = std::min(op.attenuation + step, silent);
    }
}

void FmChip::advance_phase(const Channel& channel, Operator& op) const {
    int frequency = channel.frequency;
    if (op.vibrato) {
        int range = frequency >> 7 & 7;
        if (vibrato_position_ % 4 == 0) {
            range = 0;
        } else if (vibrato_position_ % 2 != 0) {
            range >>= 1;
        }
        range >>= deep_vibrato_ ? 0 : 1;
        frequency += vibrato_position_ >= 4 ? -range : range;
    }
    const int base = frequency << channel.octave >> 1;
    op.phase += static_cast<std::uint32_t>(base * op.multiple >> 1);
}

int FmChip::synthesize(const Channel& channel, Operator& op, int modulation) const {
    // Louder low notes: attenuation by octave, for the high bits of the frequency.
    constexpr std::array<int, 16> scaling{0,  32, 40, 45, 48, 51, 53, 55,
                                          56, 58, 59, 60, 61, 62, 63, 64};
    constexpr std::array<int, 4> scaling_shift{8, 1, 2, 0};
    const int scaled = std::max(
        4 * scaling[static_cast<std::size_t>(channel.frequency >> 6)] - 32 * (8 - channel.octave),
        0);
    const int attenuation =
        std::min(op.attenuation + 4 * op.level +
                     (scaled >> scaling_shift[static_cast<std::size_t>(op.level_scaling)]) +
                     (op.tremolo ? tremolo_ : 0),
                 silent);

    const int phase = static_cast<int>(op.phase >> 9) + modulation;
    const bool second_half = (phase & 0x200) != 0;
    const bool second_quarter = (phase & 0x100) != 0;
    const int waveform = waveforms_ ? op.waveform : 0;
    op.previous_output = op.output;
    if (attenuation == silent || (waveform == 1 && second_half) || (waveform == 3 && second_quarter)) {
        return op.output = 0;
    }
    const auto index = static_cast<std::size_t>((second_quarter ? ~phase : phase) & 0xff);
    const int level = std::min(tables().log_sine[index] + 8 * attenuation, 0x1fff);
    const int size =
        2 * tables().exponential[static_cast<std::size_t>(level & 0xff)] >> (level >> 8);
    op.output = waveform == 0 && second_half ? ~size : size;
    return op.output;
}

int FmChip::next_sample() {
    ++time_;
    if (time_ % 64 == 0) {
        const auto position = static_cast<int>(time_ / 64 % tremolo_length);
        tremolo_ = std::min(position, tremolo_length - position) >> (deep_tremolo_ ? 2 : 4);
    }
    vibrato_position_ = static_cast<int>(time_ / 1024 % 8);

    int sum = 0;
    for (auto& channel : channels_) {
        auto& [modulator, carrier] = channel.operators;
        const int feedback =
            channel.feedback == 0
                ? 0
                : (modulator.output + modulator.previous_output) >> (9 - channel.feedback);
        const int first = synthesize(channel, modulator, feedback);
        const int second = synthesize(channel, carrier, channel.additive ? 0 : first);
        sum += channel.additive ? first + second : second;
        for (auto* op : {&modulator, &carrier}) {
            advance_envelope(channel, *op);
            advance_phase(channel, *op);
        }
    }
    return sum;
}

} // namespace tim
