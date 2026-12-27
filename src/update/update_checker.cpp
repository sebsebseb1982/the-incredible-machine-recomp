#include "update_checker.h"

#include <mutex>
#include <thread>
#include <utility>

namespace tim {

struct UpdateChecker::Shared {
    mutable std::mutex mutex;
    State state = State::Idle;
    std::optional<ReleaseInfo> release;
};

UpdateChecker::UpdateChecker(Fetch fetch, std::string_view version)
    : fetch_(std::move(fetch)), version_(parse_version(version)),
      shared_(std::make_shared<Shared>()) {}

void UpdateChecker::start() {
    {
        const std::lock_guard lock(shared_->mutex);
        if (!supported() || shared_->state == State::Checking) {
            return;
        }
        shared_->state = State::Checking;
        shared_->release.reset();
    }
    std::thread([shared = shared_, fetch = fetch_, version = *version_] {
        const auto answer = fetch(latest_release_url);
        auto latest = answer ? parse_latest_release(*answer) : std::nullopt;
        const std::lock_guard lock(shared->mutex);
        if (!latest) {
            shared->state = State::Failed;
        } else if (latest->version > version) {
            shared->state = State::Available;
            shared->release = std::move(latest);
        } else {
            shared->state = State::UpToDate;
        }
    }).detach();
}

UpdateChecker::State UpdateChecker::state() const {
    const std::lock_guard lock(shared_->mutex);
    return shared_->state;
}

std::optional<ReleaseInfo> UpdateChecker::release() const {
    const std::lock_guard lock(shared_->mutex);
    return shared_->release;
}

} // namespace tim
