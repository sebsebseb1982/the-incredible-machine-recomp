#include "resource.h"

#include <algorithm>
#include <fstream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <unordered_set>
#include <utility>

namespace tim {
namespace {

constexpr std::size_t dos_filename_size = 13;
constexpr std::size_t subfile_header_size = dos_filename_size + 4;

std::string read_dos_filename(Reader& reader) {
    const auto field = reader.span(dos_filename_size);
    const auto end = std::find(field.begin(), field.end(), std::uint8_t{0});
    if (end == field.end()) {
        throw FormatError("DOS filename field is not null-terminated");
    }

    std::string name(field.begin(), end);
    if (name.empty()) {
        throw FormatError("empty DOS filename");
    }
    return name;
}

bool is_plain_filename(std::string_view name) {
    return !name.empty() && name != "." && name != ".." &&
           dos_basename(name).size() == name.size();
}

std::optional<std::filesystem::path> find_case_insensitive(
    const std::filesystem::path& directory, std::string_view filename) {
    if (!is_plain_filename(filename)) {
        throw FormatError("archive filename is not a plain DOS filename");
    }

    std::error_code error;
    std::filesystem::directory_iterator iterator(directory, error);
    const std::filesystem::directory_iterator end;
    if (error) {
        throw FormatError("cannot enumerate data directory: " + directory.string());
    }

    bool found = false;
    std::filesystem::path result;
    while (iterator != end) {
        const auto entry = *iterator;
        iterator.increment(error);
        if (error) {
            throw FormatError("cannot enumerate data directory: " + directory.string());
        }

        std::error_code type_error;
        const bool regular_file = entry.is_regular_file(type_error);
        if (type_error) {
            throw FormatError("cannot inspect data file: " + entry.path().string());
        }
        if (!regular_file) {
            continue;
        }

        const std::string candidate = entry.path().filename().string();
        if (!ascii_iequals(candidate, filename)) {
            continue;
        }
        if (found) {
            throw FormatError("ambiguous case-insensitive data filename: " +
                              std::string(filename));
        }
        found = true;
        result = entry.path();
    }

    if (!found) {
        return std::nullopt;
    }
    return result;
}

std::filesystem::path resolve_case_insensitive(
    const std::filesystem::path& directory, std::string_view filename) {
    auto result = find_case_insensitive(directory, filename);
    if (!result) {
        throw FormatError("data file not found: " + std::string(filename));
    }
    return *std::move(result);
}

std::uint64_t regular_file_size(const std::filesystem::path& path) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error) {
        throw FormatError("cannot determine data file size: " + path.string());
    }
    if (size > std::numeric_limits<std::uint64_t>::max()) {
        throw FormatError("data file is too large: " + path.string());
    }
    return static_cast<std::uint64_t>(size);
}

void seek_absolute(std::istream& input, std::uint64_t offset,
                   const std::filesystem::path& path) {
    if (offset > static_cast<std::uint64_t>(
                     std::numeric_limits<std::streamoff>::max())) {
        throw FormatError("data file offset is not supported: " + path.string());
    }
    input.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!input) {
        throw FormatError("cannot seek in data file: " + path.string());
    }
}

void read_exact(std::istream& input, std::uint8_t* data, std::size_t size,
                const std::filesystem::path& path) {
    if (size > static_cast<std::uint64_t>(
                   std::numeric_limits<std::streamsize>::max())) {
        throw FormatError("read is too large for the stream: " + path.string());
    }
    if (size == 0) {
        return;
    }

    const auto expected = static_cast<std::streamsize>(size);
    input.read(reinterpret_cast<char*>(data), expected);
    if (!input || input.gcount() != expected) {
        throw FormatError("truncated or unreadable data file: " + path.string());
    }
}

Bytes read_entire_file(const std::filesystem::path& path) {
    const auto size = regular_file_size(path);
    Bytes data;
    if (size > data.max_size() ||
        size > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw FormatError("map file is too large: " + path.string());
    }
    data.resize(static_cast<std::size_t>(size));

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw FormatError("cannot open map file: " + path.string());
    }
    read_exact(input, data.data(), data.size(), path);
    return data;
}

std::uint8_t ascii_upper_byte(std::uint8_t value) noexcept {
    return static_cast<std::uint8_t>(ascii_upper(static_cast<char>(value)));
}

} // namespace

