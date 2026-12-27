#include "audio/sound_bank.h"
#include "core/bitmap.h"
#include "core/compression.h"
#include "core/file_io.h"
#include "core/font.h"
#include "core/level.h"
#include "core/palette.h"
#include "core/resource.h"
#include "core/sha256.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifndef TIM_VERSION
#define TIM_VERSION "0.1.0"
#endif

namespace {

using tim::Bytes;
using tim::Level;
using tim::LevelMode;
using tim::Part;

struct Options {
    std::filesystem::path data_directory = std::filesystem::current_path();
    std::optional<std::filesystem::path> output;
    LevelMode level_mode = LevelMode::Freeform;
    std::string command;
    std::vector<std::string> positional;
    bool force = false;
};

void usage(std::ostream& output) {
    output <<
        "Usage: tim-data [options] COMMAND [arguments]\n\n"
        "Commandes:\n"
        "  list                         Liste les ressources de RESOURCE.MAP\n"
        "  show NAME                    Affiche les faits et le SHA-256 d'une ressource\n"
        "  extract NAME --output FILE   Extrait une ressource de votre copie\n"
        "  level FILE [--mode freeform|puzzle]\n"
        "                               Inspecte un niveau .TIM\n"
        "  check [LEVEL...]             Vérifie les empreintes et parse les niveaux\n"
        "  scan                         Décode chaque ressource et résume succès/refus\n"
        "  hash FILE...                 Calcule le SHA-256 de fichiers\n"
        "\nOptions:\n"
        "  --data DIR                   Dossier contenant RESOURCE.MAP (défaut: .)\n"
        "  --output FILE                Sortie de extract\n"
        "  --force                      Autorise extract à remplacer un fichier\n"
        "  --version                    Affiche la version\n"
        "  --help                       Affiche cette aide\n";
}

std::string require_value(int& index, int argc, char** argv, std::string_view option) {
    if (index + 1 >= argc) {
        throw std::invalid_argument("valeur manquante pour " + std::string(option));
    }
    return argv[++index];
}

Options parse_options(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--data") {
            options.data_directory = require_value(i, argc, argv, argument);
        } else if (argument == "--output") {
            options.output = std::filesystem::path(require_value(i, argc, argv, argument));
        } else if (argument == "--mode") {
            const auto mode = require_value(i, argc, argv, argument);
            if (mode == "freeform") {
                options.level_mode = LevelMode::Freeform;
            } else if (mode == "puzzle") {
                options.level_mode = LevelMode::Puzzle;
            } else {
                throw std::invalid_argument("mode inconnu: " + mode);
            }
        } else if (argument == "--force") {
            options.force = true;
        } else if (argument == "--help" || argument == "-h") {
            options.command = "help";
        } else if (argument == "--version") {
            options.command = "version";
        } else if (!argument.empty() && argument[0] == '-') {
            throw std::invalid_argument("option inconnue: " + argument);
        } else if (options.command.empty()) {
            options.command = argument;
        } else {
            options.positional.push_back(argument);
        }
    }
    return options;
}

void require_positional(const Options& options, std::size_t count) {
    if (options.positional.size() != count) {
        throw std::invalid_argument("nombre d'arguments incorrect pour " + options.command);
    }
}

void print_part(const Part& part, std::size_t index, std::string_view group) {
    std::cout << "  " << group << '[' << index << "] type=" << part.part_type
              << " flags=" << std::hex << std::setfill('0') << std::setw(4) << part.flags1
              << '/' << std::setw(4) << part.flags2 << std::dec << std::setfill(' ')
              << " state=" << part.state1 << ',' << part.state2
              << " size=" << part.size.first << 'x' << part.size.second
              << " pos=" << part.original_pos.first << ',' << part.original_pos.second;
    if (part.belt_part_indexes) {
        std::cout << " belt=" << part.belt_part_indexes->first << ','
                  << part.belt_part_indexes->second;
    }
    if (part.rope_1_data) {
        std::cout << " rope1=" << part.rope_1_data->part1_index << ','
                  << part.rope_1_data->part2_index;
    }
    if (part.rope_2_data) {
        std::cout << " rope2=" << part.rope_2_data->part1_index << ','
                  << part.rope_2_data->part2_index;
    }
    if (part.pulley_part_index) {
        std::cout << " pulley=" << *part.pulley_part_index;
    }
    std::cout << '\n';
}

