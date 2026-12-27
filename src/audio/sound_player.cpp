#include "sound_player.h"

#include <algorithm>
#include <tuple>
#include <utility>

namespace tim {
namespace {

// Driver volume for each of the seven settings (DS:0116).
constexpr std::array<int, SoundPlayer::maximum_volume + 1> driver_volumes{0, 3, 5, 8, 10, 13, 15};

// Effects dropped when the volume is 0 (1000:83AB): the sampled ones and two others.
constexpr std::array<std::uint16_t, 6> dropped_effects{4, 9, 16, 18, 19, 20};

constexpr std::ptrdiff_t most_effects = 7;
constexpr int effect_priority = 1;
constexpr int free_channel_count = 9; // Those an effect may use; a music chooses its own.
constexpr std::size_t first_event = 12;
constexpr std::size_t whole_track = 3; // After the channel and the voices.
constexpr std::uint8_t long_delay = 0xf8;
constexpr int long_delay_ticks = 240;
constexpr std::uint8_t end_of_track = 0xfc;
constexpr int sequencer_channel = 15; // Its messages are orders for the sequencer.
constexpr int loop_program = 0x7f;
constexpr int hold_controller = 0x40;
constexpr int volume_controller = 0x07;

// Reads a delay; returns 0 at the end of the data, where only truncated tracks go.
int read_delay(const Bytes& data, std::size_t& position) {
    int delay = 0;
    while (position < data.size() && data[position] == long_delay) {
        delay += long_delay_ticks;
        ++position;
    }
    return position < data.size() ? delay + data[position++] : delay;
}

// The Sound Blaster divides a clock of 1 MHz (ASB:031B).
double played_rate(int rate) {
    return 1e6 / (1000000 / rate);
}

} // namespace

SoundPlayer::SoundPlayer(SoundBank bank)
    : bank_(std::move(bank)), driver_(bank_.patches) {
    set_volume(maximum_volume);
}

void SoundPlayer::set_volume(int volume) {
    volume_ = std::clamp(volume, 0, maximum_volume);
    driver_.set_volume(driver_volumes[static_cast<std::size_t>(volume_)]);
}

bool SoundPlayer::playing(std::uint16_t id) const {
    return std::ranges::find(sounds_, id, &PlayingSound::id) != sounds_.end();
}

void SoundPlayer::play(std::uint16_t id) { // 3619:38B9
    const auto resource = bank_.sounds.find(id);
    if (resource == bank_.sounds.end() || playing(id) ||
        (volume_ == 0 && std::ranges::find(dropped_effects, id) != dropped_effects.end())) {
        return;
    }
    if (resource->second.music) {
        std::erase_if(sounds_, [](const PlayingSound& sound) { return sound.resource->music; });
    } else if (std::ranges::count_if(sounds_, [](const PlayingSound& sound) {
                   return !sound.resource->music;
               }) >= most_effects) {
        return;
    }
    start(id, resource->second);
}

void SoundPlayer::stop(std::uint16_t id) {
    if (std::erase_if(sounds_, [id](const PlayingSound& sound) { return sound.id == id; }) != 0) {
        share_channels();
    }
}

void SoundPlayer::stop_effects() {
    if (std::erase_if(sounds_, [](const PlayingSound& sound) { return !sound.resource->music; }) !=
        0) {
        share_channels();
    }
}

void SoundPlayer::stop_all() {
    sounds_.clear();
    share_channels();
}

void SoundPlayer::start(std::uint16_t id, const SoundResource& resource) { // 3619:05F3
    PlayingSound sound;
    sound.id = id;
    sound.number = ++next_number_;
    sound.resource = &resource;
    sound.priority = resource.music ? resource.priority : effect_priority;
    for (const auto& source : resource.tracks) {
        Track track;
        track.source = &source;
        track.cursor.position = first_event;
        track.cursor.delay = read_delay(source.data, track.cursor.position);
        track.cursor.status = static_cast<std::uint8_t>(0xb0 | source.channel);
        track.loop.position = whole_track;
        sound.tracks.push_back(track);

        auto& state = sound.channels[source.channel];
        state.fixed = state.fixed || source.fixed_channel || resource.music;
        state.muted = state.muted || source.muted;
        // The header holds the first messages: program, volume and pan.
        if (source.channel != sequencer_channel && state.program == none) {
            state.voices = source.voices;
            state.priority = source.priority;
            state.program = source.data[4] & 0x7f;
            state.volume = source.data[8] & 0x7f;
        }
    }
    const auto place = std::ranges::find_if(sounds_, [&sound](const PlayingSound& other) {
        return other.priority <= sound.priority;
    });
    sounds_.insert(place, std::move(sound));
    share_channels();
}

// Gives driver channels to those of a sound, taking them from less important ones when
// voices are missing (3619:1017). Returns false when the sound must stay silent.
bool SoundPlayer::give_channels(const PlayingSound& sound, int sound_rank, Slots& slots,
                                int& free_voices) const {
    const auto release = [&free_voices](Slot& slot) {
        free_voices += slot.voices;
        slot = {};
    };
    const auto least_important = [&slots]() -> Slot* {
        Slot* result = nullptr;
        for (auto& slot : slots) {
            if (slot.priority > (result ? result->priority : 0)) {
                result = &slot;
            }
        }
        return result;
    };
    for (const auto& track : sound.tracks) {
        const int channel = track.source->channel;
        const auto& state = sound.channels[static_cast<std::size_t>(channel)];
        const Source source{sound.number, channel};
        if (channel == sequencer_channel || state.muted) {
            continue;
        }
        const int priority =
            state.priority == 0 ? 0 : 16 - state.priority + channel_count * sound_rank;
        auto& own = slots[static_cast<std::size_t>(channel)];
        Slot* slot = nullptr;
        if (state.fixed && own.free()) {
            slot = &own;
        } else {
            if (std::ranges::find(slots, source, &Slot::source) != slots.end()) {
                continue;
            }
            for (auto& candidate : std::span(slots).first(free_channel_count)) {
                if (candidate.free()) {
                    slot = &candidate;
                }
            }
            if (slot == nullptr) {
                if (priority != 0) {
                    return true;
                }
                slot = least_important();
                if (slot == nullptr) {
                    return false;
                }
                release(*slot);
            }
        }
        if (state.voices > free_voices) {
            if (priority != 0) {
                continue;
            }
            do {
                slot = least_important();
                if (slot == nullptr) {
                    return false;
                }
                release(*slot);
            } while (state.voices > free_voices);
        }
        const Slot given{source, state.voices, priority, state.fixed};
        if (!state.fixed || slot == &own) {
            *slot = given;
        } else {
            // Only a music has fixed channels, and there is one at a time: whoever has
            // this one can move.
            *slot = std::exchange(own, given);
        }
        free_voices -= state.voices;
    }
    return true;
}

void SoundPlayer::share_channels() { // 3619:0D9A
    share_again_ = false;
    Slots slots;
    int free_voices = FmDriver::voice_count;
    int rank = 0;
    for (const auto& sound : sounds_) {
        if (!sound.sampled()) {
            const auto before = std::pair(slots, free_voices);
            if (!give_channels(sound, rank, slots, free_voices)) {
                std::tie(slots, free_voices) = before;
            }
        }
        ++rank;
    }

    // The channels which do not need to move stay where they are.
    std::array<Source, channel_count> next;
    std::vector<std::size_t> changed;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        auto& slot = slots[i];
        if (slot.free()) {
            continue;
        }
        if (slot.fixed) {
            next[i] = slot.source;
            slot = {};
            if (next[i] != connected_[i]) {
                changed.push_back(i);
            }
            continue;
        }
        const auto before = std::span(connected_).first(free_channel_count);
        const auto same = std::ranges::find(before, slot.source);
        if (same != before.end()) {
            const auto place = static_cast<std::size_t>(same - before.begin());
            if (!slots[place].fixed && next[place].channel == none) {
                next[place] = slot.source;
                slot = {};
            }
        }
    }
    for (const auto& slot : slots) {
        if (slot.free()) {
            continue;
        }
        for (auto place = next.rbegin() + (channel_count - free_channel_count);
             place != next.rend(); ++place) {
            if (place->channel == none) {
                *place = slot.source;
                changed.push_back(static_cast<std::size_t>(next.rend() - place) - 1);
                break;
            }
        }
    }

