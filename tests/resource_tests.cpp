#include "core/resource.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using tim::Bytes;
using tim::ResourceHashIndexes;

void check(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

template <typename Exception, typename Function>
void expect_throw(Function&& function, std::string_view message) {
    try {
        function();
    } catch (const Exception&) {
        return;
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string(message) + ": wrong exception: " +
                                 error.what());
    }
    throw std::runtime_error(std::string(message) + ": no exception");
}

class TempDirectory {
public:
    TempDirectory() {
        static std::atomic<unsigned long long> counter{0};
        const auto ticks = std::chrono::high_resolution_clock::now()
                               .time_since_epoch()
                               .count();
        const auto random = std::random_device{}();
        const auto base = std::filesystem::temp_directory_path();

        for (int attempt = 0; attempt < 100; ++attempt) {
            const auto suffix = std::to_string(ticks) + "_" +
                                std::to_string(random) + "_" +
                                std::to_string(counter.fetch_add(1));
            auto candidate = base / ("tim_resource_tests_" + suffix);
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error)) {
                path_ = std::move(candidate);
                return;
            }
        }
        throw std::runtime_error("cannot create temporary test directory");
    }

    ~TempDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;

    const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

void write_file(const std::filesystem::path& path, const Bytes& data) {
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    check(static_cast<bool>(output), "cannot create fixture file");
    if (!data.empty()) {
        output.write(reinterpret_cast<const char*>(data.data()),
                     static_cast<std::streamsize>(data.size()));
    }
    check(static_cast<bool>(output), "cannot write fixture file");
}

void append_u16(Bytes& output, std::uint16_t value) {
    output.push_back(static_cast<std::uint8_t>(value));
    output.push_back(static_cast<std::uint8_t>(value >> 8));
}

void append_u32(Bytes& output, std::uint32_t value) {
    output.push_back(static_cast<std::uint8_t>(value));
    output.push_back(static_cast<std::uint8_t>(value >> 8));
    output.push_back(static_cast<std::uint8_t>(value >> 16));
    output.push_back(static_cast<std::uint8_t>(value >> 24));
}

void append_i32(Bytes& output, std::int32_t value) {
    append_u32(output, static_cast<std::uint32_t>(value));
}

void append_name(Bytes& output, std::string_view name) {
    check(!name.empty() && name.size() < 13, "invalid fixture DOS name");
    const auto start = output.size();
    output.insert(output.end(), name.begin(), name.end());
    output.resize(start + 13, 0);
}

struct MapEntry {
    std::int32_t hash;
    std::uint32_t offset;
};

struct MapArchive {
    std::string filename;
    std::vector<MapEntry> entries;
};

Bytes make_map(const ResourceHashIndexes& indexes,
               const std::vector<MapArchive>& archives) {
    check(archives.size() <= 0xFFFFU, "too many fixture archives");
    Bytes output(indexes.begin(), indexes.end());
    append_u16(output, static_cast<std::uint16_t>(archives.size()));
    for (const auto& archive : archives) {
        check(archive.entries.size() <= 0xFFFFU, "too many fixture entries");
        append_name(output, archive.filename);
        append_u16(output, static_cast<std::uint16_t>(archive.entries.size()));
        for (const auto& entry : archive.entries) {
            append_i32(output, entry.hash);
            append_u32(output, entry.offset);
        }
    }
    return output;
}

Bytes make_single_map(const ResourceHashIndexes& indexes, std::uint32_t offset,
                      std::int32_t hash = 0) {
    return make_map(indexes,
                    {MapArchive{"RESOURCE.001", {MapEntry{hash, offset}}}});
}

std::uint32_t append_subfile(Bytes& archive, std::string_view name,
                             const Bytes& payload) {
    check(archive.size() <= 0xFFFFFFFFULL, "fixture archive is too large");
    check(payload.size() <= 0xFFFFFFFFULL, "fixture payload is too large");
    const auto offset = static_cast<std::uint32_t>(archive.size());
    append_name(archive, name);
    append_u32(archive, static_cast<std::uint32_t>(payload.size()));
    archive.insert(archive.end(), payload.begin(), payload.end());
    return offset;
}

std::int32_t fixture_hash(const ResourceHashIndexes& indexes,
                          std::string_view name) {
    return static_cast<std::int32_t>(tim::tim_hash_filename(indexes, name));
}

