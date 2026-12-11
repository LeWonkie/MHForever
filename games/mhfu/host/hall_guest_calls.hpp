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
// Read-only native facts, deliberately not proof of dispatcher exclusivity.
struct HallGuestResourceSnapshot {
    bool entity_absent = false, record_absent = false, counter_idle = false;
    std::array<std::uint8_t, 8> states{};
    bool motion_descriptor_clear = false;
    bool vacant() const noexcept;
};
struct HallGuestPoseSnapshot {
    std::array<std::uint16_t, 2> motion{};
    std::array<std::uint32_t, 2> cursor{}, duration{}, transition_count{};
    std::array<std::uint8_t, 2> transition_flag{}, action{};
    std::array<std::uint32_t, 12> transform{};
    bool integer_candidate() const noexcept;
    bool operator==(const HallGuestPoseSnapshot&) const = default;
};
std::optional<HallGuestResourceSnapshot> hall_guest_resources(psp::Runtime&, unsigned slot) noexcept;
std::optional<HallGuestPoseSnapshot> hall_guest_pose(psp::Runtime&, unsigned slot) noexcept;
// Region-specific native staging provider base. The concrete dispatcher must
// supply a fresh context, reserve the slot and stage the exact desired record.
// This implements the native polling leg, not reservation or pose restoration.
class HallGuestAsyncLoader : public HallAsyncOperations {
public:
    explicit HallGuestAsyncLoader(psp::Runtime& runtime) : runtime_(runtime) {}
    HallStagingEvidence availability() noexcept final;
    Load poll_load(const HallRefreshRequest&, std::uint64_t generation) noexcept final;
protected:
    struct ReservationCandidate {
        unsigned slot = 0;
        bool dispatcher_exclusive = false, work_queue_empty = false;
    };
    virtual ReservationCandidate reservation_candidate() noexcept = 0;
    struct StagedLoad {
        const psp::Context* context = nullptr;
        unsigned slot = 0;
        bool exact_record_verified = false;
    };
    virtual StagedLoad staged_load(const HallRefreshRequest&, std::uint64_t generation) noexcept = 0;
private:
    psp::Runtime& runtime_;
    HallGuestCalls calls_;
    unsigned candidate_slot_ = 0;
};
} // namespace mhf::mhfu
