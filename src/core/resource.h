#pragma once

#include "binary_reader.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace tim {

using ResourceHashIndexes = std::array<std::uint8_t, 4>;

// Hash a DOS filename using the four indexes stored in RESOURCE.MAP. Path
// prefixes are ignored, and both the sum and product wrap at 16 bits.
std::uint32_t tim_hash_filename(const ResourceHashIndexes& hash_indexes,
                                std::string_view filename);

// Span overload for callers that do not use std::array. Exactly four indexes
// are required.
std::uint32_t tim_hash_filename(ByteSpan hash_indexes, std::string_view filename);

struct ResourceEntry {
    std::string resource_name;
    std::string archive_filename;
    std::int32_t hash = 0;
    std::uint32_t map_offset = 0;
    std::uint64_t payload_offset = 0;
    std::uint32_t payload_size = 0;
};

class ResourceArchive {
public:
    using HashIndexes = ResourceHashIndexes;

    static ResourceArchive open(const std::filesystem::path& data_directory);

    const std::vector<ResourceEntry>& entries() const noexcept { return entries_; }
    const ResourceEntry* find(std::string_view name) const noexcept;

    // What the original game would load: a loose file of that name in the data
    // directory first, then the archives (1000:8FCD).
    Bytes load(std::string_view name) const;

    // Archive contents only.
    Bytes read(std::string_view name) const;
    Bytes read(const ResourceEntry& entry) const;

    const HashIndexes& hash_indexes() const noexcept { return hash_indexes_; }

private:
    struct ArchiveFile {
        std::string map_filename;
        std::filesystem::path path;
        std::uint64_t size = 0;
    };

    ResourceArchive() = default;

    const ArchiveFile& find_archive(std::string_view filename) const;

    std::filesystem::path root_;
    HashIndexes hash_indexes_{};
    std::vector<ResourceEntry> entries_;
    std::vector<ArchiveFile> archives_;
};

} // namespace tim
