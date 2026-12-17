#pragma once
#include "hall_reload.hpp"

namespace mhf::mhfu {
// Native provider must retain exclusive ownership across scheduler yields.
class HallAsyncOperations {
public:
    enum class Load { pending, ready, failed };
    enum class Drain { pending, clean, uncertain };
    virtual ~HallAsyncOperations() = default;
    virtual HallStagingEvidence availability() noexcept = 0;
    // Refusal must leave native state unchanged. Recheck all consumers inside the reservation.
    virtual bool reserve_native(std::uint64_t) noexcept = 0;
    virtual bool release_native(std::uint64_t) noexcept = 0;
    virtual bool owns_native(std::uint64_t) noexcept = 0;
    virtual bool current(const HallRefreshRequest&) noexcept = 0;
    virtual Load poll_load(const HallRefreshRequest&, std::uint64_t) noexcept = 0;
    virtual HallReloadReadiness commit_evidence(const HallRefreshRequest&) noexcept = 0;
    virtual HallReloadBackend::Commit replace(const HallRefreshRequest&, std::uint64_t) noexcept = 0;
    // Must stop/drain native loader before restoring/releasing staging.
    virtual Drain drain(std::uint64_t, bool applied) noexcept = 0;
    virtual void block_staging() noexcept = 0;
};

enum class HallAsyncResult { idle, loading, waiting_boundary, draining, applied, retry, quarantined };
class HallAsyncReload {
public:
    HallAsyncReload(HallAsyncOperations& ops, HallStagingLease& lease,
                    unsigned work_ticks = 600, unsigned drain_ticks = 120)
        : ops_(ops), lease_(lease), work_limit_(work_ticks), drain_limit_(drain_ticks) {}
    HallAsyncReload(const HallAsyncReload&) = delete;
    HallAsyncReload& operator=(const HallAsyncReload&) = delete;
    bool start(const HallRefreshRequest&, bool enabled) noexcept;
    HallAsyncResult tick(bool enabled) noexcept;
private:
    HallAsyncResult quarantine() noexcept;
    HallAsyncOperations& ops_;
    HallStagingLease& lease_;
    std::optional<std::uint64_t> token_;
    HallRefreshRequest request_{};
    enum class Phase { idle, loading, ready, draining, quarantined } phase_ = Phase::idle;
    // Dispatcher ticks, not wall time. A stalled drain must retain its lease.
    const unsigned work_limit_, drain_limit_;
    unsigned work_left_ = 0, drain_left_ = 0;
    bool applied_ = false, ticking_ = false;
};
} // namespace mhf::mhfu
