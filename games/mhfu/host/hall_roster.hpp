#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace hall {
using Mac = std::array<std::uint8_t, 6>;

// The native list has three rows. Its table also needs a fourth entry for the local hunter.
struct Roster {
    static constexpr std::size_t rows = 3;
    struct Hunter {
        Mac mac{};
        std::uint32_t entry{};
    };
    std::array<Hunter, 19> hunters{}; // the other hunters in a hall of 20
    std::size_t count = 0;

    void add(Mac mac, std::uint32_t entry) {
        for (std::size_t i = 0; i < count; ++i) {
            if (hunters[i].mac == mac) return; // still unloading after joining the party
        }
        if (count < hunters.size()) hunters[count++] = {mac, entry};
    }

    std::size_t page(std::size_t current, int direction, const Mac *selected) const {
        if (selected) {
            for (std::size_t i = 0; i < count; ++i) {
                if (hunters[i].mac == *selected) return i / rows;
            }
        }
        const auto pages = std::max<std::size_t>(1, (count + rows - 1) / rows);
        return (current + (direction < 0 ? pages - 1 : direction > 0 ? 1 : 0)) % pages;
    }
};
} // namespace hall
