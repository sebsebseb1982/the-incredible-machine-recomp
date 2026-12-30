// The self-update (update/self_update.hpp) without network nor game data:
// DEFLATE, zip and tar.gz, the choice of what is installed, and the
// whole install in a scratch folder, with its rollback.
// The archives are made by tests/make_update_fixtures.py.

#include "core/sha256.h"
#include "update/self_update.h"
#include "update/update_checker.h"
#include "update_fixtures.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace tim;
namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

// The same text as the script's.
std::string exe_text(const std::string& tag) {
    std::string s = tag + "\n";
    for (int i = 0; i < 120; ++i) s += "line " + std::to_string(i * i) + " of the new executable\n";
    return s;
}

std::string bytes_text(const std::vector<std::uint8_t>& v) {
    return std::string(v.begin(), v.end());
}

std::string read_text(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

void write_text(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

template <std::size_t N> std::vector<std::uint8_t> vec(const std::uint8_t (&a)[N]) {
    return std::vector<std::uint8_t>(a, a + N);
}

std::map<std::string, ArchiveEntry> entries_of(const std::vector<std::uint8_t>& archive,
                                               ArchiveFormat format, std::string* error = nullptr) {
    std::map<std::string, ArchiveEntry> out;
    const ArchiveResult result = read_archive(archive, format, [&](ArchiveEntry& e) {
        out[e.path] = e;
        return true;
    });
    if (error) *error = result.ok ? "" : result.error;
    return out;
}

void check_inflate() {
    std::string text;
    for (int i = 0; i < 400; ++i) {
        text += std::to_string(i) + ":";
        for (int k = 0; k < i % 7; ++k) text += "abc";
        text += "\n";
    }
    const auto out = inflate_raw(deflated, sizeof deflated, 1 << 20);
    check(out && bytes_text(*out) == text, "inflate: dynamic Huffman");
    const auto fixed = inflate_raw(deflated_fixed, sizeof deflated_fixed, 1000);
    check(fixed && bytes_text(*fixed) == "hello hello hello hello",
          "inflate: fixed Huffman, a copy over itself");
    const auto stored = inflate_raw(deflated_stored, sizeof deflated_stored, 1000);
    check(stored && bytes_text(*stored) == "stored block", "inflate: stored block");
    check(!inflate_raw(deflated, sizeof deflated, text.size() - 1), "inflate: bounded output");
    check(!inflate_raw(deflated, sizeof deflated / 2, 1 << 20), "inflate: cut stream");
    std::vector<std::uint8_t> broken = vec(deflated);
    for (std::size_t i = 4; i < broken.size(); i += 7) broken[i] ^= 0x5A;
    (void)inflate_raw(broken.data(), broken.size(), 1 << 20); // must not crash, whatever it returns
    check(!inflate_raw(nullptr, 0, 100), "inflate: nothing");
    check(crc32(reinterpret_cast<const std::uint8_t*>("123456789"), 9) == 0xCBF43926u, "crc32");
}

void check_zip() {
    std::string error;
    auto zip = entries_of(vec(zip_archive), ArchiveFormat::Zip, &error);
    check(error.empty() && zip.size() == 7, "zip: entries");
    check(zip.count("pkg/") && zip["pkg/"].directory, "zip: a folder");
    check(zip["pkg/README.md"].data.size() == 9 &&
              bytes_text(zip["pkg/README.md"].data) == "readme 2\n",
          "zip: deflated entry");
    check(bytes_text(zip["pkg/tim-recomp.exe"].data) == exe_text("NEWEXE"), "zip: the executable");
    check(bytes_text(zip["pkg/data/PUT_GAME_DATA_HERE.txt"].data) == "put the data here\n",
          "zip: stored entry");
    check(zip["pkg/tim-recomp.exe"].executable && !zip["pkg/README.md"].executable, "zip: modes");

    std::vector<std::uint8_t> corrupt = vec(zip_archive);
    corrupt[corrupt.size() / 3] ^= 0xFF; // inside an entry
    check(!read_archive(corrupt, ArchiveFormat::Zip, [](ArchiveEntry&) { return true; }).ok,
          "zip: a corrupt entry is refused");
    check(!read_archive({}, ArchiveFormat::Zip, [](ArchiveEntry&) { return true; }).ok,
          "zip: empty");
    std::vector<std::uint8_t> cut(vec(zip_archive));
    cut.resize(cut.size() - 30);
    check(!read_archive(cut, ArchiveFormat::Zip, [](ArchiveEntry&) { return true; }).ok,
          "zip: cut");
    int seen = 0;
    check(!read_archive(
               vec(zip_archive), ArchiveFormat::Zip,
               [&](ArchiveEntry&) {
                   return ++seen < 3;
               }).ok &&
              seen == 3,
          "zip: stopped by the caller");
}

void check_targz() {
    std::string error;
    auto tar = entries_of(vec(tar_gz_archive), ArchiveFormat::TarGz, &error);
    check(error.empty() && tar.size() == 8, "tar.gz: entries");
    check(tar.count("pkg/") && tar["pkg/"].directory, "tar.gz: a folder");
    check(bytes_text(tar["pkg/tim-data.exe"].data) == exe_text("NEWTOOL"), "tar.gz: an executable");
    check(tar["pkg/tim-recomp.exe"].executable && !tar["pkg/README.md"].executable,
          "tar.gz: modes");
    const std::string long_path =
        "pkg/licenses/" + std::string(90, 'd') + "/" + std::string(40, 'f') + ".txt";
    check(tar.count(long_path) && bytes_text(tar[long_path].data) == "abc",
          "tar.gz: a path split in prefix and name");
    std::vector<std::uint8_t> corrupt = vec(tar_gz_archive);
    corrupt[corrupt.size() / 2] ^= 0x10;
    check(!read_archive(corrupt, ArchiveFormat::TarGz, [](ArchiveEntry&) { return true; }).ok,
          "tar.gz: corrupt");
    check(!read_archive(vec(zip_archive), ArchiveFormat::TarGz, [](ArchiveEntry&) { return true; })
               .ok,
          "tar.gz: not a gzip");
}

void check_selection() {
    check(install_path("pkg/tim-recomp.exe") == "tim-recomp.exe", "path: executable");
    check(install_path("pkg/README.md") == "README.md", "path: readme");
    check(install_path("pkg/licenses/SDL2.txt") == "licenses/SDL2.txt", "path: licenses");
    check(install_path("pkg/pictures/map001.json") == "pictures/map001.json",
          "path: another folder");
    check(!install_path("pkg/data/PUT_GAME_DATA_HERE.txt"), "path: data/ is never touched");
    check(!install_path("pkg/data/RESOURCE.MAP/x"), "path: no game data");
    check(!install_path("pkg/conf/TIM.CFG"), "path: conf/ is never touched");
    check(!install_path("pkg/../evil.txt") && !install_path("../x/y.txt") &&
              !install_path("pkg/licenses/../../x"),
          "path: no '..'");
    check(!install_path("/etc/passwd") && !install_path("C:/Windows/x.dll") &&
              !install_path("pkg/C:/x") && !install_path("pkg\\..\\x"),
          "path: not absolute, no drive");
    check(!install_path("pkg/.update-backup.txt") && !install_path("pkg/.hidden") &&
              !install_path("pkg/x.exe.old"),
          "path: no hidden, no .old");
    check(!install_path("pkg/") && !install_path("") && !install_path("file.txt") &&
              !install_path("pkg//a"),
          "path: odd ones");
    check(install_path("pkg\\licenses\\SDL2.txt") == "licenses/SDL2.txt", "path: backslashes");

    check(is_trusted_download_url(std::string(release_download_prefix) + "v1.80.0/x.zip"),
          "url: trusted");
    check(!is_trusted_download_url("https://example.org/x.zip") &&
              !is_trusted_download_url(std::string(release_download_prefix) + "../../x") &&
              !is_trusted_download_url(std::string(release_download_prefix) + "v1/x.zip?token=1") &&
              !is_trusted_download_url("http://github.com/sebsebseb1982/"
                                       "the-incredible-machine-recomp/releases/download/v1/x"),
          "url: untrusted");

    const std::string sums = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789ABCDEF  "
                             "the-incredible-machine-1.80.0-linux-x64.tar.gz\n"
                             "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210 "
                             "*the-incredible-machine-1.80.0-windows-x64.zip\r\n"
                             "short  x\n";
    check(checksum_of(sums, "the-incredible-machine-1.80.0-linux-x64.tar.gz") ==
              "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
          "sums: text mode, lower case");
    check(checksum_of(sums, "the-incredible-machine-1.80.0-windows-x64.zip") ==
              "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210",
          "sums: binary mode, CRLF");
    check(!checksum_of(sums, "other.zip") && !checksum_of(sums, "x") && !checksum_of("", "x"),
          "sums: absent");

    const auto release = parse_latest_release(
        R"({"tag_name": "v1.80.0", "html_url": "https://example.org/r", "assets": [
        {"name": "the-incredible-machine-1.80.0-windows-x64.zip", "size": 1778,
         "browser_download_url": "https://github.com/sebsebseb1982/the-incredible-machine-recomp/releases/download/v1.80.0/the-incredible-machine-1.80.0-windows-x64.zip"},
        {"name": "the-incredible-machine-1.80.0-linux-x64.tar.gz", "size": 5,
         "browser_download_url": "https://evil.example/x.tar.gz"},
        {"name": "SHA256SUMS", "size": 300,
         "browser_download_url": "https://github.com/sebsebseb1982/the-incredible-machine-recomp/releases/download/v1.80.0/SHA256SUMS"},
        {"name": "no-url"}, 7]})");
    check(release && release->assets.size() == 3 && release->assets[0].size == 1778,
          "release: assets");
    if (!release) return;
    check(pick_archive(*release, "-windows-x64.zip") &&
              pick_archive(*release, "-windows-x64.zip")->size == 1778,
          "release: the archive of the system");
    check(!pick_archive(*release, "-linux-x64.tar.gz"),
          "release: an archive from elsewhere is not used");
    check(!pick_archive(*release, "") && !pick_archive(*release, "-aarch64.zip"),
          "release: no archive");
    check(pick_checksums(*release).has_value(), "release: the checksums");
    check(archive_format_of("x-windows-x64.zip") == ArchiveFormat::Zip &&
              archive_format_of("x-linux-x64.tar.gz") == ArchiveFormat::TarGz,
          "release: formats");
}

