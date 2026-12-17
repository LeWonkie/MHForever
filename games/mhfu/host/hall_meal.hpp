#pragma once
#include <cstdint>

namespace mhf::mhfu {
struct HallMeal {
    std::uint32_t player = 0, kitchen = 0;
    bool closed = false, updating = false;

    bool begin(std::uint32_t seat, std::uint32_t owner) {
        if (!seat || !owner || player || closed) return false;
        player = seat;
        kitchen = owner;
        return true;
    }
    bool poll(std::uint32_t seat, std::uint32_t owner) {
        if (!player || player != seat || updating) return false;
        if (kitchen != owner) {
            *this = {};
            return false;
        }
        updating = true;
        return true;
    }
    // Consume a paid result once, before invoking any guest effect callback.
    bool finish(std::uint32_t owner, std::int32_t result) {
        if (!updating) return false;
        updating = false;
        if (kitchen != owner) {
            *this = {};
            return false;
        }
        if (!result) return false;
        *this = {};
        closed = true;
        return result == 1;
    }
};
} // namespace mhf::mhfu
