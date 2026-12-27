#include "updates.h"

#include "core/file_io.h"

#include <algorithm>
#include <exception>
#include <iostream>
#include <string_view>
#include <system_error>
#include <utility>

namespace tim {
namespace {

constexpr std::string_view setting = "check_updates=";

std::string failure_text(UpdateFailure failure) {
    switch (failure) {
    case UpdateFailure::NoPackage: return "This release has no file for this system.";
    case UpdateFailure::Download: return "The download failed.";
    case UpdateFailure::Checksum: return "The downloaded file is damaged.";
    case UpdateFailure::Install: return "The files of the game could not be replaced.";
    case UpdateFailure::None: break;
    }
    return {};
}

} // namespace

Updates::Updates(Setup setup)
    : setup_(std::move(setup)), checker_(setup_.hooks.fetch, setup_.version),
      updater_(setup_.hooks, setup_.executable, setup_.suffix) {
    read_settings();
    if (consent_.value_or(false)) {
        checker_.start();
    }
}

void Updates::read_settings() {
    std::error_code error;
    if (!std::filesystem::is_regular_file(setup_.settings, error)) {
        return;
    }
    try {
        const auto bytes = read_file_bytes(setup_.settings);
        const std::string text(bytes.begin(), bytes.end());
        if (const auto place = text.find(setting); place != text.npos) {
            consent_ = text.compare(place + setting.size(), 3, "yes") == 0;
        }
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
    }
}

void Updates::write_settings() const {
    if (setup_.settings.empty()) {
        return;
    }
    const auto text = std::string(setting) + (*consent_ ? "yes" : "no") + "\n";
    try {
        write_file_bytes(setup_.settings, Bytes(text.begin(), text.end()), true);
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n'; // Asked again at the next start.
    }
}

void Updates::update(Session& session) {
    if (installing_) {
        follow(session);
        return;
    }
    if (restarts_ || !checker_.supported() || session.screen() != Session::Screen::Panel ||
        session.dialog()) {
        return;
    }
    if (!consent_) {
        ask_consent(session, false);
    } else if (const auto release = checker_.release(); release && !offered_) {
        offer(session, *release);
    } else if (announces_) {
        announce(session);
    }
}

void Updates::show(Session& session) {
    if (installing_ || !checker_.supported() || session.screen() != Session::Screen::Panel ||
        session.dialog()) {
        return;
    }
    if (const auto release = checker_.release()) {
        offer(session, *release);
    } else {
        ask_consent(session, true);
    }
}

std::string Updates::notice() const {
    const auto release = checker_.release();
    return release ? "Version " + release->version.text() + " is available: press U" : "";
}

void Updates::ask_consent(Session& session, bool announces) {
    session.ask("UPDATES",
                "Ask GitHub for a new version at each start?  Nothing is installed without "
                "your agreement.",
                "YES", "NO", [this, announces](bool yes) {
                    consent_ = yes;
                    write_settings();
                    announces_ = yes && announces;
                    if (yes) {
                        checker_.start();
                    }
                });
}

void Updates::announce(Session& session) {
    switch (checker_.state()) {
    case UpdateChecker::State::UpToDate:
        session.ask("UPDATES", "Version " + setup_.version + " is the latest one.", "CONTINUE", "",
                    {});
        break;
    case UpdateChecker::State::Failed:
        session.ask("UPDATES", "GitHub did not answer.", "CONTINUE", "", {});
        break;
    default: return; // Not known yet.
    }
    announces_ = false;
}

void Updates::offer(Session& session, const ReleaseInfo& release) {
    offered_ = true;
    announces_ = false;
    const auto text = "Version " + release.version.text() + " is available.  ";
    if (updater_.can_install(release) && install_dir_writable(setup_.executable.parent_path())) {
        session.ask("NEW VERSION", text + "Do you want to install it?  The game will start again.",
                    "INSTALL", "LATER", [this, release](bool yes) {
                        if (yes) {
                            release_ = release;
                            installing_ = true;
                            cancelled_ = false;
                            updater_.start(release_);
                        }
                    });
    } else {
        session.ask("NEW VERSION", text + "It has to be installed from its web page.", "WEB PAGE",
                    "LATER", [this, url = release.url](bool yes) {
                        if (yes) {
                            setup_.open_page(url);
                        }
                    });
    }
}

void Updates::follow(Session& session) {
    const auto status = updater_.status();
    std::string text;
    std::string button = "CANCEL";
    switch (status.phase) {
    case UpdatePhase::Idle: return;
    case UpdatePhase::Done:
        installing_ = false;
        restarts_ = true;
        return;
    case UpdatePhase::Failed:
        installing_ = false;
        if (!cancelled_) {
            std::cerr << "Mise à jour impossible: " << status.detail << '\n';
            session.ask("UPDATE FAILED",
                        failure_text(status.failure) + "  The installed version was not changed.",
                        "WEB PAGE", "CLOSE", [this](bool yes) {
                            if (yes) {
                                setup_.open_page(release_.url);
                            }
                        });
        }
        return;
    case UpdatePhase::Downloading: {
        if (cancelled_) {
            return; // The network may take a while to notice.
        }
        const auto total = std::max<std::uint64_t>(status.total, 1);
        const auto percentage = std::min<std::uint64_t>(status.done * 100 / total, 100);
        text = "Downloading version " + release_.version.text() + "...  " +
               std::to_string(percentage) + "%";
        break;
    }
    case UpdatePhase::Installing: // Too late to cancel, and soon over.
        text = "Installing version " + release_.version.text() + "...";
        button = "WAIT";
        break;
    }
    if (!session.dialog() || session.dialog()->text != text) {
        session.ask("UPDATE", text, button, "", [this](bool) {
            updater_.cancel();
            cancelled_ = true;
        });
    }
}

} // namespace tim
