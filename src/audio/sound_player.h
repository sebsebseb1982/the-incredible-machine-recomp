#pragma once

#include "fm_driver.h"
#include "sound_bank.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace tim {

// Plays the sounds of the game as with an AdLib card for the music and a Sound Blaster
// for the four sampled effects: the choice made by the RESOURCE.CFG of DOS copies.
// Follows the sequencer of the original (segment 3619), whose addresses are given.
class SoundPlayer {
public:
    static constexpr int maximum_volume = 6;
    // One interrupt out of four of a timer programmed with 65535 / 13 (3619:3AAB).
    static constexpr double ticks_per_second = 1193182.0 / 5041 / 4;

    explicit SoundPlayer(SoundBank bank);

    // An effect which already plays goes on; a music replaces the previous one. Does
    // nothing for unknown sounds.
    void play(std::uint16_t id);
    void stop(std::uint16_t id);
    void stop_effects();
    void stop_all();
    bool playing(std::uint16_t id) const;

    // 0 to maximum_volume. The game drops some effects at volume 0, but never turns the
    // synthesizer off.
    void set_volume(int volume);

    // Mixes the next samples, one channel.
    void render(std::span<std::int16_t> output, int sample_rate);

    // One step of the sequencer; render() calls it at the right pace.
    void tick();

private:
    static constexpr int channel_count = FmDriver::channel_count;
    static constexpr int none = -1;

    struct Cursor {
        std::size_t position = 0; // 0 once the track is over.
        int delay = 0;
        std::uint8_t status = 0;
    };

    struct Track {
        const SoundTrack* source = nullptr;
        Cursor cursor;
        Cursor loop;
    };

    // What the messages of a sound set for a MIDI channel.
    struct ChannelState {
        int voices = none;
        int priority = 0;
        int program = none;
        int volume = none;
        int bend = 0x2000;
        bool hold = false;
        bool fixed = false;
        bool muted = false;
    };

    struct PlayingSound {
        std::uint16_t id = 0;
        unsigned number = 0; // Unique, even when the same sound starts again.
        const SoundResource* resource = nullptr;
        int priority = 0;
        std::vector<Track> tracks;
        std::array<ChannelState, channel_count> channels;
        double sample_position = 0;
        bool over = false;

        bool sampled() const { return !resource->sampled.samples.empty(); }
    };

    // A channel of a playing sound.
    struct Source {
        unsigned sound = 0; // PlayingSound::number
        int channel = none;

        bool operator==(const Source&) const = default;
    };

    // A channel of the driver, while they are being shared out.
    struct Slot {
        Source source;
        int voices = 0;
        int priority = 0;
        bool fixed = false;

        bool free() const { return source.channel == none; }
    };
    using Slots = std::array<Slot, channel_count>;

    void start(std::uint16_t id, const SoundResource& resource);
    void share_channels();
    bool give_channels(const PlayingSound& sound, int sound_rank, Slots& slots,
                       int& free_voices) const;
    void connect(int channel, Source source);
    int driver_channel(const PlayingSound& sound, int channel) const;

    void advance(PlayingSound& sound);
    void advance(PlayingSound& sound, Track& track);
    void send(PlayingSound& sound, std::uint8_t status, int first, int second);
    int next_sampled_value(int sample_rate);

    SoundBank bank_;
    FmDriver driver_;
    std::vector<PlayingSound> sounds_; // The highest priority first.
    std::array<Source, channel_count> connected_;
    unsigned next_number_ = 0;
    int volume_ = maximum_volume;
    bool share_again_ = false;
    double tick_time_ = 0; // Fractions of a tick and of a sample of the chip.
    double chip_time_ = 0;
    int previous_sample_ = 0;
    int current_sample_ = 0;
};

} // namespace tim