void test_hash_vectors() {
    const ResourceHashIndexes indexes{0, 1, 5, 7};
    check(tim::tim_hash_filename(indexes, "PART41.BMP") == 0x5041389DU,
          "PART41.BMP hash");
    check(tim::tim_hash_filename(indexes, "PART42.BMP") == 0x50413202U,
          "PART42.BMP hash");
    check(tim::tim_hash_filename(indexes, "TIM.SX") == 0x5449261FU,
          "TIM.SX hash");
    check(tim::tim_hash_filename(indexes, "VM.OVL") == 0x564CF4C0U,
          "VM.OVL hash");

    check(tim::tim_hash_filename(indexes, "C:\\GAMES\\TIM\\part41.bmp") ==
              0x5041389DU,
          "hash strips backslash DOS prefixes and ignores case");
    check(tim::tim_hash_filename(indexes, "C:/GAMES/TIM/vm.ovl") ==
              0x564CF4C0U,
          "hash strips slash DOS prefixes");

    const std::uint8_t c_indexes[4]{0, 1, 5, 7};
    check(tim::tim_hash_filename(tim::ByteSpan(c_indexes), "PART42.BMP") ==
              0x50413202U,
          "span hash overload");
    expect_throw<std::invalid_argument>(
        [&] { (void)tim::tim_hash_filename(tim::ByteSpan(c_indexes, 3), "VM.OVL"); },
        "hash rejects an index array whose size is not four");
}

void test_valid_archive_and_case_insensitive_lookup() {
    TempDirectory temporary;
    const ResourceHashIndexes indexes{0, 1, 5, 7};
    const Bytes part_payload{0x00, 0x01, 0x7F, 0x80, 0xFF};
    const Bytes tim_payload{0x54, 0x49, 0x4D};
    const Bytes vm_payload{0xDE, 0xAD, 0xBE, 0xEF};

    Bytes first_archive(3, 0xA5); // Exercise a nonzero map offset.
    const auto part_offset = append_subfile(first_archive, "PART41.BMP", part_payload);
    const auto tim_offset = append_subfile(first_archive, "TIM.SX", tim_payload);
    Bytes second_archive;
    const auto vm_offset = append_subfile(second_archive, "VM.OVL", vm_payload);

    // Deliberately vary the on-disk casing from the names stored in the map.
    write_file(temporary.path() / "resource.001", first_archive);
    write_file(temporary.path() / "RESOURCE.002", second_archive);
    const auto map = make_map(
        indexes,
        {MapArchive{"RESOURCE.001",
                    {MapEntry{fixture_hash(indexes, "PART41.BMP"), part_offset},
                     MapEntry{fixture_hash(indexes, "TIM.SX"), tim_offset}}},
         MapArchive{"resource.002",
                    {MapEntry{fixture_hash(indexes, "VM.OVL"), vm_offset}}}});
    write_file(temporary.path() / "resource.map", map);

    auto archive = tim::ResourceArchive::open(temporary.path());
    check(archive.hash_indexes() == indexes, "hash indexes were not retained");
    check(archive.entries().size() == 3, "wrong resource entry count");

    const auto* part = archive.find("part41.bmp");
    check(part != nullptr, "case-insensitive find failed");
    check(part->resource_name == "PART41.BMP", "wrong resource name");
    check(part->archive_filename == "RESOURCE.001", "wrong archive filename");
    check(part->hash == fixture_hash(indexes, "PART41.BMP"), "wrong entry hash");
    check(part->map_offset == part_offset, "wrong map offset");
    check(part->payload_offset == static_cast<std::uint64_t>(part_offset) + 17,
          "wrong payload offset");
    check(part->payload_size == part_payload.size(), "wrong payload size");
    check(archive.read("PaRt41.BmP") == part_payload, "read by name returned wrong bytes");
    check(archive.read(*part) == part_payload, "read by entry returned wrong bytes");
    check(archive.read("tim.sx") == tim_payload, "second entry read failed");
    check(archive.read("vm.ovl") == vm_payload,
          "case-insensitive archive resolution failed");
    check(archive.find("MISSING.BMP") == nullptr, "missing resource was found");
    expect_throw<std::out_of_range>([&] { (void)archive.read("MISSING.BMP"); },
                                    "missing resource read");

    // Payloads are not cached at open(): changing bytes after open must be
    // observable by a subsequent exact-size read.
    auto changed_archive = first_archive;
    auto changed_payload = part_payload;
    changed_payload[0] = 0x42;
    std::copy(changed_payload.begin(), changed_payload.end(),
              changed_archive.begin() + static_cast<std::size_t>(part->payload_offset));
    write_file(temporary.path() / "resource.001", changed_archive);
    check(archive.read(*part) == changed_payload, "payload was unexpectedly cached");

    // A loose file replaces the archived one, except for read().
    check(archive.load("part41.bmp") == changed_payload, "load ignored the archive");
    const Bytes loose{0x01, 0x02};
    write_file(temporary.path() / "Part41.bmp", loose);
    write_file(temporary.path() / "EXTRA.LEV", loose);
    check(archive.load("PART41.BMP") == loose, "loose file does not have priority");
    check(archive.load("extra.lev") == loose, "loose file without archive entry");
    check(archive.read("PART41.BMP") == changed_payload, "read returned a loose file");
    expect_throw<std::out_of_range>([&] { (void)archive.load("MISSING.BMP"); },
                                    "missing resource load");
}

