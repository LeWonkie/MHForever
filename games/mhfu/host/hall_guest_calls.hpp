#pragma once
#include "mhf/psp/runtime.hpp"
#include "hall_async_reload.hpp"
#include <array>
#include <atomic>
#include <vector>

namespace mhf::mhfu {
// A mapping is not authorization to mutate a live player. Callers must establish
// native dispatcher exclusivity, resource ownership and pose restoration first.
enum class HallGuestStep { clear_body, clear_weapon, exchange, bind_body, bind_weapon, load_slot, release_slot };
struct HallGuestPoseSnapshot;
enum class HallMotionSeek;
class HallGuestCalls {
public:
    explicit HallGuestCalls(psp::Runtime& rt) : runtime_(rt) {}
    bool mapped(psp::Runtime&) const noexcept;
    // Staging is asynchronous: load_slot is rejected inside a commit boundary.
    // The caller supplies the observed ABI arguments; the interrupted context is
    // copied, never overwritten. No interpreter fallback for an unmapped entry.
    std::optional<std::uint32_t> invoke(psp::Runtime&, const psp::Context&, HallGuestStep,
                                        std::span<const std::uint32_t> args,
                                        bool verified_exclusive, bool commit_boundary);
    HallMotionSeek seek_motion(const psp::Context&, unsigned slot,
        const HallGuestPoseSnapshot&, HallReloadReadiness) noexcept;
private:
    friend class HallGuestAsyncLoader;
    struct Release { std::atomic_flag& flag; ~Release() { flag.clear(); } };
    psp::Runtime& runtime_;
    std::atomic_flag busy_{};
    std::optional<std::uint32_t> invoke_owned(psp::Runtime&, const psp::Context&, HallGuestStep,
        std::span<const std::uint32_t>, bool commit_boundary) const;
};
// Read-only native facts, deliberately not proof of dispatcher exclusivity.
struct HallGuestResourceSnapshot {
    bool entity_absent = false, record_absent = false, counter_idle = false;
    std::array<std::uint8_t, 8> states{};
    bool motion_descriptor_clear = false;
    bool vacant() const noexcept;
};
struct HallGuestPoseSnapshot {
    std::uint32_t player = 0;
    std::array<std::uint16_t, 2> motion{};
    std::array<std::uint32_t, 2> cursor{}, rate{}, duration{}, transition_count{};
    std::array<std::uint8_t, 2> transition_flag{}, action{};
    std::array<std::uint32_t, 12> transform{};
    bool integer_candidate() const noexcept;
    bool operator==(const HallGuestPoseSnapshot&) const = default;
};
std::optional<HallGuestResourceSnapshot> hall_guest_resources(psp::Runtime&, unsigned slot) noexcept;
std::optional<HallGuestPoseSnapshot> hall_guest_pose(psp::Runtime&, unsigned slot) noexcept;
// Requires an exclusive frame boundary and compatible joints. Rebuilds the
// integer chain cursors only. A partial seek requires transaction rollback.
enum class HallMotionSeek { deferred, restored, uncertain };
struct HallJointPose {
    unsigned tree{}; // 0 = player, 1..5 = body parts, 6 = held equipment
    bool operator==(const HallJointPose&) const = default;
    std::uint16_t key{};
    int parent{};
    std::array<std::uint32_t, 9> bind{};
    std::array<std::array<std::uint32_t, 19>, 2> banks{};
};
// Empty selects the main tree only. Equipment mode requires the complete
// FUC layout and validates all seven model headers before copying any pose.
using HallEquipmentLayout = std::array<unsigned, 6>;
std::optional<HallEquipmentLayout> hall_fuc_equipment_layout() noexcept;
struct HallHierarchyPose {
    HallEquipmentLayout layout{};
    bool operator==(const HallHierarchyPose&) const = default;
    HallGuestPoseSnapshot player;
    std::vector<HallJointPose> joints;
    // Scalar chain words from cursor to blend accumulator; excludes the clip pointer.
    std::array<std::array<std::uint32_t, 10>, 2> chains{};
    std::array<std::uint16_t, 2> flags{};
};
std::optional<HallHierarchyPose> hall_capture_hierarchy(psp::Runtime&, unsigned slot,
    const HallEquipmentLayout& layout = {});
struct HallPoseFrame {
    std::uint64_t peer_generation, tick;
    HallHierarchyPose pose;
};
enum class HallFrameCheck { incomparable, initial_mismatch, progression_mismatch, matched };
// Compare a replay against a separate, uninterrupted control run. Never tick the guest here.
HallFrameCheck hall_compare_progression(const HallPoseFrame& control, const HallPoseFrame& control_next,
    const HallPoseFrame& restored, const HallPoseFrame& restored_next) noexcept;
class HallGuestAsyncLoader : public HallAsyncOperations {
public:
    explicit HallGuestAsyncLoader(HallGuestCalls& calls) : runtime_(calls.runtime_), calls_(calls) {}
    HallGuestAsyncLoader(const HallGuestAsyncLoader&) = delete;
    HallGuestAsyncLoader& operator=(const HallGuestAsyncLoader&) = delete;
    bool reserve_native(std::uint64_t) noexcept final;
    bool release_native(std::uint64_t) noexcept final;
    bool owns_native(std::uint64_t) noexcept final;
    HallStagingEvidence availability() noexcept final;
    HallReloadReadiness commit_evidence(const HallRefreshRequest&) noexcept final;
    Load poll_load(const HallRefreshRequest&, std::uint64_t generation) noexcept final;
protected:
    HallMotionSeek restore_hierarchy(const HallRefreshRequest&, std::uint64_t generation, unsigned slot,
        const HallHierarchyPose&, const psp::Context&, const HallEquipmentLayout& layout = {}) noexcept;
    virtual HallReloadReadiness boundary_evidence(const HallRefreshRequest&) noexcept = 0;
    struct ReservationCandidate {
        unsigned slot = 0;
        bool dispatcher_exclusive = false;
    };
    virtual ReservationCandidate reservation_candidate() noexcept = 0;
    struct StagedLoad {
        const psp::Context* context = nullptr;
        unsigned slot = 0;
        bool exact_record_verified = false;
    };
    virtual StagedLoad staged_load(const HallRefreshRequest&, std::uint64_t generation) noexcept = 0;
private:
    bool queue_still_idle() noexcept;
    psp::Runtime& runtime_;
    HallGuestCalls& calls_;
    std::uint64_t generation_ = 0;
    unsigned candidate_slot_ = 0;
    std::uint32_t queue_ = 0;
    std::uint64_t overlay_generation_ = 0;
};
} // namespace mhf::mhfu
