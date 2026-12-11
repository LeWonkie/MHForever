#pragma once
#include "mhf/psp/runtime.hpp"
#include "hall_async_reload.hpp"
#include <array>

namespace mhf::mhfu {
// A mapping is not authorization to mutate a live player. Callers must establish
// native dispatcher exclusivity, resource ownership and pose restoration first.
enum class HallGuestStep { clear_body, clear_weapon, exchange, bind_body, bind_weapon, load_slot, release_slot };
class HallGuestCalls {
public:
    bool mapped(psp::Runtime&) const noexcept;
    // Staging is asynchronous: load_slot is rejected inside a commit boundary.
    // The caller supplies the observed ABI arguments; the interrupted context is
    // copied, never overwritten. No interpreter fallback for an unmapped entry.
    std::optional<std::uint32_t> invoke(psp::Runtime&, const psp::Context&, HallGuestStep,
                                        std::span<const std::uint32_t> args,
                                        bool verified_exclusive, bool commit_boundary) const;
};
// Region-specific native staging provider base. The concrete dispatcher must
// supply a fresh context, reserve the slot and stage the exact desired record.
// This implements the native polling leg, not reservation or pose restoration.
class HallGuestAsyncLoader : public HallAsyncOperations {
public:
    explicit HallGuestAsyncLoader(psp::Runtime& runtime) : runtime_(runtime) {}
    Load poll_load(const HallRefreshRequest&, std::uint64_t generation) noexcept final;
protected:
    struct StagedLoad {
        const psp::Context* context = nullptr;
        unsigned slot = 0;
        bool exact_record_verified = false;
    };
    virtual StagedLoad staged_load(const HallRefreshRequest&, std::uint64_t generation) noexcept = 0;
private:
    psp::Runtime& runtime_;
    HallGuestCalls calls_;
};
} // namespace mhf::mhfu