// --- the whole install, in a scratch folder

struct Scratch {
    fs::path dir;
    Scratch() {
        dir = fs::temp_directory_path() /
              ("tim_update_test_" + std::to_string(std::time(nullptr)) + "_" +
               std::to_string(reinterpret_cast<std::uintptr_t>(this) & 0xFFFF));
        fs::remove_all(dir);
        fs::create_directories(dir);
    }
    ~Scratch() {
        std::error_code ignored;
        fs::remove_all(dir, ignored);
    }
};

// A release whose archive is `archive` (zip), with its sums.
struct FakeRelease {
    ReleaseInfo info;
    std::string sums;
    std::vector<std::uint8_t> archive;
    int fetches = 0, downloads = 0;
    bool fail_download = false, cancel_in_progress = false;
    UpdateHooks hooks;
    SelfUpdater* updater = nullptr;

    FakeRelease(std::vector<std::uint8_t> bytes, const std::string& claimed_digest = {})
        : archive(std::move(bytes)) {
        const std::string name = "the-incredible-machine-1.80.0-windows-x64.zip";
        const std::string base = std::string(release_download_prefix) + "v1.80.0/";
        info.version = Version{1, 80, 0};
        info.assets = {{name, base + name, archive.size()},
                       {"SHA256SUMS", base + "SHA256SUMS", 100}};
        sums = (claimed_digest.empty() ? sha256_hex(archive) : claimed_digest) + "  " + name + "\n";
        hooks.fetch = [this](const std::string& url) -> std::optional<std::string> {
            ++fetches;
            if (url.ends_with("SHA256SUMS")) return sums;
            return std::nullopt;
        };
        hooks.download = [this](const std::string&, const fs::path& file, std::uint64_t,
                                const std::function<bool(std::uint64_t)>& progress) {
            ++downloads;
            if (fail_download) return false;
            std::ofstream(file, std::ios::binary)
                .write(reinterpret_cast<const char*>(archive.data()),
                       static_cast<std::streamsize>(archive.size()));
            if (cancel_in_progress && updater) updater->cancel();
            return progress(archive.size());
        };
    }
};

