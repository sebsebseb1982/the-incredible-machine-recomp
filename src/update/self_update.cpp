#include "self_update.h"

#include "core/file_io.h"
#include "core/sha256.h"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <iostream>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace tim {

namespace fs = std::filesystem;

namespace {

constexpr const char* staging_name = ".update";
constexpr const char* backup_list = ".update-backup.txt";
constexpr std::uint64_t max_package = 128u << 20; // Bytes, the archive as downloaded.
// The game in the archive of a release (.github/workflows/ci.yml).
constexpr std::string_view package_exe_names[] = {"tim-recomp.exe", "tim-recomp",
                                                  "tim-recomp.aarch64"};

fs::path native_path(std::string_view utf8) {
    return fs::path(std::u8string(utf8.begin(), utf8.end()));
}

bool ends_with(std::string_view text, std::string_view end) {
    // Not std::string_view::ends_with: GCC 11 inlines it with a wrong warning
    // (-Wstringop-overread).
    return text.size() >= end.size() && std::equal(end.rbegin(), end.rend(), text.rbegin());
}

std::vector<std::string> split(std::string_view text, char separator) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (;;) {
        const auto end = text.find(separator, start);
        parts.emplace_back(text.substr(start, end == text.npos ? end : end - start));
        if (end == text.npos) {
            return parts;
        }
        start = end + 1;
    }
}

std::string_view trim_end(std::string_view line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
        line.remove_suffix(1);
    }
    return line;
}

// Why an update stops.
struct Failure : std::runtime_error {
    Failure(UpdateFailure reason_, const std::string& detail)
        : std::runtime_error(detail), reason(reason_) {}
    UpdateFailure reason;
};

// A file swapped in, and the one it replaced, renamed aside (empty when it is new).
struct Swapped {
    fs::path target;
    fs::path backup;
};

void roll_back(const std::vector<Swapped>& done) {
    for (auto it = done.rbegin(); it != done.rend(); ++it) {
        std::error_code ignored;
        fs::remove(it->target, ignored);
        if (!it->backup.empty()) {
            fs::rename(it->backup, it->target, ignored);
        }
    }
}

// Moves the staged files over the installed ones, all of them or none. Returns the ".old"
// files made.
std::vector<fs::path> swap_in(const fs::path& staged_root, const fs::path& install_dir,
                              const std::vector<std::string>& files) {
    std::vector<Swapped> done;
    done.reserve(files.size());
    std::vector<fs::path> backups;
    try {
        for (const auto& name : files) {
            Swapped entry{install_dir / native_path(name), {}};
            std::error_code error;
            fs::create_directories(entry.target.parent_path(), error);
            if (fs::exists(entry.target, error)) {
                entry.backup = entry.target;
                entry.backup += ".old";
                fs::remove(entry.backup, error); // Left by an earlier update.
                error.clear();
                fs::rename(entry.target, entry.backup, error);
                if (error) {
                    throw Failure(UpdateFailure::Install,
                                  "impossible de renommer " + name + ": " + error.message());
                }
                backups.push_back(entry.backup);
            }
            done.push_back(entry);
            error.clear();
            fs::rename(staged_root / native_path(name), entry.target, error);
            if (error) {
                throw Failure(UpdateFailure::Install,
                              "impossible de mettre en place " + name + ": " + error.message());
            }
        }
    } catch (...) {
        roll_back(done);
        throw;
    }
    return backups;
}

// Writes the files to install in `staged_root` and returns their names, the executable
// last: a failure before it leaves the old one.
std::vector<std::string> unpack(const Bytes& package, ArchiveFormat format,
                                const fs::path& staged_root, const std::string& exe_name) {
    std::vector<std::string> files;
    const auto read = read_archive(package, format, [&](ArchiveEntry& entry) {
        const auto name = entry.directory ? std::nullopt : install_path(entry.path);
        if (!name) {
            return true;
        }
        const auto out = staged_root / native_path(*name);
        write_file_bytes(out, entry.data, true);
        if (entry.executable) {
            std::error_code ignored;
            fs::permissions(out,
                            fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                            fs::perm_options::add, ignored);
        }
        files.push_back(*name);
        return true;
    });
    if (!read.ok) {
        throw Failure(UpdateFailure::Install, read.error);
    }
    if (std::ranges::find(files, exe_name) == files.end()) {
        // The player renamed it.
        const auto packaged = std::ranges::find_first_of(files, package_exe_names);
        if (packaged == files.end()) {
            throw Failure(UpdateFailure::Install, "l'archive ne contient pas " + exe_name);
        }
        fs::rename(staged_root / native_path(*packaged), staged_root / native_path(exe_name));
        *packaged = exe_name;
    }
    std::ranges::stable_partition(files, [&](const auto& name) { return name != exe_name; });
    return files;
}

} // namespace

std::string utf8_name(const fs::path& path) {
    const auto name = path.generic_u8string();
    return {name.begin(), name.end()};
}

