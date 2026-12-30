#pragma once
// Addition of the port: the game installs a newer release by itself. Made for
// crusader-no-remorse-decomp, a port of the same author, by way of 3d-ultra-minigolf-recomp.
//
// What a release holds (.github/workflows/release.yml): one archive per system,
// "the-incredible-machine-X.Y.Z-windows-x64.zip" or "...-linux-x64.tar.gz", with a folder
// of the same name inside (the executables, README.md, licenses/,
// data/PUT_GAME_DATA_HERE.txt), and SHA256SUMS. The archive of the handhelds,
// "...-portmaster-aarch64.zip", has the layout of PortMaster: the folder is "tim-recomp",
// and the launcher beside it, which belongs elsewhere on the console, is not installed.
//
// The steps, on a thread of their own (SelfUpdater):
//   1. SHA256SUMS of the release is read; the archive of this system is downloaded to
//      <install>/.update/ and its SHA-256 compared with it. Only addresses under
//      release_download_prefix are used.
//   2. The files to install (install_path: everything but data/, where the original game
//      is, and conf/, where handhelds keep the progress) are written to
//      <install>/.update/files/. The running executable must be among them; when it was
//      renamed, that of the archive takes its name.
//   3. Each is swapped in: the file it replaces is renamed "<name>.old" (Windows lets a
//      running executable be renamed, not overwritten), then the new one takes its place.
//      Any failure puts everything back.
//   4. The names of the ".old" files go to <install>/.update-backup.txt. The program
//      starts again (process.h), and the new version deletes them (clean_after_update).
//      If it does not start, the old files can be renamed back.
//
// The checksum comes from the same place as the archive: it protects against a broken
// download, not against a release that was tampered with.

#include "archive.h"
#include "release.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

namespace tim {

inline constexpr const char* checksums_asset = "SHA256SUMS";

// The names of files are UTF-8 here, whatever the system uses.
std::string utf8_name(const std::filesystem::path& path);

// The end of the name of the archive made for this system, null where the releases have
// none.
const char* platform_archive_suffix();
ArchiveFormat archive_format_of(std::string_view archive_name);

// The archive of a release for `suffix`, and its SHA256SUMS; none when absent or not under
// release_download_prefix.
std::optional<ReleaseAsset> pick_archive(const ReleaseInfo& release, std::string_view suffix);
std::optional<ReleaseAsset> pick_checksums(const ReleaseInfo& release);
bool is_trusted_download_url(std::string_view url);

// The digest `sums` ("<hex>  <name>" or "<hex> *<name>" lines, as sha256sum writes them)
// gives for `name`, in lower case; none when absent or malformed.
std::optional<std::string> checksum_of(std::string_view sums, std::string_view name);

// Where a file of the archive is installed, relative to the install folder. None for what
// is not installed: data/, conf/, what is beside the folder of the package, folders and odd
// paths ("..", absolute, drives, hidden files).
std::optional<std::string> install_path(std::string_view archive_path);

// Whether files can be created and renamed in `install_dir`.
bool install_dir_writable(const std::filesystem::path& install_dir);

// At each start: removes what an update left (the ".old" files it listed, the staging
// folder). Returns how many files remain, still in use.
int clean_after_update(const std::filesystem::path& install_dir);

enum class UpdatePhase { Idle, Downloading, Installing, Done, Failed };
enum class UpdateFailure { None, NoPackage, Download, Checksum, Install };

struct UpdateStatus {
    UpdatePhase phase = UpdatePhase::Idle;
    std::uint64_t done = 0; // Bytes, while downloading.
    std::uint64_t total = 0;
    UpdateFailure failure = UpdateFailure::None;
    std::string detail; // For the log.
};

// The network (http_get.h): the body at an address, and a file downloaded; `progress` gets
// the bytes written so far and returns false to stop.
struct UpdateHooks {
    std::function<std::optional<std::string>(const std::string& url)> fetch;
    std::function<bool(const std::string& url, const std::filesystem::path& file,
                       std::uint64_t expected_size,
                       const std::function<bool(std::uint64_t)>& progress)>
        download;
};

class SelfUpdater {
public:
    // `executable`: the file of the running program, replaced by the update. Its folder is
    // the install folder. `suffix`: platform_archive_suffix().
    SelfUpdater(UpdateHooks hooks, const std::filesystem::path& executable, std::string suffix);
    ~SelfUpdater();
    SelfUpdater(const SelfUpdater&) = delete;
    SelfUpdater& operator=(const SelfUpdater&) = delete;

    // Whether `release` has an archive for this system and its checksum.
    bool can_install(const ReleaseInfo& release) const;
    // Starts the steps above; `synchronous` runs them here (tests). Does nothing while
    // running or once done; can be called again after a failure.
    void start(const ReleaseInfo& release, bool synchronous = false);
    // Stops the download. The installation, once begun, runs to its end.
    void cancel();
    UpdateStatus status() const;

private:
    struct State;
    struct Job {
        UpdateHooks hooks;
        std::filesystem::path install_dir;
        std::string exe_name;
        std::string suffix;
    };
    static void run(const std::shared_ptr<State>& state, const Job& job,
                    const ReleaseInfo& release);
    static void install(State& state, const Job& job, const ReleaseInfo& release);

    Job job_;
    std::shared_ptr<State> state_;
    std::thread thread_;
};

} // namespace tim
