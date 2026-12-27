#pragma once
// Addition of the port: asks GitHub, in a thread of its own, whether a newer release of the
// port exists. Never started without the consent of the player.

#include "release.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace tim {

class UpdateChecker {
public:
    // Gives the body found at an address, or nothing if that fails.
    using Fetch = std::function<std::optional<std::string>(const std::string& url)>;
    enum class State { Idle, Checking, UpToDate, Available, Failed };

    // `version` is that of this program: only a release looks for updates.
    UpdateChecker(Fetch fetch, std::string_view version);

    bool supported() const noexcept { return version_.has_value(); }
    void start(); // Nothing while it is already checking.
    State state() const;
    // The newer release, when the state is Available.
    std::optional<ReleaseInfo> release() const;

private:
    // Kept by the thread too: a slow network never holds the end of the game.
    struct Shared;

    Fetch fetch_;
    std::optional<Version> version_;
    std::shared_ptr<Shared> shared_;
};

} // namespace tim