int command_list(const Options& options) {
    require_positional(options, 0);
    const auto archive = tim::ResourceArchive::open(options.data_directory);
    std::cout << "resources=" << archive.entries().size() << " indexes=";
    for (const auto index : archive.hash_indexes()) {
        std::cout << static_cast<unsigned>(index) << ',';
    }
    std::cout << '\n';
    for (const auto& entry : archive.entries()) {
        std::cout << entry.resource_name << '\t' << entry.archive_filename
                  << "\toffset=" << entry.map_offset
                  << "\tsize=" << entry.payload_size
                  << "\thash=" << std::hex << std::setfill('0') << std::setw(8)
                  << static_cast<std::uint32_t>(entry.hash) << std::dec << std::setfill(' ')
                  << '\n';
    }
    return 0;
}

int command_show(const Options& options) {
    require_positional(options, 1);
    const auto archive = tim::ResourceArchive::open(options.data_directory);
    const auto data = archive.read(options.positional[0]);
    std::cout << "name=" << options.positional[0] << "\nsize=" << data.size()
              << "\nsha256=" << tim::sha256_hex(data) << "\nfirst_bytes=";
    const auto count = std::min<std::size_t>(data.size(), 32);
    for (std::size_t i = 0; i < count; ++i) {
        std::cout << std::hex << std::setfill('0') << std::setw(2)
                  << static_cast<unsigned>(data[i]);
    }
    std::cout << std::dec << std::setfill(' ') << '\n';
    return 0;
}

int command_extract(const Options& options) {
    require_positional(options, 1);
    if (!options.output) {
        throw std::invalid_argument("extract nécessite --output FILE");
    }
    const auto archive = tim::ResourceArchive::open(options.data_directory);
    const auto data = archive.read(options.positional[0]);
    tim::write_file_bytes(*options.output, data, options.force);
    std::cout << "extracted=" << options.output->string() << " size=" << data.size()
              << " sha256=" << tim::sha256_hex(data) << '\n';
    return 0;
}

int command_level(const Options& options) {
    require_positional(options, 1);
    const std::filesystem::path path = options.positional[0];
    const auto level = Level::parse(tim::read_file_bytes(path), options.level_mode);
    std::cout << "file=" << path.string() << "\nversion=0x" << std::hex << std::setw(4)
              << std::setfill('0') << level.version << std::dec << std::setfill(' ')
              << "\nair_pressure=" << level.air_pressure << "\ngravity=" << level.gravity
              << "\nmusic=" << level.music_track
              << "\nstatic=" << level.static_parts.size()
              << " moving=" << level.moving_parts.size()
              << " bin=" << (level.bin_parts ? level.bin_parts->size() : 0)
              << "\ntrailing=" << level.trailing_bytes.size() << '\n';
    if (level.puzzle_title) {
        std::cout << "title=" << *level.puzzle_title << '\n';
    }
    if (level.puzzle_objective) {
        std::cout << "objective=" << *level.puzzle_objective << '\n';
    }
    for (std::size_t i = 0; i < level.static_parts.size(); ++i) {
        print_part(level.static_parts[i], i, "static");
    }
    for (std::size_t i = 0; i < level.moving_parts.size(); ++i) {
        print_part(level.moving_parts[i], i, "moving");
    }
    if (level.bin_parts) {
        for (std::size_t i = 0; i < level.bin_parts->size(); ++i) {
            print_part((*level.bin_parts)[i], i, "bin");
        }
    }
    return 0;
}

bool check_hash(const std::filesystem::path& path, std::string_view expected,
                bool required) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) {
        if (required) {
            std::cout << "MISSING\t" << path.filename().string() << '\n';
        }
        return !required;
    }
    const auto actual = tim::sha256_file_hex(path);
    const bool matches = actual == expected;
    std::cout << (matches ? "OK\t" : "MISMATCH\t") << path.filename().string()
              << "\t" << actual << '\n';
    return matches;
}

