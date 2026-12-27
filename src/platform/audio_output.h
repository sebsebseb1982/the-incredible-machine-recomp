#pragma once

#include "audio/sound_player.h"
#include "game/session.h"

#include <SDL.h>

#include <memory>

namespace tim {

// Plays the music and the effects of a Session. Without a sound card or the sound
// files, says so once and stays silent.
class AudioOutput {
public:
    explicit AudioOutput(const ResourceArchive& archive);
    ~AudioOutput();
    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;

    // Once per frame.
    void update(Session& session);

    bool available() const noexcept { return device_ != 0; }

private:
    std::unique_ptr<SoundPlayer> player_; // Locked with the device: used by its thread.
    SDL_AudioDeviceID device_ = 0;
    int sample_rate_ = 0;
    std::uint16_t music_ = 0;
    int volume_ = SoundPlayer::maximum_volume;
};

} // namespace tim