std::uint32_t tim_hash_filename(const ResourceHashIndexes& hash_indexes,
                                std::string_view filename) {
    return tim_hash_filename(
        ByteSpan(hash_indexes.data(), hash_indexes.size()), filename);
}

std::uint32_t tim_hash_filename(ByteSpan hash_indexes, std::string_view filename) {
    if (hash_indexes.size() != 4) {
        throw std::invalid_argument("TIM filename hash requires exactly four indexes");
    }

    const auto name = dos_basename(filename);
    std::uint16_t sum = 0;
    std::uint8_t exclusive_or = 0;
    for (const char raw : name) {
        const auto c = ascii_upper_byte(static_cast<std::uint8_t>(raw));
        sum = static_cast<std::uint16_t>(sum + c);
        exclusive_or = static_cast<std::uint8_t>(exclusive_or ^ c);
    }

    const auto product = static_cast<std::uint16_t>(
        static_cast<std::uint32_t>(sum) * exclusive_or);
    const auto signed_product =
        product < 0x8000U
            ? static_cast<std::int32_t>(product)
            : static_cast<std::int32_t>(product) - 0x10000;

    std::uint32_t hash = 0;
    for (const auto index : hash_indexes) {
        const auto c = index < name.size()
                           ? ascii_upper_byte(static_cast<std::uint8_t>(name[index]))
                           : std::uint8_t{0};
        hash = (hash << 8) | c;
    }

    // Conversion of the negative signed product to uint32_t is intentional:
    // the original routine adds a signed 16-bit result with 32-bit wrapping.
    return hash + static_cast<std::uint32_t>(signed_product);
}

ResourceArchive ResourceArchive::open(
    const std::filesystem::path& data_directory) {
    std::error_code error;
    const auto root = std::filesystem::absolute(data_directory, error);
    if (error) {
        throw FormatError("cannot resolve data directory: " + data_directory.string());
    }

    const auto map_path = resolve_case_insensitive(root, "RESOURCE.MAP");
    const Bytes map_data = read_entire_file(map_path);
    Reader reader(map_data);

    ResourceArchive archive;
    archive.root_ = root;
    const auto indexes = reader.span(4);
    std::copy(indexes.begin(), indexes.end(), archive.hash_indexes_.begin());

    struct PendingEntry {
        std::int32_t hash;
        std::uint32_t offset;
    };
    struct PendingArchive {
        std::string filename;
        std::vector<PendingEntry> entries;
    };

    const auto file_count = reader.u16le();
    constexpr std::size_t archive_header_size = dos_filename_size + 2;
    if (file_count > reader.remaining() / archive_header_size) {
        throw FormatError("truncated RESOURCE.MAP archive table");
    }

    std::vector<PendingArchive> pending_archives;
    pending_archives.reserve(file_count);
    std::unordered_set<std::string> archive_names;

    for (std::uint32_t file_index = 0; file_index < file_count; ++file_index) {
        PendingArchive pending;
        pending.filename = read_dos_filename(reader);
        if (!is_plain_filename(pending.filename)) {
            throw FormatError("archive filename must not contain a path: " +
                              pending.filename);
        }
        if (!archive_names.insert(ascii_upper(pending.filename)).second) {
            throw FormatError("duplicate archive filename: " + pending.filename);
        }

        const auto entry_count = reader.u16le();
        if (entry_count > reader.remaining() / 8) {
            throw FormatError("truncated RESOURCE.MAP entry table for " +
                              pending.filename);
        }
        pending.entries.reserve(entry_count);
        for (std::uint32_t entry_index = 0; entry_index < entry_count; ++entry_index) {
            const auto hash = reader.i32le();
            const auto offset = reader.u32le();
            pending.entries.push_back(PendingEntry{hash, offset});
        }
        pending_archives.push_back(std::move(pending));
    }

    if (!reader.empty()) {
        throw FormatError("unexpected trailing data in RESOURCE.MAP");
    }

    std::unordered_set<std::string> resource_names;
    for (const auto& pending : pending_archives) {
        const auto resolved_path = resolve_case_insensitive(root, pending.filename);
        const auto archive_size = regular_file_size(resolved_path);
        std::ifstream input(resolved_path, std::ios::binary);
        if (!input) {
            throw FormatError("cannot open resource archive: " + resolved_path.string());
        }

        archive.archives_.push_back(
            ArchiveFile{pending.filename, resolved_path, archive_size});

        for (const auto& pending_entry : pending.entries) {
            const auto map_offset = static_cast<std::uint64_t>(pending_entry.offset);
            if (map_offset > archive_size ||
                archive_size - map_offset < subfile_header_size) {
                throw FormatError("subfile header outside archive " + pending.filename);
            }

            seek_absolute(input, map_offset, resolved_path);
            std::array<std::uint8_t, subfile_header_size> header{};
            read_exact(input, header.data(), header.size(), resolved_path);
            Reader header_reader(ByteSpan(header.data(), header.size()));
            auto resource_name = read_dos_filename(header_reader);
            const auto payload_size = header_reader.u32le();
            const auto payload_offset = map_offset + subfile_header_size;

            const auto expected_hash = tim_hash_filename(archive.hash_indexes_, resource_name);
            if (static_cast<std::uint32_t>(pending_entry.hash) != expected_hash) {
                throw FormatError("resource hash mismatch for " + resource_name);
            }
            if (payload_offset > archive_size ||
                static_cast<std::uint64_t>(payload_size) >
                    archive_size - payload_offset) {
                throw FormatError("subfile payload outside archive for " + resource_name);
            }
            if (!resource_names.insert(ascii_upper(resource_name)).second) {
                throw FormatError("duplicate resource name: " + resource_name);
            }

            archive.entries_.push_back(ResourceEntry{
                std::move(resource_name), pending.filename, pending_entry.hash,
                pending_entry.offset, payload_offset, payload_size});
        }
    }

    return archive;
}

