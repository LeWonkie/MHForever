#include "hall_reload.hpp"
#include <limits>

namespace mhf::mhfu {
std::optional<std::uint64_t> HallStagingLease::acquire(HallStagingEvidence evidence) noexcept {
    if (active_ || quarantined_ || !evidence.available() || generation_ == std::numeric_limits<std::uint64_t>::max())
        return std::nullopt;
    active_ = true;
    return ++generation_;
}

bool HallStagingLease::owns(std::uint64_t token) const noexcept {
    return active_ && !quarantined_ && token == generation_;
}

bool HallStagingLease::release(std::uint64_t token, bool restored, bool cleaned) noexcept {
    if (!owns(token)) return false;
    if (!restored || !cleaned) {
        quarantined_ = true;
        return false;
    }
    active_ = false;
    return true;
}

bool HallStagingLease::quarantine(std::uint64_t token) noexcept {
    if (!owns(token)) return false;
    quarantined_ = true;
    return true;
}
HallReloadResult HallReloadTransaction::run(HallReloadBackend& backend,
                                          const HallRefreshRequest& request, bool enabled) noexcept {
    if (quarantined_) return HallReloadResult::quarantined;
    if (active_ || !enabled || !request.session || !request.revision) return HallReloadResult::deferred;
    active_ = true;
    if (!backend.readiness(request).complete() || !backend.acquire()) {
        active_ = false;
        return HallReloadResult::deferred;
    }
    auto result = HallReloadBackend::Commit::unchanged;
    if (backend.stage(request) && backend.can_commit(request)) result = backend.commit(request);
    // An uncertain commit cannot be rolled back by guessing guest state. Keep
    // the backend lease held and disable all subsequent transactions.
    if (result == HallReloadBackend::Commit::uncertain) {
        quarantined_ = true;
    } else if (!backend.finish(result == HallReloadBackend::Commit::applied)) {
        quarantined_ = true;
    }
    if (quarantined_) backend.quarantine();
    active_ = false;
    if (quarantined_) return HallReloadResult::quarantined;
    return result == HallReloadBackend::Commit::applied ? HallReloadResult::applied : HallReloadResult::retry;
}
} // namespace mhf::mhfu
