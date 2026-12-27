#pragma once

#include "binary_reader.h"

#include <filesystem>

namespace tim {

Bytes read_file_bytes(const std::filesystem::path& path);
void write_file_bytes(const std::filesystem::path& path, ByteSpan data, bool overwrite = false);

} // namespace tim