void make_install(const fs::path& dir) {
    write_text(dir / "tim-recomp.exe", "OLDEXE");
    write_text(dir / "tim-data.exe", "OLDTOOL");
    write_text(dir / "README.md", "readme 1\n");
    write_text(dir / "licenses/SDL2.txt", "OLD\n");
    write_text(dir / "licenses/old_only.txt", "kept\n");
    write_text(dir / "data/RESOURCE.MAP", "game data");
    write_text(dir / "data/TIM.CFG", "progress");
}

void check_install() {
    // The whole install.
    {
        Scratch scratch;
        make_install(scratch.dir);
        FakeRelease release(vec(zip_archive));
        SelfUpdater updater(release.hooks, scratch.dir / "tim-recomp.exe", "-windows-x64.zip");
        check(updater.can_install(release.info), "install: possible");
        updater.start(release.info, true);
        const UpdateStatus status = updater.status();
        check(status.phase == UpdatePhase::Done, "install: done");
        check(read_text(scratch.dir / "tim-recomp.exe") == exe_text("NEWEXE"),
              "install: new executable");
        check(read_text(scratch.dir / "tim-data.exe") == exe_text("NEWTOOL"), "install: new tool");
        check(read_text(scratch.dir / "README.md") == "readme 2\n", "install: new readme");
        check(read_text(scratch.dir / "licenses/SDL2.txt").starts_with("NEW LICENSE"),
              "install: new license");
        check(read_text(scratch.dir / "pictures/map001.json") == "{\"lamps\": []}\n",
              "install: a new folder");
        check(read_text(scratch.dir / "licenses/old_only.txt") == "kept\n",
              "install: other files are kept");
        check(read_text(scratch.dir / "data/RESOURCE.MAP") == "game data" &&
                  read_text(scratch.dir / "data/TIM.CFG") == "progress" &&
                  !fs::exists(scratch.dir / "data/PUT_GAME_DATA_HERE.txt"),
              "install: data/ is not touched");
        check(read_text(scratch.dir / "tim-recomp.exe.old") == "OLDEXE",
              "install: the old executable is kept aside");
        check(!fs::exists(scratch.dir / ".update"), "install: staging removed");
        const std::string list = read_text(scratch.dir / ".update-backup.txt");
        check(list.find("tim-recomp.exe.old") != std::string::npos &&
                  list.find("licenses/SDL2.txt.old") != std::string::npos,
              "install: the backups are listed");
        // The next start deletes them, and only them.
        write_text(scratch.dir / "mine.old", "not listed");
        check(clean_after_update(scratch.dir) == 0, "clean: nothing left");
        check(!fs::exists(scratch.dir / "tim-recomp.exe.old") &&
                  !fs::exists(scratch.dir / ".update-backup.txt") &&
                  fs::exists(scratch.dir / "mine.old") &&
                  read_text(scratch.dir / "tim-recomp.exe") == exe_text("NEWEXE"),
              "clean: the listed .old files go, not others");
    }
    // A wrong checksum: nothing changes.
    {
        Scratch scratch;
        make_install(scratch.dir);
        FakeRelease release(vec(zip_archive), std::string(64, '0'));
        SelfUpdater updater(release.hooks, scratch.dir / "tim-recomp.exe", "-windows-x64.zip");
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::Failed &&
                  updater.status().failure == UpdateFailure::Checksum,
              "checksum: refused");
        check(read_text(scratch.dir / "tim-recomp.exe") == "OLDEXE" &&
                  !fs::exists(scratch.dir / ".update") &&
                  !fs::exists(scratch.dir / "tim-recomp.exe.old"),
              "checksum: nothing changed, nothing left");
    }
    // Download failed, or cancelled.
    {
        Scratch scratch;
        make_install(scratch.dir);
        FakeRelease release(vec(zip_archive));
        release.fail_download = true;
        SelfUpdater updater(release.hooks, scratch.dir / "tim-recomp.exe", "-windows-x64.zip");
        updater.start(release.info, true);
        check(updater.status().failure == UpdateFailure::Download &&
                  !fs::exists(scratch.dir / ".update"),
              "download: failed");
        release.fail_download = false;
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::Done,
              "download: another attempt after a failure");
    }
    {
        Scratch scratch;
        make_install(scratch.dir);
        FakeRelease release(vec(zip_archive));
        SelfUpdater updater(release.hooks, scratch.dir / "tim-recomp.exe", "-windows-x64.zip");
        release.updater = &updater;
        release.cancel_in_progress = true;
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::Failed &&
                  read_text(scratch.dir / "tim-recomp.exe") == "OLDEXE",
              "download: cancelled, nothing installed");
    }
    // The program was renamed: the archive's executable goes in under that name, none other.
    {
        Scratch scratch;
        make_install(scratch.dir);
        fs::rename(scratch.dir / "tim-recomp.exe", scratch.dir / "Machine.exe");
        FakeRelease release(vec(zip_archive));
        SelfUpdater updater(release.hooks, scratch.dir / "Machine.exe", "-windows-x64.zip");
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::Done, "renamed: done");
        check(read_text(scratch.dir / "Machine.exe") == exe_text("NEWEXE") &&
                  read_text(scratch.dir / "Machine.exe.old") == "OLDEXE",
              "renamed: the new executable under the running one's name");
        check(!fs::exists(scratch.dir / "tim-recomp.exe") && !fs::exists(scratch.dir / ".update"),
              "renamed: no executable of the package's name beside it");
        check(read_text(scratch.dir / "tim-data.exe") == exe_text("NEWTOOL") &&
                  read_text(scratch.dir / "README.md") == "readme 2\n",
              "renamed: the other files as usual");
    }
    // A hostile path is not installed (and nothing lands outside).
    {
        Scratch scratch;
        make_install(scratch.dir);
        FakeRelease release(vec(evil_zip));
        SelfUpdater updater(release.hooks, scratch.dir / "tim-recomp.exe", "-windows-x64.zip");
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::Failed &&
                  !fs::exists(scratch.dir.parent_path() / "evil.txt") &&
                  !fs::exists(scratch.dir / "evil.txt"),
              "install: a '..' path is ignored");
    }
    // Rollback: the second file cannot be placed ("licenses" is a file here):
    // the first one, already replaced, comes back.
    {
        Scratch scratch;
        write_text(scratch.dir / "tim-recomp.exe", "OLDEXE");
        write_text(scratch.dir / "README.md", "readme 1\n");
        write_text(scratch.dir / "licenses", "a file, not a folder");
        FakeRelease release(vec(zip_archive));
        SelfUpdater updater(release.hooks, scratch.dir / "tim-recomp.exe", "-windows-x64.zip");
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::Failed &&
                  updater.status().failure == UpdateFailure::Install,
              "rollback: failed");
        check(read_text(scratch.dir / "README.md") == "readme 1\n" &&
                  read_text(scratch.dir / "tim-recomp.exe") == "OLDEXE" &&
                  !fs::exists(scratch.dir / "README.md.old") &&
                  !fs::exists(scratch.dir / ".update-backup.txt") &&
                  !fs::exists(scratch.dir / ".update"),
              "rollback: everything is back");
    }
    // tar.gz: the executable keeps its mode on a system that has one.
    {
        Scratch scratch;
        write_text(scratch.dir / "tim-recomp.exe", "OLDEXE");
        FakeRelease release(vec(tar_gz_archive));
        release.info.assets[0].name = "the-incredible-machine-1.80.0-linux-x64.tar.gz";
        release.info.assets[0].url =
            std::string(release_download_prefix) + "v1.80.0/" + release.info.assets[0].name;
        release.sums = sha256_hex(release.archive) + "  " + release.info.assets[0].name + "\n";
        SelfUpdater updater(release.hooks, scratch.dir / "tim-recomp.exe", "-linux-x64.tar.gz");
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::Done &&
                  read_text(scratch.dir / "tim-recomp.exe") == exe_text("NEWEXE"),
              "tar.gz: installed");
