#include "audio_output.h"

#include "sdl_support.h"

#include <algorithm>
#include <exception>
#include <iostream>

namespace tim {

AudioOutput::AudioOutput(const ResourceArchive& archive) {
    try {
        player_ = std::make_unique<SoundPlayer>(load_sound_bank(archive));
    } catch (const std::exception& error) {
        std::cerr << "Sons illisibles, le jeu sera muet: " << error.what() << '\n';
        return;
    }
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        std::cerr << sdl_error("Son indisponible") << '\n';
        return;
    }
    SDL_AudioSpec wanted{};
    wanted.freq = 48000;
    wanted.format = AUDIO_S16SYS;
    wanted.channels = 1;
    wanted.samples = 1024;
    wanted.userdata = this;
    wanted.callback = [](void* self, Uint8* bytes, int length) {
        auto& output = *static_cast<AudioOutput*>(self);
        output.player_->render({reinterpret_cast<std::int16_t*>(bytes),
                                static_cast<std::size_t>(length) / sizeof(std::int16_t)},
                               output.sample_rate_);
    };
    SDL_AudioSpec obtained{};
    device_ = SDL_OpenAudioDevice(nullptr, 0, &wanted, &obtained, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE);
    if (device_ == 0) {
        std::cerr << sdl_error("Son indisponible") << '\n';
        return;
    }
    sample_rate_ = obtained.freq;
    const char* driver = SDL_GetCurrentAudioDriver();
    std::cout << "Son: " << (driver ? driver : "?") << ", " << obtained.freq << " Hz, "
              << obtained.samples << " echantillons" << std::endl;
    SDL_PauseAudioDevice(device_, 0);
}

AudioOutput::~AudioOutput() {
    if (device_ != 0) {
        SDL_CloseAudioDevice(device_);
    }
}

void AudioOutput::update(Session& session) {
    const auto started = session.take_sounds();
    if (!available()) {
        return;
    }
    const auto lasting = session.lasting_sounds();
    const int volume = session.progress().volume;
    const auto music = session.music();

    SDL_LockAudioDevice(device_);
    if (volume != volume_) {
        volume_ = volume;
        player_->set_volume(volume);
    }
    if (music != music_) { // 1000:8364
        player_->stop(music_);
        player_->play(music);
        music_ = music;
    }
    for (const auto sound : started) {
        if (sound == Sound::silence) {
            player_->stop_effects();
        } else {
            player_->play(static_cast<std::uint16_t>(sound));
        }
    }
    for (const auto sound : lasting_sounds) {
        if (std::ranges::find(lasting, sound) == lasting.end()) {
            player_->stop(static_cast<std::uint16_t>(sound));
        }
    }
    SDL_UnlockAudioDevice(device_);
}

} // namespace tim
