#include "file_io.h"

#include <fstream>
#include <limits>

namespace tim {

Bytes read_file_bytes(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    if (!input) {
        throw FormatError("impossible d'ouvrir le fichier: " + path.string());
    }
    const auto end = input.tellg();
    const auto length = static_cast<std::streamoff>(end);
    if (length < 0 || static_cast<std::uintmax_t>(length) >
                          std::numeric_limits<std::size_t>::max() ||
        length > std::numeric_limits<std::streamsize>::max()) {
        throw FormatError("taille de fichier invalide: " + path.string());
    }
    Bytes data(static_cast<std::size_t>(length));
    input.seekg(0);
    if (!data.empty()) {
        input.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!input) {
            throw FormatError("lecture tronquée: " + path.string());
        }
    }
    return data;
}

void write_file_bytes(const std::filesystem::path& path, ByteSpan data, bool overwrite) {
    if (!overwrite && std::filesystem::exists(path)) {
        throw FormatError("le fichier de sortie existe déjà: " + path.string());
    }
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        throw FormatError("impossible de créer le fichier: " + path.string());
    }
    if (!data.empty()) {
        if (data.size() > static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max())) {
            throw FormatError("tampon trop grand pour le fichier de sortie");
        }
        output.write(reinterpret_cast<const char*>(data.data()),
                     static_cast<std::streamsize>(data.size()));
    }
    if (!output) {
        throw FormatError("écriture tronquée: " + path.string());
    }
}

} // namespace tim