#ifndef _WIN32
        const auto perms = fs::status(scratch.dir / "tim-recomp.exe").permissions();
        check((perms & fs::perms::owner_exec) != fs::perms::none, "tar.gz: executable bit");
#endif
    }
    // A handheld: the package of PortMaster. The progress is beside the executable.
    {
        Scratch scratch;
        write_text(scratch.dir / "tim-recomp.aarch64", "OLDEXE");
        write_text(scratch.dir / "tim-data.aarch64", "OLDTOOL");
        write_text(scratch.dir / "conf/TIM.CFG", "progress");
        write_text(scratch.dir / "data/RESOURCE.MAP", "game data");
        FakeRelease release(vec(portmaster_zip));
        auto& asset = release.info.assets[0];
        asset.name = "the-incredible-machine-1.80.0-portmaster-aarch64.zip";
        asset.url = std::string(release_download_prefix) + "v1.80.0/" + asset.name;
        release.sums = sha256_hex(release.archive) + "  " + asset.name + "\n";
        SelfUpdater updater(release.hooks, scratch.dir / "tim-recomp.aarch64",
                            "-portmaster-aarch64.zip");
        check(updater.can_install(release.info), "handheld: possible");
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::Done, "handheld: done");
        check(read_text(scratch.dir / "tim-recomp.aarch64") == "NEWEXE\n" &&
                  read_text(scratch.dir / "tim-data.aarch64") == "NEWTOOL\n" &&
                  read_text(scratch.dir / "SHA256SUMS") == "sums 2\n",
              "handheld: new files");
        check(read_text(scratch.dir / "conf/TIM.CFG") == "progress" &&
                  read_text(scratch.dir / "data/RESOURCE.MAP") == "game data" &&
                  !fs::exists(scratch.dir / "data/PUT_GAME_DATA_HERE.txt"),
              "handheld: conf/ and data/ are not touched");
        check(!fs::exists(scratch.dir / "The Incredible Machine.sh"),
              "handheld: the launcher is not installed");
    }
    // A handheld where the program was renamed.
    {
        Scratch scratch;
        write_text(scratch.dir / "machine", "OLDEXE");
        FakeRelease release(vec(portmaster_zip));
        SelfUpdater updater(release.hooks, scratch.dir / "machine", "-windows-x64.zip");
        updater.start(release.info, true);
        check(updater.status().phase == UpdatePhase::Done &&
                  read_text(scratch.dir / "machine") == "NEWEXE\n",
              "handheld: renamed executable");
    }
    // The archive that this very program looks for, as release.yml names it.
    {
        const char* const suffix = platform_archive_suffix();
#if defined(__linux__) && defined(__aarch64__)
        check(suffix && std::string(suffix) == "-portmaster-aarch64.zip", "suffix: handhelds");
#elif defined(__linux__) && defined(__x86_64__)
        check(suffix && std::string(suffix) == "-linux-x64.tar.gz", "suffix: Linux");
#elif defined(_WIN32) && defined(_M_X64)
        check(suffix && std::string(suffix) == "-windows-x64.zip", "suffix: Windows");
#else
        (void)suffix;
#endif
    }
    // Without an archive for this system, or with a foreign one.
    {
        Scratch scratch;
        FakeRelease release(vec(zip_archive));
        SelfUpdater none(release.hooks, scratch.dir / "tim-recomp.exe", "");
        check(!none.can_install(release.info), "install: no archive for this system");
        none.start(release.info, true);
        check(none.status().failure == UpdateFailure::NoPackage,
              "install: nothing to do without a package");
    }
    // A second start does nothing; the folder's rights.
    {
        Scratch scratch;
        make_install(scratch.dir);
        FakeRelease release(vec(zip_archive));
        SelfUpdater updater(release.hooks, scratch.dir / "tim-recomp.exe", "-windows-x64.zip");
        updater.start(release.info, true);
        updater.start(release.info, true);
        check(release.downloads == 1, "install: started once");
        check(install_dir_writable(scratch.dir) &&
                  !install_dir_writable(scratch.dir / "tim-recomp.exe"),
              "install: writable folder");
    }
    // On a thread of its own, the end can be waited for.
    {
        Scratch scratch;
        make_install(scratch.dir);
        FakeRelease release(vec(zip_archive));
        {
            SelfUpdater updater(release.hooks, scratch.dir / "tim-recomp.exe", "-windows-x64.zip");
            updater.start(release.info);
            for (int i = 0; i < 500 && updater.status().phase != UpdatePhase::Done; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            check(updater.status().phase == UpdatePhase::Done, "thread: done");
        }
        check(read_text(scratch.dir / "tim-recomp.exe") == exe_text("NEWEXE"), "thread: installed");
    }
}

