#include "hall_native_backend.hpp"

namespace mhf::mhfu {
HallReloadReadiness HallNativeBackend::readiness(const HallRefreshRequest& request) noexcept {
    return token_ ? HallReloadReadiness{} : ops_.inspect(request);
}
bool HallNativeBackend::acquire() noexcept {
    if (token_) return false;
    token_ = lease_.acquire(ops_.inspect_staging());
    return token_.has_value();
}
bool HallNativeBackend::stage(const HallRefreshRequest& request) noexcept {
    if (!token_ || !lease_.owns(*token_) || prepared_) return false;
    prepared_ = request;
    staged_ = ops_.prepare(request, *token_);
    return staged_;
}
bool HallNativeBackend::can_commit(const HallRefreshRequest& request) noexcept {
    return token_ && staged_ && prepared_ == request && lease_.owns(*token_) && ops_.inspect(request).complete() &&
           ops_.still_safe(request, *token_);
}
HallReloadBackend::Commit HallNativeBackend::commit(const HallRefreshRequest& request) noexcept {
    if (!can_commit(request)) return Commit::unchanged;
    return ops_.replace(request, *token_);
}
bool HallNativeBackend::finish(bool applied) noexcept {
    if (!token_ || !lease_.owns(*token_)) return false;
    const auto cleaned = ops_.dispose(applied, *token_);
    if (!lease_.release(*token_, cleaned, cleaned)) return false;
    token_.reset();
    prepared_.reset();
    staged_ = false;
    return true;
}
void HallNativeBackend::quarantine() noexcept {
    if (token_) lease_.quarantine(*token_);
    ops_.block_staging();
}
} // namespace mhf::mhfu
