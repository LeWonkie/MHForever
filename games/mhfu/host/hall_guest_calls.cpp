#include "hall_guest_calls.hpp"
#include "mhfu_region_data.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <string_view>

namespace mhf::mhfu {
namespace {
namespace region = psp::generated::mhfu_region_data;
constexpr std::array entries{region::mh_hall_clear_body, region::mh_hall_clear_weapon,
    region::mh_hall_exchange_resources, region::mh_hall_bind_body, region::mh_hall_bind_weapon,
    region::mh_hall_load_slot, region::mh_hall_release_slot};
// Only lobby_task owns this queue global. Every nonzero job type is busy,
// including types unknown to the host.
std::uint32_t idle_queue(psp::Runtime& rt) noexcept {
    if (!region::mh_hall_job_enqueue || !region::mh_hall_job_queue) return 0;
    const auto* overlay = rt.active_overlay_at(*region::mh_hall_job_enqueue);
    if (!overlay || !std::string_view(overlay->name).ends_with("_ovl_lobby_task")) return 0;
    auto& mem = rt.memory();
    if (!mem.contains(*region::mh_hall_job_queue, 4)) return 0;
    const auto queue = mem.load32(*region::mh_hall_job_queue);
    constexpr unsigned stride = 132, count = 8;
    if (!queue || !mem.contains(queue, count * stride)) return 0;
    for (unsigned i = 0; i < count; ++i)
        if (mem.load32(queue + stride * i)) return 0;
    return queue;
}
constexpr std::array<unsigned, entries.size()> argc{2, 2, 4, 3, 3, 2, 2};
}
bool HallGuestCalls::mapped(psp::Runtime& runtime) const noexcept {
    return std::all_of(entries.begin(), entries.end(), [&](const auto address) {
        return address && !runtime.active_overlay_at(*address) && runtime.lookup(*address);
    });
}
std::optional<std::uint32_t> HallGuestCalls::invoke(psp::Runtime& runtime, const psp::Context& interrupted,
    HallGuestStep step, std::span<const std::uint32_t> args, bool verified_exclusive, bool commit_boundary) {
    if (&runtime != &runtime_ || !verified_exclusive || busy_.test_and_set()) return std::nullopt;
    Release release{busy_};
    return invoke_owned(runtime, interrupted, step, args, commit_boundary);
}
std::optional<std::uint32_t> HallGuestCalls::invoke_owned(psp::Runtime& runtime, const psp::Context& interrupted,
    HallGuestStep step, std::span<const std::uint32_t> args, bool commit_boundary) const {
    const auto index = static_cast<std::size_t>(step);
    if (index >= entries.size() || args.size() != argc[index] || !mapped(runtime))
        return std::nullopt;
    const bool loading = step == HallGuestStep::load_slot;
    if (loading == commit_boundary) return std::nullopt;
    auto context = interrupted;
    std::fill_n(context.gpr.begin() + 4, 4, 0u);
    std::copy(args.begin(), args.end(), context.gpr.begin() + 4);
    runtime.call(context, *entries[index]);
    return context.gpr[2];
}
bool HallGuestResourceSnapshot::vacant() const noexcept {
    return entity_absent && record_absent && counter_idle && motion_descriptor_clear &&
        std::all_of(states.begin(), states.end(), [](auto state) { return state == 0; });
}
bool HallGuestPoseSnapshot::integer_candidate() const noexcept {
    for (unsigned i = 0; i < 2; ++i) {
        const auto frame = std::bit_cast<float>(cursor[i]);
        const auto length = std::bit_cast<float>(duration[i]);
        if (!std::isfinite(frame) || !std::isfinite(length) || frame < 0 || frame >= length ||
            frame > 65535 || std::floor(frame) != frame || transition_count[i] || transition_flag[i]) return false;
    }
    return true;
}
std::optional<HallGuestResourceSnapshot> hall_guest_resources(psp::Runtime& rt, unsigned slot) noexcept {
    if (slot < 4 || slot >= 6 || !region::mh_hall_obj_manager || !region::mh_hall_motion_descriptors ||
        !region::mh_player_manager || !region::mh_game_sys) return std::nullopt;
    auto& m = rt.memory();
    const auto ptr = [&](auto address) { return m.contains(*address, 4) ? m.load32(*address) : 0u; };
    const auto manager = ptr(region::mh_player_manager), sys = ptr(region::mh_game_sys);
    const auto obj = ptr(region::mh_hall_obj_manager), descriptors = ptr(region::mh_hall_motion_descriptors);
    if (!manager || !sys || !obj || !descriptors || !m.contains(manager, 0x3c) ||
        !m.contains(sys, 0x30 + 6 * 140) || !m.contains(obj, 0x80408) || !m.contains(descriptors, 7 * 12))
        return std::nullopt;
    HallGuestResourceSnapshot result;
    result.entity_absent = !m.load32(manager + 0x0c + 4 * slot);
    result.record_absent = !m.load8(sys + 0x30 + 140 * slot);
    result.counter_idle = !m.load32(manager + 0x24 + 4 * slot);
    const auto descriptor = descriptors + 12 * (slot + 1);
    result.motion_descriptor_clear = !m.load16(descriptor) && !m.load32(descriptor + 4);
    for (unsigned i = 0; i < 8; ++i) result.states[i] = m.load8(obj + 0x803d8 + 8 * slot + i);
    return result;
}
std::optional<HallGuestPoseSnapshot> hall_guest_pose(psp::Runtime& rt, unsigned slot) noexcept {
    if (slot == 0 || slot >= 4 || !region::mh_hall_obj_manager || !region::mh_player_manager) return std::nullopt;
    auto& m = rt.memory();
    if (!m.contains(*region::mh_player_manager, 4)) return std::nullopt;
    const auto manager = m.load32(*region::mh_player_manager);
    if (!manager || !m.contains(manager, 0x24)) return std::nullopt;
    const auto player = m.load32(manager + 0x0c + 4 * slot);
    if (!player || !m.contains(player, 0x328) || m.load16(player + 0x1e6) != slot) return std::nullopt;
    HallGuestPoseSnapshot result;
    result.player = player;
    for (unsigned i = 0; i < 2; ++i) {
        const auto chain = player + 0x80 + 0x40 * i;
        result.motion[i] = m.load16(player + 0x324 + 2 * i);
        result.cursor[i] = m.load32(chain + 0x10);
        result.rate[i] = m.load32(chain + 0x14);
        result.duration[i] = m.load32(chain + 0x18);
        result.transition_count[i] = m.load32(chain + 0x30);
        result.transition_flag[i] = m.load8(chain + 0x3e);
        result.action[i] = m.load8(player + 0x298 + i);
    }
    for (unsigned i = 0; i < result.transform.size(); ++i) result.transform[i] = m.load32(player + 0x1f0 + 4*i);
    return result;
}
HallMotionSeek HallGuestCalls::seek_motion(const psp::Context& interrupted, unsigned slot,
    const HallGuestPoseSnapshot& saved, HallReloadReadiness evidence) noexcept {
    if (!evidence.complete() || !saved.integer_candidate() || busy_.test_and_set()) return HallMotionSeek::deferred;
    Release release{busy_};
    auto& rt = runtime_;
    const auto resolve = region::mh_hall_resolve_motion, seek = region::mh_hall_seek_motion;
    if (!resolve || !seek || rt.active_overlay_at(*resolve) || rt.active_overlay_at(*seek) ||
        !rt.lookup(*resolve) || !rt.lookup(*seek)) return HallMotionSeek::deferred;
    const auto current = hall_guest_pose(rt, slot);
    if (!current || current->player != saved.player || current->motion != saved.motion ||
        current->transform != saved.transform || current->action != saved.action) return HallMotionSeek::deferred;
    auto& mem = rt.memory();
    const auto vtable = mem.load32(saved.player);
    if (!mem.contains(vtable, 0x24) || mem.load32(vtable + 0x20) != *resolve) return HallMotionSeek::deferred;
    std::array<std::uint32_t, 2> clips{};
    auto expected = *current;
    const auto overlay_generation = rt.overlay_activations();
    const auto root = mem.load32(saved.player + 0x190);
    std::array bound{mem.load32(saved.player + 0xb8), mem.load32(saved.player + 0xf8)};
    // Guest callbacks may yield even when other bridge consumers are excluded.
    // Recheck earlier clips too: resolving the second can invalidate the first.
    const auto stable = [&](unsigned resolved) {
        if (rt.overlay_activations() != overlay_generation || hall_guest_pose(rt, slot) != expected ||
            mem.load32(saved.player + 0x190) != root || mem.load32(saved.player) != vtable ||
            mem.load32(vtable + 0x20) != *resolve || rt.active_overlay_at(*resolve) ||
            rt.active_overlay_at(*seek) || !rt.lookup(*resolve) || !rt.lookup(*seek)) return false;
        for (unsigned j = 0; j < clips.size(); ++j) {
            if (mem.load32(saved.player + 0xb8 + 0x40*j) != bound[j]) return false;
            if (j < resolved && (!mem.contains(clips[j], 0x14) ||
                mem.load32(clips[j] + 0x10) != saved.duration[j])) return false;
        }
        return true;
    };
    bool started = false;
    try {
        for (unsigned i = 0; i < clips.size(); ++i) {
            auto ctx = interrupted;
            ctx.gpr[4] = saved.player;
            ctx.gpr[5] = saved.motion[i];
            rt.call(ctx, *resolve);
            clips[i] = ctx.gpr[2];
            if (!stable(i + 1)) return HallMotionSeek::deferred;
        }
        for (unsigned i = 0; i < clips.size(); ++i) {
            auto ctx = interrupted;
            ctx.gpr[4] = saved.player + 0x80;
            ctx.gpr[5] = clips[i];
            ctx.gpr[6] = static_cast<std::uint32_t>(std::bit_cast<float>(saved.cursor[i]));
            ctx.gpr[7] = 0;
            ctx.gpr[8] = i;
            started = true;
            rt.call(ctx, *seek);
            expected.cursor[i] = saved.cursor[i];
            expected.duration[i] = saved.duration[i];
            expected.rate[i] = saved.rate[i];
            expected.transition_count[i] = saved.transition_count[i];
            expected.transition_flag[i] = saved.transition_flag[i];
            bound[i] = clips[i];
            if (!stable(2)) return HallMotionSeek::uncertain;
        }
        return HallMotionSeek::restored;
    } catch (...) {
        // A seek can have written guest state before failing.
    }
    return started ? HallMotionSeek::uncertain : HallMotionSeek::deferred;
}

bool HallGuestAsyncLoader::reserve_native(std::uint64_t generation) noexcept {
    if (!generation || calls_.busy_.test_and_set()) return false;
    const auto candidate = reservation_candidate();
    const auto resources = hall_guest_resources(runtime_, candidate_slot_);
    if (!candidate.dispatcher_exclusive || candidate.slot != candidate_slot_ ||
        !queue_still_idle() || !resources || !resources->vacant()) {
        calls_.busy_.clear();
        return false;
    }
    generation_ = generation;
    return true;
}
bool HallGuestAsyncLoader::owns_native(std::uint64_t generation) noexcept {
    return generation && generation == generation_;
}
bool HallGuestAsyncLoader::release_native(std::uint64_t generation) noexcept {
    if (!owns_native(generation)) return false;
    generation_ = 0;
    calls_.busy_.clear();
    return true;
}
HallStagingEvidence HallGuestAsyncLoader::availability() noexcept {
    if (calls_.busy_.test()) return {};
    const auto candidate = reservation_candidate();
    const auto snapshot = hall_guest_resources(runtime_, candidate.slot);
    candidate_slot_ = 0;
    queue_ = idle_queue(runtime_);
    overlay_generation_ = runtime_.overlay_activations();
    if (!queue_ || !snapshot || !snapshot->vacant() || !calls_.mapped(runtime_) ||
        !candidate.dispatcher_exclusive) return {};
    candidate_slot_ = candidate.slot;
    return {true, true, true, true, true};
}
bool HallGuestAsyncLoader::queue_still_idle() noexcept {
    return queue_ && runtime_.overlay_activations() == overlay_generation_ && idle_queue(runtime_) == queue_;
}
HallReloadReadiness HallGuestAsyncLoader::commit_evidence(const HallRefreshRequest& request) noexcept {
    const auto evidence = boundary_evidence(request);
    return queue_still_idle() ? evidence : HallReloadReadiness{};
}
HallAsyncOperations::Load HallGuestAsyncLoader::poll_load(const HallRefreshRequest& request,
                                                         std::uint64_t generation) noexcept {
    if (!queue_still_idle() || !owns_native(generation) || !current(request) || !calls_.mapped(runtime_) ||
        !region::mh_player_manager || !region::mh_game_sys) return Load::failed;
    const auto staged = staged_load(request, generation);
    // The two backing slots are candidates only; native ownership is checked
    // by the dispatcher. Never borrow an existing network slot.
    if (!staged.context || staged.slot != candidate_slot_ || staged.slot < 4 || staged.slot >= 6 || !staged.exact_record_verified)
        return Load::failed;
    auto& mem = runtime_.memory();
    if (!mem.contains(*region::mh_player_manager, 4) || !mem.contains(*region::mh_game_sys, 4))
        return Load::failed;
    const auto manager = mem.load32(*region::mh_player_manager);
    const auto sys = mem.load32(*region::mh_game_sys);
    if (!manager || !sys || !mem.contains(manager, 0x3c) || !mem.contains(sys, 0x30 + 6 * 140))
        return Load::failed;
    const auto entity = manager + 0x0c + 4 * staged.slot;
    const auto counter = manager + 0x24 + 4 * staged.slot;
    const auto record = sys + 0x30 + 140 * staged.slot;
    if (mem.load32(entity) || !mem.load8(record)) return Load::failed;
    const auto before = mem.load32(counter);
    if (before >= 8) return Load::failed;
    const std::array<std::uint32_t, 2> args{manager, staged.slot};
    try {
        const auto result = calls_.invoke_owned(runtime_, *staged.context, HallGuestStep::load_slot, args, false);
        if (!result || !queue_still_idle() || !owns_native(generation) || !current(request) ||
            mem.load32(*region::mh_player_manager) != manager || mem.load32(*region::mh_game_sys) != sys ||
            mem.load32(entity) || !mem.load8(record)) return Load::failed;
        const auto refreshed = staged_load(request, generation);
        if (refreshed.slot != staged.slot || !refreshed.exact_record_verified) return Load::failed;
        const auto after = mem.load32(counter);
        // Native completion is 1 at step 7 with reset to zero. An absent
        // record or out-of-range counter can also return 1: never accept those.
        if (*result == 1 && before == 7 && after == 0) return Load::ready;
        if (*result == 0 && (after == before || (before < 7 && after == before + 1))) return Load::pending;
    } catch (...) {
        // A partial native operation must be drained by the coordinator.
    }
    return Load::failed;
}
} // namespace mhf::mhfu