const char* platform_archive_suffix() {
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    return "-windows-x64.zip";
#elif defined(__linux__) && defined(__x86_64__)
    return "-linux-x64.tar.gz";
#elif defined(__linux__) && defined(__aarch64__)
    return "-portmaster-aarch64.zip";
#else
    return nullptr;
#endif
}

ArchiveFormat archive_format_of(std::string_view archive_name) {
    return ends_with(archive_name, ".zip") ? ArchiveFormat::Zip : ArchiveFormat::TarGz;
}

bool is_trusted_download_url(std::string_view url) {
    const std::string_view prefix = release_download_prefix;
    // "..", a query or a fragment could lead elsewhere than the prefix says.
    return url.size() > prefix.size() && url.substr(0, prefix.size()) == prefix &&
           url.find("..") == url.npos && url.find_first_of("?#\\ ") == url.npos;
}

std::optional<ReleaseAsset> pick_archive(const ReleaseInfo& release, std::string_view suffix) {
    if (suffix.empty()) {
        return std::nullopt;
    }
    for (const auto& asset : release.assets) {
        if (ends_with(asset.name, suffix) && is_trusted_download_url(asset.url)) {
            return asset;
        }
    }
    return std::nullopt;
}

std::optional<ReleaseAsset> pick_checksums(const ReleaseInfo& release) {
    for (const auto& asset : release.assets) {
        if (asset.name == checksums_asset && is_trusted_download_url(asset.url)) {
            return asset;
        }
    }
    return std::nullopt;
}

std::optional<std::string> checksum_of(std::string_view sums, std::string_view name) {
    constexpr std::size_t digits = 64;
    for (const auto& raw : split(sums, '\n')) {
        const auto line = trim_end(raw);
        if (line.size() < digits + 2 || line[digits] != ' ') {
            continue;
        }
        auto file = line.substr(digits + 1);
        if (file.front() == '*' || file.front() == ' ') {
            file.remove_prefix(1);
        }
        if (file != name) {
            continue;
        }
        std::string digest(line.substr(0, digits));
        for (char& c : digest) {
            if (c >= 'A' && c <= 'F') {
                c = static_cast<char>(c - 'A' + 'a');
            }
            if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
                return std::nullopt;
            }
        }
        return digest;
    }
    return std::nullopt;
}

std::optional<std::string> install_path(std::string_view archive_path) {
    std::string path(archive_path);
    std::ranges::replace(path, '\\', '/');
    for (const char c : path) {
        if (static_cast<unsigned char>(c) < 0x20 || c == ':') {
            return std::nullopt;
        }
    }
    const auto parts = split(path, '/');
    for (const auto& part : parts) {
        // Among them: "..", what is absolute, and folders, which end with '/'.
        if (part.empty() || part.front() == '.' || ends_with(part, ".old")) {
            return std::nullopt;
        }
    }
    // The first part is the folder of the package.
    if (parts.size() < 2 || parts[1] == "data" || parts[1] == "conf") {
        return std::nullopt;
    }
    return path.substr(parts[0].size() + 1);
}

bool install_dir_writable(const fs::path& install_dir) {
    std::error_code error;
    const auto dir = install_dir / staging_name;
    fs::create_directories(dir, error);
    if (error) {
        return false;
    }
    const auto probe = dir / "probe";
    const auto moved = dir / "probe.moved";
    std::ofstream(probe) << 'x';
    fs::rename(probe, moved, error);
    const bool renamed = !error;
    fs::remove_all(dir, error);
    return renamed;
}

int clean_after_update(const fs::path& install_dir) {
    std::error_code error;
    fs::remove_all(install_dir / staging_name, error);
    const auto list = install_dir / backup_list;
    std::ifstream in(list);
    if (!in) {
        return 0;
    }
    std::vector<std::string> remaining;
    for (std::string raw; std::getline(in, raw);) {
        const std::string line(trim_end(raw));
        // Only the ".old" files under the folder, whatever the list says.
        if (line.empty() || !ends_with(line, ".old") || line.find("..") != line.npos ||
            line.front() == '/' || line.find(':') != line.npos) {
            continue;
        }
        fs::remove(install_dir / native_path(line), error);
        if (error) {
            remaining.push_back(line);
        }
    }
    in.close();
    if (remaining.empty()) {
        fs::remove(list, error);
    } else {
        std::ofstream out(list, std::ios::trunc);
        for (const auto& line : remaining) {
            out << line << '\n';
        }
    }
    return static_cast<int>(remaining.size());
}

// ---- SelfUpdater ----------------------------------------------------------

struct SelfUpdater::State {
    mutable std::mutex mutex;
    UpdateStatus status;
    std::atomic<bool> cancel{false};
};

SelfUpdater::SelfUpdater(UpdateHooks hooks, const fs::path& executable, std::string suffix)
    : job_{std::move(hooks), executable.parent_path(), utf8_name(executable.filename()),
           std::move(suffix)},
      state_(std::make_shared<State>()) {}

