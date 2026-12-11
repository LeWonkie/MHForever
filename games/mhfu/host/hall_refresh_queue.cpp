#include "hall_refresh_queue.hpp"

namespace mhf::mhfu {
bool HallRefreshQueue::join(std::uint64_t peer, std::uint64_t session, std::uint64_t appearance) {
    if (!session || dispatching_) return false;
    return peers_.try_emplace(peer, Peer{session, 0, appearance, appearance}).second;
}

bool HallRefreshQueue::leave(std::uint64_t peer, std::uint64_t session) {
    if (dispatching_) return false;
    const auto it = peers_.find(peer);
    if (it == peers_.end() || it->second.session != session) return false;
    peers_.erase(it);
    return true;
}

bool HallRefreshQueue::announce(const HallRefreshRequest& request, bool eligible) {
    if (!eligible || dispatching_) return false;
    const auto it = peers_.find(request.peer);
    if (it == peers_.end() || it->second.session != request.session || request.revision <= it->second.revision)
        return false;
    it->second.revision = request.revision;
    it->second.desired = request.appearance;
    return true;
}

bool HallRefreshQueue::current(const HallRefreshRequest& request) const noexcept {
    const auto it = peers_.find(request.peer);
    return it != peers_.end() && it->second.session == request.session &&
           it->second.revision == request.revision && it->second.desired == request.appearance;
}

HallReloadResult HallRefreshQueue::dispatch(HallReloadBackend& backend, bool enabled) noexcept {
    if (!enabled || dispatching_ || peers_.empty()) return HallReloadResult::deferred;
    auto it = last_peer_ ? peers_.upper_bound(*last_peer_) : peers_.begin();
    for (auto remaining = peers_.size(); remaining; --remaining) {
        if (it == peers_.end()) it = peers_.begin();
        auto& peer = it->second;
        if (peer.applied == peer.desired) { ++it; continue; }
        const HallRefreshRequest request{it->first, peer.session, peer.revision, peer.desired};
        last_peer_ = request.peer; // prevent a permanently blocked peer starving others
        dispatching_ = true;
        const auto result = transaction_.run(backend, request, enabled);
        dispatching_ = false;
        if (result == HallReloadResult::applied) peer.applied = request.appearance;
        return result; // at most one attempted refresh per dispatcher boundary
    }
    return HallReloadResult::deferred;
}
} // namespace mhf::mhfu
