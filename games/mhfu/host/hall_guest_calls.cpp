#include "hall_guest_calls.hpp"
#include "mhfu_region_data.hpp"
#include <algorithm>

namespace mhf::mhfu {
namespace {
namespace region = psp::generated::mhfu_region_data;
constexpr std::array entries{region::mh_hall_clear_body, region::mh_hall_clear_weapon,
    region::mh_hall_exchange_resources, region::mh_hall_bind_body, region::mh_hall_bind_weapon,
    region::mh_hall_load_slot, region::mh_hall_release_slot};
constexpr std::array<unsigned, entries.size()> argc{2, 2, 4, 3, 3, 2, 2};
}
bool HallGuestCalls::mapped(psp::Runtime& runtime) const noexcept {
    return std::all_of(entries.begin(), entries.end(), [&](const auto address) {
        return address && !runtime.active_overlay_at(*address) && runtime.lookup(*address);
    });
}
std::optional<std::uint32_t> HallGuestCalls::invoke(psp::Runtime& runtime, const psp::Context& interrupted,
    HallGuestStep step, std::span<const std::uint32_t> args, bool verified_exclusive, bool commit_boundary) const {
    const auto index = static_cast<std::size_t>(step);
    if (!verified_exclusive || index >= entries.size() || args.size() != argc[index] || !mapped(runtime))
        return std::nullopt;
    const bool loading = step == HallGuestStep::load_slot;
    if (loading == commit_boundary) return std::nullopt;
    auto context = interrupted;
    std::fill_n(context.gpr.begin() + 4, 4, 0u);
    std::copy(args.begin(), args.end(), context.gpr.begin() + 4);
    runtime.call(context, *entries[index]);
    return context.gpr[2];
}
HallAsyncOperations::Load HallGuestAsyncLoader::poll_load(const HallRefreshRequest& request,
                                                         std::uint64_t generation) noexcept {
    if (!owns_native(generation) || !current(request) || !calls_.mapped(runtime_) ||
        !region::mh_player_manager || !region::mh_game_sys) return Load::failed;
    const auto staged = staged_load(request, generation);
    // The two backing slots are candidates only; native ownership is checked
    // by the dispatcher. Never borrow an existing network slot.
    if (!staged.context || staged.slot < 4 || staged.slot >= 6 || !staged.exact_record_verified)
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
        const auto result = calls_.invoke(runtime_, *staged.context, HallGuestStep::load_slot, args, true, false);
        if (!result || !owns_native(generation) || !current(request) ||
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
