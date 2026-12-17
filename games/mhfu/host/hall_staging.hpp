#pragma once
#include <array>
#include <cstdint>
#include <optional>

namespace mhf::mhfu {
inline constexpr std::uint32_t staging_bytes = 192 * 1024;
struct ResourceRange {
    std::uint32_t address, size;
};
using StagingLayout = std::array<ResourceRange, 8>;

// Use wide ends even though the guest has 32-bit addresses. The caller must
// independently prove allocator provenance, exclusivity and memory coverage.
inline std::optional<StagingLayout> plan_staging(
    std::uint32_t base, const std::array<std::uint32_t, 8> &sizes,
    const std::array<ResourceRange, 48> &resources, ResourceRange manager) {
    constexpr auto limit = std::uint64_t{1} << 32;
    const auto end = std::uint64_t{base} + staging_bytes;
    if (!base || base % 64 || end > limit || !manager.address || !manager.size) return {};
    auto conflicts = [&](ResourceRange r) {
        const auto last = std::uint64_t{r.address} + r.size;
        return !r.address || !r.size || last > limit || (r.address < end && base < last);
    };
    if (conflicts(manager)) return {};
    StagingLayout plan{};
    std::uint64_t cursor = base;
    for (unsigned i = 0; i < sizes.size(); ++i) {
        const auto next = (cursor + sizes[i] + 63) & ~std::uint64_t{63};
        if (!sizes[i] || next > end) return {};
        plan[i] = {static_cast<std::uint32_t>(cursor), sizes[i]};
        cursor = next;
    }
    for (unsigned i = 0; i < resources.size(); ++i) {
        const auto r = resources[i];
        if (!r.address && !r.size) continue;
        if (i / 8 == 4) {
            if (r.address != plan[i%8].address || r.size != plan[i%8].size) return {};
        } else if (conflicts(r)) return {};
    }
    return plan;
}
} // namespace mhf::mhfu
