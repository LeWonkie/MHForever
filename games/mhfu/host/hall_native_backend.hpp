#pragma once
#include "hall_reload.hpp"

namespace mhf::mhfu {
// Region-specific native operations. These must be bound only after the
// dispatcher and guest call graph have independently passed verification.
class HallNativeOperations {
public:
    virtual ~HallNativeOperations() = default;
    virtual HallReloadReadiness inspect(const HallRefreshRequest&) noexcept = 0;
    virtual HallStagingEvidence inspect_staging() noexcept = 0;
    virtual bool prepare(const HallRefreshRequest&, std::uint64_t generation) noexcept = 0;
    virtual bool still_safe(const HallRefreshRequest&, std::uint64_t generation) noexcept = 0;
    virtual HallReloadBackend::Commit replace(const HallRefreshRequest&, std::uint64_t generation) noexcept = 0;
    // The native implementation must check both restoration and cleanup before
    // reporting success, including a failed or partial prepare.
    virtual bool dispose(bool applied, std::uint64_t generation) noexcept = 0;
    virtual void block_staging() noexcept = 0;
};

// Concrete adapter connecting the transaction protocol to a single verified
// staging resource. The lease is shared by all adapters using that resource.
class HallNativeBackend final : public HallReloadBackend {
public:
    HallNativeBackend(HallNativeOperations& ops, HallStagingLease& lease) : ops_(ops), lease_(lease) {}
    HallNativeBackend(const HallNativeBackend&) = delete;
    HallNativeBackend& operator=(const HallNativeBackend&) = delete;
    HallReloadReadiness readiness(const HallRefreshRequest&) noexcept override;
    bool acquire() noexcept override;
    bool stage(const HallRefreshRequest&) noexcept override;
    bool can_commit(const HallRefreshRequest&) noexcept override;
    Commit commit(const HallRefreshRequest&) noexcept override;
    bool finish(bool applied) noexcept override;
    void quarantine() noexcept override;
private:
    HallNativeOperations& ops_;
    HallStagingLease& lease_;
    std::optional<std::uint64_t> token_;
    std::optional<HallRefreshRequest> prepared_;
    bool staged_ = false;
};
} // namespace mhf::mhfu