int command_check(const Options& options) {
    bool valid = true;
    valid &= check_hash(options.data_directory / "TIM.EXE",
                        "1d8702c45106f4abd5af468c72c38d0588fc9e02a8928df988faaf57d5eb2303",
                        false);
    valid &= check_hash(options.data_directory / "RESOURCE.MAP",
                        "5ac303e00ce1e62222015bc6130b9cba802fa0f9e1c334b7a5ba336c327e47a4",
                        true);
    const std::array<std::string_view, 4> archive_hashes{
        "bdad526b53414c363d9f48120549da5504f4a03bba4d55258ebaff6f24a547eb",
        "8c8a2a33371b40945735443c878005d4361a6c08dd1ae32136d2c247b9408567",
        "102a484b8baacd1e92aed28650fed41fc7304b2b3466871d33a38ebf63e45327",
        "44f56fe3e3cc6931683b43dab072408a7f00db2a84ffe0e58ea51e29f3bc5ca8",
    };
    for (std::size_t i = 0; i < archive_hashes.size(); ++i) {
        const auto name = "RESOURCE.00" + std::to_string(i + 1);
        valid &= check_hash(options.data_directory / name, archive_hashes[i], true);
    }

    if (valid) {
        const auto archive = tim::ResourceArchive::open(options.data_directory);
        std::cout << "OK\tarchive entries=" << archive.entries().size() << '\n';
    }
    for (const auto& filename : options.positional) {
        try {
            const auto level = Level::parse(tim::read_file_bytes(filename));
            std::cout << "OK\t" << filename << " parts="
                      << level.static_parts.size() + level.moving_parts.size() +
                             (level.bin_parts ? level.bin_parts->size() : 0)
                      << " trailing=" << level.trailing_bytes.size() << '\n';
        } catch (const std::exception& error) {
            std::cout << "ERROR\t" << filename << "\t" << error.what() << '\n';
            valid = false;
        }
    }
    return valid ? 0 : 1;
}

enum class ScanStatus { Ok, Unsupported, Error };

struct ScanResult {
    ScanStatus status = ScanStatus::Ok;
    std::string kind;
    std::string detail;
    std::size_t scn_images = 0;
    std::size_t bin_images = 0;
};

bool has_extension(std::string_view name, std::string_view extension) {
    return name.size() >= extension.size() &&
           tim::ascii_iequals(name.substr(name.size() - extension.size()), extension);
}

const tim::Chunk* find_chunk(const std::vector<tim::Chunk>& chunks, std::string_view id) {
    const auto found = std::find_if(chunks.begin(), chunks.end(),
                                    [id](const tim::Chunk& chunk) { return chunk.id == id; });
    return found == chunks.end() ? nullptr : &*found;
}

// Un refus attendu (format connu, décodeur absent) n'est jamais confondu avec
// une erreur de décodage : seule cette dernière fait échouer la commande.
ScanResult scan_resource(std::string_view name, const Bytes& data) {
    ScanResult result;
    const auto describe_level = [&result, &data](LevelMode mode) {
        const auto level = Level::parse(data, mode);
        result.detail = "static=" + std::to_string(level.static_parts.size()) +
                        " moving=" + std::to_string(level.moving_parts.size()) +
                        " bin=" + std::to_string(level.bin_parts ? level.bin_parts->size() : 0) +
                        " trailing=" + std::to_string(level.trailing_bytes.size());
        if (!level.trailing_bytes.empty()) {
            result.status = ScanStatus::Error;
        }
    };

    if (has_extension(name, ".LEV")) {
        result.kind = "level-puzzle";
        describe_level(LevelMode::Puzzle);
    } else if (has_extension(name, ".GKC") || has_extension(name, ".TIM")) {
        result.kind = "level-freeform";
        describe_level(LevelMode::Freeform);
    } else if (has_extension(name, ".PAL")) {
        result.kind = "palette";
        tim::parse_vga_palette(data);
        result.detail = "colors=256";
    } else if (has_extension(name, ".BMP")) {
        result.kind = "bitmap";
        const auto top_level = tim::parse_chunks(data);
        const auto* bmp = find_chunk(top_level, "BMP");
        const bool scn = bmp != nullptr &&
                         find_chunk(tim::parse_chunks(bmp->payload), "SCN") != nullptr;
        const auto count = tim::decode_bmp(data).images.size();
        (scn ? result.scn_images : result.bin_images) = count;
        result.detail = (scn ? "SCN images=" : "BIN images=") + std::to_string(count);
    } else if (has_extension(name, ".SCR")) {
        result.kind = "screen";
        const auto image = tim::decode_scr(data);
        result.detail = std::to_string(image.width) + "x" + std::to_string(image.height);
    } else if (has_extension(name, ".FNT")) {
        result.kind = "font";
        const auto font = tim::parse_font(data);
        result.detail = "glyphs=" + std::to_string(font.glyphs.size()) +
                        " height=" + std::to_string(font.height);
    } else if (tim::ascii_iequals(name, "TIM.SX")) {
        result.kind = "sounds";
        const auto sounds = tim::decode_sounds(data);
        const auto sampled = std::ranges::count_if(sounds, [](const auto& sound) {
            return !sound.second.sampled.samples.empty();
        });
        result.detail =
            "sounds=" + std::to_string(sounds.size()) + " sampled=" + std::to_string(sampled);
    } else if (tim::ascii_iequals(name, "SX.OVL")) {
        result.kind = "sound-drivers";
        tim::decode_fm_patches(data);
        result.detail = "adlib patches=" + std::to_string(tim::FmPatches::count);
    } else if (has_extension(name, ".TXT")) {
        result.kind = "text";
        result.detail = "bytes=" + std::to_string(data.size());
    } else {
        result.kind = "unknown";
        result.status = ScanStatus::Unsupported;
        const auto chunks = tim::parse_chunks(data);
        for (const auto& chunk : chunks) {
            result.detail += (result.detail.empty() ? "chunk=" : ",") + chunk.id;
        }
    }
    return result;
}