SelfUpdater::~SelfUpdater() {
    if (!thread_.joinable()) {
        return;
    }
    // While downloading, the thread ends by itself and keeps what it needs: a slow network
    // never holds the end of the game. The files, though, must all be swapped. The thread
    // starts to install under the mutex, and only when `cancel` is still false.
    bool installing = false;
    {
        const std::lock_guard lock(state_->mutex);
        state_->cancel = true;
        installing = state_->status.phase == UpdatePhase::Installing;
    }
    if (installing) {
        thread_.join();
    } else {
        thread_.detach();
    }
}

bool SelfUpdater::can_install(const ReleaseInfo& release) const {
    return pick_archive(release, job_.suffix) && pick_checksums(release) &&
           !job_.exe_name.empty() && !ends_with(job_.exe_name, ".old");
}

void SelfUpdater::start(const ReleaseInfo& release, bool synchronous) {
    {
        const std::lock_guard lock(state_->mutex);
        if (state_->status.phase != UpdatePhase::Idle &&
            state_->status.phase != UpdatePhase::Failed) {
            return;
        }
        state_->cancel = false;
        state_->status = {};
        state_->status.phase = UpdatePhase::Downloading;
    }
    if (thread_.joinable()) {
        thread_.join(); // Of an attempt that failed.
    }
    if (synchronous) {
        run(state_, job_, release);
    } else {
        thread_ = std::thread(run, state_, job_, release);
    }
}

void SelfUpdater::cancel() { state_->cancel = true; }

UpdateStatus SelfUpdater::status() const {
    const std::lock_guard lock(state_->mutex);
    return state_->status;
}

void SelfUpdater::run(const std::shared_ptr<State>& state, const Job& job,
                      const ReleaseInfo& release) {
    auto phase = UpdatePhase::Done;
    auto reason = UpdateFailure::None;
    std::string detail;
    try {
        install(*state, job, release);
    } catch (const Failure& failure) {
        phase = UpdatePhase::Failed;
        reason = failure.reason;
        detail = failure.what();
    } catch (const std::exception& error) {
        phase = UpdatePhase::Failed;
        reason = UpdateFailure::Install;
        detail = error.what();
    }
    std::error_code ignored;
    fs::remove_all(job.install_dir / staging_name, ignored);
    const std::lock_guard lock(state->mutex);
    state->status.phase = phase;
    state->status.failure = reason;
    state->status.detail = std::move(detail);
}

void SelfUpdater::install(State& state, const Job& job, const ReleaseInfo& release) {
    const auto archive = pick_archive(release, job.suffix);
    const auto sums_asset = pick_checksums(release);
    if (!archive || !sums_asset) {
        throw Failure(UpdateFailure::NoPackage,
                      "aucune archive pour ce système dans cette version");
    }

    // 1. Download.
    const auto sums = job.hooks.fetch(sums_asset->url);
    const auto expected = sums ? checksum_of(*sums, archive->name) : std::nullopt;
    if (!expected) {
        throw Failure(UpdateFailure::Download, "empreinte introuvable: " + archive->name);
    }
    const auto staging = job.install_dir / staging_name;
    std::error_code error;
    fs::remove_all(staging, error);
    fs::create_directories(staging / "files", error);
    if (error) {
        throw Failure(UpdateFailure::Install, "dossier temporaire refusé: " + error.message());
    }
    {
        const std::lock_guard lock(state.mutex);
        state.status.total = archive->size;
    }
    const auto package_file = staging / "package";
    const bool downloaded = job.hooks.download(archive->url, package_file, archive->size,
                                               [&state](std::uint64_t written) {
                                                   const std::lock_guard lock(state.mutex);
                                                   state.status.done = written;
                                                   return written <= max_package && !state.cancel;
                                               });
    if (!downloaded) {
        throw Failure(UpdateFailure::Download,
                      state.cancel ? "annulée" : "téléchargement interrompu: " + archive->url);
    }
    const auto package = read_file_bytes(package_file);
    if (const auto digest = sha256_hex(package); digest != *expected) {
        throw Failure(UpdateFailure::Checksum,
                      "empreinte de " + archive->name + ": " + digest + ", attendue: " + *expected);
    }

    // From here, the destructor waits for the end.
    {
        const std::lock_guard lock(state.mutex);
        if (state.cancel) {
            throw Failure(UpdateFailure::Download, "annulée");
        }
        state.status.phase = UpdatePhase::Installing;
    }

    // 2. Unpack, then 3. swap in.
    const auto files =
        unpack(package, archive_format_of(archive->name), staging / "files", job.exe_name);
    const auto backups = swap_in(staging / "files", job.install_dir, files);

    // 4. List what the next start deletes.
    std::ofstream out(job.install_dir / backup_list, std::ios::trunc);
    for (const auto& backup : backups) {
        out << utf8_name(backup.lexically_relative(job.install_dir)) << '\n';
    }
}

} // namespace tim
