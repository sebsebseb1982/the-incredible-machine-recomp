#pragma once
// Addition of the port: its releases on GitHub, to tell the player when a newer version
// exists (self_update.h installs it).

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace tim {

inline constexpr const char* latest_release_url =
    "https://api.github.com/repos/sebsebseb1982/the-incredible-machine-recomp/releases/latest";
// Where the files of a release are: nothing is downloaded from another place.
inline constexpr const char* release_download_prefix =
    "https://github.com/sebsebseb1982/the-incredible-machine-recomp/releases/download/";
inline constexpr const char* releases_page =
    "https://github.com/sebsebseb1982/the-incredible-machine-recomp/releases";

struct Version {
    int major = 0;
    int minor = 0;
    int patch = 0;

    auto operator<=>(const Version&) const = default;
    std::string text() const; // "1.79.0"
};
// "1.79.0" or "v1.79.0"; nothing for anything else, such as the builds that are
// not releases ("dev-15cd307").
std::optional<Version> parse_version(std::string_view text);

struct ReleaseAsset {
    std::string name;
    std::string url;
    std::uint64_t size = 0;
};
struct ReleaseInfo {
    Version version;
    std::string url; // Its page.
    std::vector<ReleaseAsset> assets;
};
// The answer of the GitHub API for the latest release; nothing without a valid
// version. Files without a name or an address are left out.
std::optional<ReleaseInfo> parse_latest_release(std::string_view json);

} // namespace tim
