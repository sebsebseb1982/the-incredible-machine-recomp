#pragma once

#include "game/session.h"
#include "update/self_update.h"
#include "update/update_checker.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace tim {

// Addition of the port: tells the player about a newer release and installs it, with the
// windows of the game and only on its control panel. Nothing goes online before the player
// agrees, nothing is installed without another agreement.
class Updates {
public:
    struct Setup {
        UpdateHooks hooks;
        std::string version;              // Of this program.
        std::filesystem::path executable; // Replaced by an update; empty when unknown.
        std::string suffix;               // platform_archive_suffix().
        std::filesystem::path settings;   // Keeps the answer; empty to ask at each start.
        std::function<void(const std::string& url)> open_page;
    };

    explicit Updates(Setup setup);

    // At each picture: asks, announces and follows the download when it is time to.
    void update(Session& session);
    // When the player asks for it: the new release, or the first question again.
    void show(Session& session);
    // One line for the control panel, empty when there is nothing new.
    std::string notice() const;
    // The new version is in place: the program must start again.
    bool restarts() const noexcept { return restarts_; }

private:
    void read_settings();
    void write_settings() const;
    void ask_consent(Session& session, bool announces);
    void announce(Session& session);
    void offer(Session& session, const ReleaseInfo& release);
    void follow(Session& session);

    Setup setup_;
    UpdateChecker checker_;
    SelfUpdater updater_;
    std::optional<bool> consent_; // Unknown before the first answer.
    bool announces_ = false;      // Tells the result of the search, even when nothing is new.
    bool offered_ = false;
    bool installing_ = false;
    bool cancelled_ = false;
    bool restarts_ = false;
    ReleaseInfo release_; // Being installed.
};

} // namespace tim