    const auto before = std::exchange(connected_, next);
    for (const auto i : changed) {
        connect(static_cast<int>(i), next[i]);
    }
    for (int i = channel_count - 1; i >= 0; --i) {
        const auto index = static_cast<std::size_t>(i);
        if (next[index].channel == none && before[index].channel != none) {
            driver_.control(i, FmDriver::Control::Hold, 0);
            driver_.control(i, FmDriver::Control::NotesOff, 0);
            driver_.control(i, FmDriver::Control::Voices, 0);
        }
    }
}

void SoundPlayer::connect(int channel, Source source) { // 3619:1417
    const auto sound = std::ranges::find(sounds_, source.sound, &PlayingSound::number);
    const auto& state = sound->channels[static_cast<std::size_t>(source.channel)];
    driver_.control(channel, FmDriver::Control::NotesOff, 0);
    driver_.control(channel, FmDriver::Control::Voices, state.voices);
    driver_.set_program(channel, state.program);
    driver_.control(channel, FmDriver::Control::Volume, state.volume);
    driver_.control(channel, FmDriver::Control::Hold, state.hold ? 127 : 0);
    driver_.bend(channel, state.bend);
}

int SoundPlayer::driver_channel(const PlayingSound& sound, int channel) const {
    const auto place = std::ranges::find(connected_, Source{sound.number, channel});
    return place == connected_.end() ? none : static_cast<int>(place - connected_.begin());
}