void check_versions() {
    check(parse_version("v1.80.0") == Version{1, 80, 0} &&
              parse_version("0.2.10") > Version{0, 2, 9},
          "version: releases");
    check(!parse_version("dev") && !parse_version("dev-15cd307") && !parse_version("1.2") &&
              !parse_version("1.2.3-beta") && !parse_version(""),
          "version: other builds");
}

void check_checker() {
    using State = UpdateChecker::State;
    const auto look = [](const char* version, std::optional<std::string> answer) {
        UpdateChecker checker([&](const std::string&) { return answer; }, version);
        checker.start();
        for (int i = 0; i < 500 && checker.state() == State::Checking; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return std::pair(checker.state(), checker.release());
    };
    const std::string answer = R"({"tag_name": "v1.80.0", "assets": []})";
    const auto [state, release] = look("1.79.3", answer);
    check(state == State::Available && release && release->version == Version{1, 80, 0},
          "checker: a newer release");
    check(look("1.80.0", answer).first == State::UpToDate, "checker: the same release");
    check(look("1.81.0", answer).first == State::UpToDate, "checker: an older release");
    check(look("1.79.3", std::nullopt).first == State::Failed, "checker: no network");
    check(look("1.79.3", "{\"message\": \"rate limit\"}").first == State::Failed,
          "checker: another answer");
    check(look("dev", answer).first == State::Idle, "checker: not a release");
}

} // namespace

int main() {
    check_versions();
    check_checker();
    check_inflate();
    check_zip();
    check_targz();
    check_selection();
    check_install();
    std::printf(failures ? "%d failure(s)\n" : "all checks passed\n", failures);
    return failures ? 1 : 0;
}