const ResourceEntry* ResourceArchive::find(std::string_view name) const noexcept {
    const auto iterator = std::find_if(
        entries_.begin(), entries_.end(), [name](const ResourceEntry& entry) {
            return ascii_iequals(entry.resource_name, name);
        });
    return iterator == entries_.end() ? nullptr : &*iterator;
}

const ResourceArchive::ArchiveFile& ResourceArchive::find_archive(
    std::string_view filename) const {
    const auto iterator = std::find_if(
        archives_.begin(), archives_.end(), [filename](const ArchiveFile& archive) {
            return ascii_iequals(archive.map_filename, filename);
        });
    if (iterator == archives_.end()) {
        throw std::out_of_range("unknown resource archive: " + std::string(filename));
    }
    return *iterator;
}

Bytes ResourceArchive::load(std::string_view name) const {
    if (const auto loose = find_case_insensitive(root_, name)) {
        return read_entire_file(*loose);
    }
    return read(name);
}

Bytes ResourceArchive::read(std::string_view name) const {
    const auto* entry = find(name);
    if (entry == nullptr) {
        throw std::out_of_range("resource not found: " + std::string(name));
    }
    return read(*entry);
}

Bytes ResourceArchive::read(const ResourceEntry& entry) const {
    const auto& archive = find_archive(entry.archive_filename);
    const auto payload_size = static_cast<std::uint64_t>(entry.payload_size);

    if (entry.payload_offset > archive.size ||
        payload_size > archive.size - entry.payload_offset) {
        throw FormatError("resource entry lies outside " + archive.path.string());
    }

    // Check the current size as well as the size observed by open(), so a
    // truncated or replaced archive is rejected before allocating a buffer.
    const auto current_size = regular_file_size(archive.path);
    if (entry.payload_offset > current_size ||
        payload_size > current_size - entry.payload_offset) {
        throw FormatError("truncated payload for " + entry.resource_name);
    }

    Bytes result;
    if (payload_size > result.max_size() ||
        payload_size > static_cast<std::uint64_t>(
                           std::numeric_limits<std::size_t>::max()) ||
        payload_size > static_cast<std::uint64_t>(
                           std::numeric_limits<std::streamsize>::max())) {
        throw FormatError("resource payload is too large: " + entry.resource_name);
    }

    std::ifstream input(archive.path, std::ios::binary);
    if (!input) {
        throw FormatError("cannot open resource archive: " + archive.path.string());
    }
    seek_absolute(input, entry.payload_offset, archive.path);

    result.resize(static_cast<std::size_t>(entry.payload_size));
    read_exact(input, result.data(), result.size(), archive.path);
    return result;
}

} // namespace tim
