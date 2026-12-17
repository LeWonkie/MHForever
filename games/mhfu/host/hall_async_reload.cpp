#include "hall_async_reload.hpp"

namespace mhf::mhfu {
bool HallAsyncReload::start(const HallRefreshRequest& request, bool enabled) noexcept {
    if (!work_limit_ || !drain_limit_ || !enabled || ticking_ || phase_ != Phase::idle || !request.session || !request.revision)
        return false;
    struct Guard { bool& flag; ~Guard() { flag = false; } } guard{ticking_};
    ticking_ = true;
    if (!lease_.available() || !ops_.current(request)) return false;
    token_ = lease_.acquire(ops_.availability());
    if (!token_) return false;
    if (!ops_.reserve_native(*token_)) {
        lease_.release(*token_, true, true);
        token_.reset();
        return false;
    }
    work_left_ = work_limit_;
    drain_left_ = drain_limit_;
    request_ = request;
    applied_ = false;
    phase_ = Phase::loading;
    return true;
}
HallAsyncResult HallAsyncReload::quarantine() noexcept {
    phase_ = Phase::quarantined;
    if (token_) lease_.quarantine(*token_);
    ops_.block_staging();
    return HallAsyncResult::quarantined;
}
HallAsyncResult HallAsyncReload::tick(bool enabled) noexcept {
    if (phase_ == Phase::quarantined) return HallAsyncResult::quarantined;
    if (phase_ == Phase::idle || ticking_) return HallAsyncResult::idle;
    struct Guard { bool& flag; ~Guard() { flag = false; } } guard{ticking_};
    ticking_ = true;
    if (!token_ || !lease_.owns(*token_) || !ops_.owns_native(*token_)) return quarantine();
    if (phase_ != Phase::draining) {
        if (!enabled || !work_left_ || !ops_.current(request_)) phase_ = Phase::draining;
        else --work_left_;
    }
    if (phase_ == Phase::loading) {
        const auto state = ops_.poll_load(request_, *token_);
        if (!ops_.owns_native(*token_)) return quarantine();
        if (state == HallAsyncOperations::Load::pending) return HallAsyncResult::loading;
        phase_ = state == HallAsyncOperations::Load::ready ? Phase::ready : Phase::draining;
        return phase_ == Phase::ready ? HallAsyncResult::waiting_boundary : HallAsyncResult::draining;
    }
    if (phase_ == Phase::ready) {
        const auto evidence = ops_.commit_evidence(request_);
        if (!evidence.complete()) return HallAsyncResult::waiting_boundary;
        if (!ops_.current(request_) || !ops_.owns_native(*token_)) return quarantine();
        const auto result = ops_.replace(request_, *token_);
        if (result == HallReloadBackend::Commit::uncertain) return quarantine();
        applied_ = result == HallReloadBackend::Commit::applied;
        phase_ = Phase::draining;
        return HallAsyncResult::draining;
    }
    if (!drain_left_) return quarantine();
    --drain_left_;
    const auto state = ops_.drain(*token_, applied_);
    if (!ops_.owns_native(*token_)) return quarantine();
    if (state == HallAsyncOperations::Drain::pending) return HallAsyncResult::draining;
    if (state != HallAsyncOperations::Drain::clean || !ops_.release_native(*token_) ||
        !lease_.release(*token_, true, true)) return quarantine();
    token_.reset();
    phase_ = Phase::idle;
    return applied_ ? HallAsyncResult::applied : HallAsyncResult::retry;
}
} // namespace mhf::mhfu