void test_bad_bounds() {
    const ResourceHashIndexes indexes{0, 1, 5, 7};

    {
        TempDirectory temporary;
        const Bytes tiny_archive(4, 0);
        write_file(temporary.path() / "RESOURCE.001", tiny_archive);
        write_file(temporary.path() / "RESOURCE.MAP", make_single_map(indexes, 4));
        expect_throw<tim::FormatError>(
            [&] { (void)tim::ResourceArchive::open(temporary.path()); },
            "out-of-range subfile header offset");
    }

    {
        TempDirectory temporary;
        Bytes archive;
        append_name(archive, "BAD.BMP");
        append_u32(archive, 4);
        archive.push_back(0x11);
        archive.push_back(0x22); // Declared payload length is four, not two.
        write_file(temporary.path() / "RESOURCE.001", archive);
        write_file(temporary.path() / "RESOURCE.MAP",
                   make_single_map(indexes, 0, fixture_hash(indexes, "BAD.BMP")));
        expect_throw<tim::FormatError>(
            [&] { (void)tim::ResourceArchive::open(temporary.path()); },
            "payload length beyond end of archive");
    }

    {
        TempDirectory temporary;
        Bytes map(indexes.begin(), indexes.end());
        append_u16(map, 1); // The promised archive record is absent.
        write_file(temporary.path() / "RESOURCE.MAP", map);
        expect_throw<tim::FormatError>(
            [&] { (void)tim::ResourceArchive::open(temporary.path()); },
            "truncated map archive table");
    }
}

void test_read_rejects_post_open_truncation() {
    TempDirectory temporary;
    const ResourceHashIndexes indexes{0, 1, 5, 7};
    const Bytes payload{0, 1, 2, 3, 4, 5, 6, 7};
    Bytes archive_data;
    const auto offset = append_subfile(archive_data, "TRUNC.BMP", payload);
    write_file(temporary.path() / "RESOURCE.001", archive_data);
    write_file(temporary.path() / "RESOURCE.MAP",
               make_single_map(indexes, offset, fixture_hash(indexes, "TRUNC.BMP")));

    auto archive = tim::ResourceArchive::open(temporary.path());
    check(archive.read("TRUNC.BMP") == payload, "valid pre-truncation read failed");

    const auto archive_path = temporary.path() / "RESOURCE.001";
    std::error_code error;
    std::filesystem::resize_file(archive_path, offset + 17 + 3, error);
    check(!error, "cannot truncate fixture archive");
    expect_throw<tim::FormatError>([&] { (void)archive.read("TRUNC.BMP"); },
                                   "read after payload truncation");
}

void test_duplicate_names() {
    const ResourceHashIndexes indexes{0, 1, 5, 7};
    {
        TempDirectory temporary;
        Bytes archive_data;
        const auto first = append_subfile(archive_data, "DUP.BMP", Bytes{1});
        const auto second = append_subfile(archive_data, "dup.bmp", Bytes{2});
        write_file(temporary.path() / "RESOURCE.001", archive_data);
        const auto map = make_map(
            indexes,
            {MapArchive{"RESOURCE.001",
                        {MapEntry{fixture_hash(indexes, "DUP.BMP"), first},
                         MapEntry{fixture_hash(indexes, "dup.bmp"), second}}}});
        write_file(temporary.path() / "RESOURCE.MAP", map);
        expect_throw<tim::FormatError>(
            [&] { (void)tim::ResourceArchive::open(temporary.path()); },
            "case-insensitive duplicate resource names");
    }

    {
        TempDirectory temporary;
        write_file(temporary.path() / "RESOURCE.001", Bytes{});
        const auto map = make_map(indexes,
                                  {MapArchive{"RESOURCE.001", {}},
                                   MapArchive{"resource.001", {}}});
        write_file(temporary.path() / "RESOURCE.MAP", map);
        expect_throw<tim::FormatError>(
            [&] { (void)tim::ResourceArchive::open(temporary.path()); },
            "case-insensitive duplicate archive names");
    }
}

} // namespace

int main() {
    try {
        test_hash_vectors();
        test_valid_archive_and_case_insensitive_lookup();
        test_bad_bounds();
        test_read_rejects_post_open_truncation();
        test_duplicate_names();
        std::cout << "resource_tests: all tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "resource_tests: " << error.what() << '\n';
        return 1;
    }
}
