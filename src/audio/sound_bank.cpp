#include "sound_bank.h"

#include "core/bitmap.h"
#include "core/compression.h"
#include "core/resource.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>

namespace tim {
namespace {

constexpr std::uint8_t adlib_device = 0;
constexpr std::uint8_t sampled_channel = 0xfe;
constexpr std::uint8_t end_of_list = 0xff;
constexpr std::size_t resource_header = 2;
constexpr std::size_t track_header = 12; // Up to the first delay.

std::vector<Chunk> read_container(ByteSpan file, std::string_view id) {
    const auto chunks = parse_chunks(file);
    if (chunks.size() != 1 || chunks[0].id != id) {
        throw FormatError("conteneur " + std::string(id) + " attendu");
    }
    return parse_chunks(chunks[0].payload);
}

SampledSound decode_samples(ByteSpan data) {
    Reader reader(data);
    reader.skip(2);
    SampledSound sound;
    sound.rate = reader.u16le();
    const auto size = reader.u16le();
    reader.skip(4); // First and last samples: always the whole sound.
    if (sound.rate < 4000 || size == 0) {
        throw FormatError("échantillon sonore invalide");
    }
    sound.samples = reader.bytes(size);
    return sound;
}

// u16 0x0084, then for each device: its number and a list of {u16, u16 offset,
// u16 size}. The offsets do not count the first two bytes (3619:2175).
void decode_tracks(const Bytes& data, SoundResource& sound) {
    Reader reader(data);
    if (reader.u16le() != 0x0084) {
        throw FormatError("ressource sonore invalide");
    }
    for (auto device = reader.u8(); device != end_of_list; device = reader.u8()) {
        while (reader.u8() != end_of_list) {
            reader.skip(1);
            const std::size_t offset = reader.u16le() + resource_header;
            const std::size_t size = reader.u16le();
            if (device != adlib_device) {
                continue;
            }
            if (size <= track_header || offset > data.size() || size > data.size() - offset) {
                throw FormatError("piste sonore hors limites");
            }
            const auto bytes = ByteSpan(data).subspan(offset, size);
            if (bytes[0] == sampled_channel) {
                sound.sampled = decode_samples(bytes);
                continue;
            }
            SoundTrack track;
            track.channel = bytes[0] & 0x0f;
            track.fixed_channel = (bytes[0] & 0x20) != 0;
            track.muted = (bytes[0] & 0x40) != 0;
            track.voices = bytes[1] & 0x0f;
            track.priority = bytes[1] >> 4;
            track.data.assign(bytes.begin(), bytes.end());
            sound.tracks.push_back(std::move(track));
        }
    }
    if (sound.tracks.size() > 16) {
        throw FormatError("trop de pistes sonores");
    }
}

} // namespace

std::map<std::uint16_t, SoundResource> decode_sounds(ByteSpan file) {
    std::map<std::uint16_t, SoundResource> sounds;
    for (const auto& chunk : read_container(file, "SND")) {
        if (chunk.id != "DAT") {
            continue; // INF: offsets of the sounds; TAG: their names.
        }
        Reader reader(chunk.payload);
        const auto id = reader.u16le();
        SoundResource sound;
        sound.priority = reader.u8();
        const auto flags = reader.u8();
        sound.music = (flags & 1) != 0;
        sound.loops = (flags & 2) != 0;
        decode_tracks(decompress_block(reader.span(reader.remaining()), 1u << 16), sound);
        if (!sounds.emplace(id, std::move(sound)).second) {
            throw FormatError("numéro de son en double");
        }
    }
    return sounds;
}

FmPatches decode_fm_patches(ByteSpan file) {
    for (const auto& chunk : read_container(file, "SSM")) {
        if (chunk.id != "003") {
            continue;
        }
        auto data = decompress_block(chunk.payload, 1u << 16);
        constexpr auto size =
            FmPatches::count * FmPatches::patch_size + FmPatches::drum_count;
        if (data.size() != resource_header + size) {
            throw FormatError("instruments AdLib de taille inattendue");
        }
        data.erase(data.begin(), data.begin() + resource_header);
        return {std::move(data)};
    }
    throw FormatError("instruments AdLib absents");
}

SoundBank load_sound_bank(const ResourceArchive& archive) {
    return {decode_sounds(archive.load("TIM.SX")), decode_fm_patches(archive.load("SX.OVL"))};
}

} // namespace tim
