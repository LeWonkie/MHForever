#pragma once

#include <cstdint>
#include <optional>

namespace mhf::mhfu {
// Opaque host identifiers, never guest addresses or wire protocol fields.
struct HallRefreshRequest {
    std::uint64_t peer, session, revision;
    std::uint64_t appearance;
    bool operator==(const HallRefreshRequest&) const = default;
};

// Missing evidence is false by default. A regional symbol match alone does not
// establish native ownership, animation compatibility or a safe frame boundary.
struct HallReloadReadiness {
    bool region_verified = false;
    bool hall_active = false;
    bool current_eligible_peer = false;
    bool frame_boundary = false;
    bool dispatcher_exclusive = false;
    bool pose_compatible = false;
    constexpr bool complete() const noexcept {
        return region_verified && hall_active && current_eligible_peer && frame_boundary &&
               dispatcher_exclusive && pose_compatible;
    }
};

// Reservation state for one independently verified staging resource. This is
// not a native slot allocator; the dispatcher must cover all native consumers.
struct HallStagingEvidence {
    bool dispatcher_exclusive = false;
    bool entity_absent = false;
    bool record_absent = false;
    bool resource_unowned = false;
    bool work_queue_empty = false;
    constexpr bool available() const noexcept {
        return dispatcher_exclusive && entity_absent && record_absent && resource_unowned && work_queue_empty;
    }
};
class HallStagingLease {
public:
    HallStagingLease() = default;
    HallStagingLease(const HallStagingLease&) = delete;
    HallStagingLease& operator=(const HallStagingLease&) = delete;
    std::optional<std::uint64_t> acquire(HallStagingEvidence) noexcept;
    bool available() const noexcept { return !active_ && !quarantined_; }
    bool owns(std::uint64_t token) const noexcept;
    bool release(std::uint64_t token, bool restored, bool cleaned) noexcept;
    bool quarantine(std::uint64_t token) noexcept;
private:
    std::uint64_t generation_ = 0;
    bool active_ = false;
    bool quarantined_ = false;
};
// All operations run on the serialized native dispatcher. A backend must prove
// the active region and exclusive ownership across every native resource user.
class HallReloadBackend {
public:
    virtual ~HallReloadBackend() = default;
    virtual HallReloadReadiness readiness(const HallRefreshRequest&) noexcept = 0;
    // False must be side-effect free. A successful lease excludes native jobs.
    virtual bool acquire() noexcept = 0;
    // Prepare only isolated resources, with both pose banks validated. Never
    // modify the existing entity until the atomic commit.
    virtual bool stage(const HallRefreshRequest&) noexcept = 0;
    // Recheck session/revision, eligibility, hall context, frame boundary and
    // lease ownership following preparation.
    virtual bool can_commit(const HallRefreshRequest&) noexcept = 0;
    enum class Commit { applied, unchanged, uncertain };
    virtual Commit commit(const HallRefreshRequest&) noexcept = 0;
    // Must confirm restoration/cleanup and release. On failure the backend
    // must retain the lease in quarantine and refuse further native work.
    virtual bool finish(bool applied) noexcept = 0;
    // Permanently block all users of the acquired staging resource.
    virtual void quarantine() noexcept = 0;
};

enum class HallReloadResult { deferred, retry, applied, quarantined };

class HallReloadTransaction {
public:
    HallReloadTransaction() = default;
    HallReloadTransaction(const HallReloadTransaction&) = delete;
    HallReloadTransaction& operator=(const HallReloadTransaction&) = delete;
    // The caller must own the dispatcher for the entire call. Unknown regions,
    // disabled enhancements and unproven hooks are never eligible.
    HallReloadResult run(HallReloadBackend&, const HallRefreshRequest&, bool enabled) noexcept;
private:
    bool active_ = false;
    bool quarantined_ = false;
};
} // namespace mhf::mhfu