void SoundPlayer::tick() { // 3619:193E
    if (share_again_) {
        share_channels();
    }
    bool first_sampled = true;
    for (auto& sound : sounds_) {
        if (!sound.sampled()) {
            advance(sound);
        } else if (!std::exchange(first_sampled, false)) {
            sound.over = true; // The card plays one at a time.
        }
    }
    if (std::erase_if(sounds_, [](const PlayingSound& sound) { return sound.over; }) != 0) {
        share_again_ = true;
    }
}

void SoundPlayer::advance(PlayingSound& sound) { // 3619:1ABE
    for (auto& track : sound.tracks) {
        if (track.cursor.position == 0) {
            continue;
        }
        if (track.cursor.delay > 0) {
            --track.cursor.delay;
        } else {
            advance(sound, track);
        }
    }
    if (std::ranges::any_of(sound.tracks,
                            [](const Track& track) { return track.cursor.position != 0; })) {
        return;
    }
    if (!sound.resource->loops) {
        sound.over = true;
        return;
    }
    for (auto& track : sound.tracks) {
        track.cursor = track.loop;
    }
}

void SoundPlayer::advance(PlayingSound& sound, Track& track) {
    auto& cursor = track.cursor;
    const auto& data = track.source->data;
    const auto next = [&data, &cursor]() -> int {
        // MIDI values have seven bits.
        return cursor.position < data.size() ? data[cursor.position++] & 0x7f : 0;
    };
    do {
        if (cursor.position < data.size() && data[cursor.position] >= 0x80) {
            cursor.status = data[cursor.position++];
        }
        if (cursor.status == end_of_track || cursor.position >= data.size()) {
            cursor.position = 0;
            return;
        }
        const int kind = cursor.status & 0xf0;
        const int first = next();
        const int second = kind == 0xc0 || kind == 0xd0 ? 0 : next();
        if ((cursor.status & 0x0f) != sequencer_channel) {
            send(sound, cursor.status, first, second);
        } else if (kind == 0xc0 && first == loop_program) {
            // The end of the sound will bring all its tracks back to this moment
            // (3619:2013).
            const auto position = cursor.position;
            cursor.delay = read_delay(data, cursor.position);
            for (auto& other : sound.tracks) {
                other.loop = other.cursor;
            }
            cursor.position = position;
        }
        cursor.delay = read_delay(data, cursor.position);
    } while (cursor.delay == 0);
    --cursor.delay;
}

void SoundPlayer::send(PlayingSound& sound, std::uint8_t status, int first, int second) {
    const int channel = status & 0x0f;
    const int target = driver_channel(sound, channel);
    auto& state = sound.channels[static_cast<std::size_t>(channel)];
    switch (status & 0xf0) {
    case 0x80:
        if (target != none) {
            driver_.note_off(target, first);
        }
        break;
    case 0x90:
        if (target != none) {
            driver_.note_on(target, first, second);
        }
        break;
    case 0xb0:
        if (first == volume_controller) {
            state.volume = second;
            if (target != none) {
                driver_.control(target, FmDriver::Control::Volume, second);
            }
        } else if (first == hold_controller) {
            state.hold = second != 0;
            if (target != none) {
                driver_.control(target, FmDriver::Control::Hold, second);
            }
        }
        break; // The driver ignores the modulation and the pan, the only other ones used.
    case 0xc0:
        state.program = first;
        if (target != none) {
            driver_.set_program(target, first);
        }
        break;
    case 0xe0:
        state.bend = second << 7 | first;
        if (target != none) {
            driver_.bend(target, state.bend);
        }
        break;
    default:
        break;
    }
}

int SoundPlayer::next_sampled_value(int sample_rate) {
    const auto sound = std::ranges::find_if(sounds_, &PlayingSound::sampled);
    if (sound == sounds_.end()) {
        return 0;
    }
    const auto& sampled = sound->resource->sampled;
    const auto position = static_cast<std::size_t>(sound->sample_position);
    if (position >= sampled.samples.size()) {
        sound->over = true;
        return 0;
    }
    sound->sample_position += played_rate(sampled.rate) / sample_rate;
    return sampled.samples[position] - 128;
}

void SoundPlayer::render(std::span<std::int16_t> output, int sample_rate) {
    // The balance of the two chips depends on the card: here, a sample at full scale is
    // as loud as four voices.
    constexpr int fm_gain = 2;
    constexpr int sampled_gain = 4 * fm_gain * FmChip::channel_peak / 128;
    for (auto& value : output) {
        tick_time_ += ticks_per_second / sample_rate;
        if (tick_time_ >= 1) {
            tick_time_ -= 1;
            tick();
        }
        chip_time_ += FmChip::sample_rate / sample_rate;
        for (; chip_time_ >= 1; chip_time_ -= 1) {
            previous_sample_ = std::exchange(current_sample_, driver_.next_sample());
        }
        const double fm =
            previous_sample_ + (current_sample_ - previous_sample_) * chip_time_;
        const int mixed =
            static_cast<int>(fm_gain * fm) + sampled_gain * next_sampled_value(sample_rate);
        value = static_cast<std::int16_t>(std::clamp(mixed, -32768, 32767));
    }
}

} // namespace tim