int command_scan(const Options& options) {
    require_positional(options, 0);
    const auto archive = tim::ResourceArchive::open(options.data_directory);
    std::array<std::size_t, 3> counts{};
    std::size_t scn_images = 0;
    std::size_t bin_images = 0;
    for (const auto& entry : archive.entries()) {
        ScanResult result;
        try {
            result = scan_resource(entry.resource_name, archive.read(entry));
        } catch (const tim::UnsupportedFormat& error) {
            result.status = ScanStatus::Unsupported;
            result.kind = "unsupported";
            result.detail = error.what();
        } catch (const std::exception& error) {
            result.status = ScanStatus::Error;
            result.kind = "error";
            result.detail = error.what();
        }
        static constexpr std::array<std::string_view, 3> labels{"OK", "UNSUPPORTED", "ERROR"};
        const auto status = static_cast<std::size_t>(result.status);
        ++counts[status];
        scn_images += result.scn_images;
        bin_images += result.bin_images;
        std::cout << labels[status] << '\t' << entry.resource_name << '\t' << result.kind
                  << '\t' << result.detail << '\n';
    }
    std::cout << "total=" << archive.entries().size() << " ok=" << counts[0]
              << " unsupported=" << counts[1] << " error=" << counts[2]
              << " scn_images=" << scn_images
              << " bin_images=" << bin_images << '\n';
    return counts[2] == 0 ? 0 : 1;
}

int command_hash(const Options& options) {
    if (options.positional.empty()) {
        throw std::invalid_argument("hash nécessite au moins un fichier");
    }
    for (const auto& filename : options.positional) {
        std::cout << tim::sha256_file_hex(filename) << "  " << filename << '\n';
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        const auto options = parse_options(argc, argv);
        if (options.command.empty() || options.command == "help") {
            usage(std::cout);
            return options.command.empty() ? 2 : 0;
        }
        if (options.command == "version") {
            std::cout << "tim-data " << TIM_VERSION << '\n';
            return 0;
        }
        if (options.command == "list") {
            return command_list(options);
        }
        if (options.command == "show") {
            return command_show(options);
        }
        if (options.command == "extract") {
            return command_extract(options);
        }
        if (options.command == "level") {
            return command_level(options);
        }
        if (options.command == "check") {
            return command_check(options);
        }
        if (options.command == "scan") {
            return command_scan(options);
        }
        if (options.command == "hash") {
            return command_hash(options);
        }
        throw std::invalid_argument("commande inconnue: " + options.command);
    } catch (const std::exception& error) {
        std::cerr << "tim-data: " << error.what() << "\nUtilisez --help pour l'aide.\n";
        return 2;
    }
}
