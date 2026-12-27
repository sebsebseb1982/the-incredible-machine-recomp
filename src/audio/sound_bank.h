#pragma once

#include "core/binary_reader.h"

#include <cstdint>
#include <map>
#include <vector>

namespace tim {

class ResourceArchive;

// Events for one MIDI channel: a byte for the channel, one for the priority and the
// number of voices, then delays and MIDI messages.
struct SoundTrack {
    std::uint8_t channel = 0;
    bool fixed_channel = false; // Keeps its number in the driver.
    bool muted = false;
    std::uint8_t priority = 0; // The highest gives way first; 0 is required.
    std::uint8_t voices = 0;
    Bytes data;
};

struct SampledSound {
    int rate = 0;
    Bytes samples; // Unsigned, 8 bits.
};

struct SoundResource {
    std::uint8_t priority = 0;
    bool music = false;
    bool loops = false;
    // For the AdLib card and, when not empty, a sampled version which replaces them.
    std::vector<SoundTrack> tracks;
    SampledSound sampled;
};

// Instruments of the FM driver.
struct FmPatches {
    static constexpr std::size_t count = 190;
    static constexpr std::size_t patch_size = 28;
    static constexpr std::size_t drum_count = 62;

    ByteSpan patch(std::size_t index) const {
        return ByteSpan(data).subspan(index * patch_size, patch_size);
    }
    // Note played by the drum of index note - 27.
    std::uint8_t drum_note(std::size_t index) const { return data[count * patch_size + index]; }

    Bytes data;
};

struct SoundBank {
    std::map<std::uint16_t, SoundResource> sounds;
    FmPatches patches;
};

// TIM.SX: a SND container of DAT chunks {u16 id, u8 priority, u8 flags, packed block}.
std::map<std::uint16_t, SoundResource> decode_sounds(ByteSpan file);

// SX.OVL: the sound drivers and, in the chunk 003, the instruments for AdLib.
FmPatches decode_fm_patches(ByteSpan file);

SoundBank load_sound_bank(const ResourceArchive& archive);

} // namespace tim
