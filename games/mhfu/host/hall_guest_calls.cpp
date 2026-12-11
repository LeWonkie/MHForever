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
} // namespace mhf::mhfu
