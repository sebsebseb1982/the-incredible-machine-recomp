#pragma once

#include "binary_reader.h"

#include <array>
#include <filesystem>
#include <string>

namespace tim {

using Sha256Digest = std::array<std::uint8_t, 32>;

Sha256Digest sha256(ByteSpan data);
std::string sha256_hex(ByteSpan data);
std::string sha256_file_hex(const std::filesystem::path& path);

} // namespace tim
