#pragma once

#include "hall_reload.hpp"
#include <map>

namespace mhf::mhfu {
// Serialized host-side queue. Session IDs must identify an individual join,
// not merely a network address. Revisions are monotonic within that join.
class HallRefreshQueue {
public:
    bool join(std::uint64_t peer, std::uint64_t session, std::uint64_t appearance);
    bool leave(std::uint64_t peer, std::uint64_t session);
    bool announce(const HallRefreshRequest&, bool eligible);
    bool current(const HallRefreshRequest&) const noexcept;
    // The dispatcher supplies an independently verified backend. Never poll
    // outside the hall or invoke during an outstanding guest operation.
    HallReloadResult dispatch(HallReloadBackend&, bool enabled) noexcept;
private:
    struct Peer {
        std::uint64_t session, revision, applied, desired;
    };
    std::map<std::uint64_t, Peer> peers_;
    HallReloadTransaction transaction_;
    std::optional<std::uint64_t> last_peer_;
    bool dispatching_ = false;
};
} // namespace mhf::mhfu
