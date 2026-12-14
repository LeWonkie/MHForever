#pragma once

#include "hall_roster.hpp"
#include <span>

namespace hall {
// Native ULES01213 board traffic. The 24-byte transport envelope declares
// the payload size in network byte order. Joining (66/03) stays separate.
struct Board {
    static constexpr std::size_t rows = 4;
    struct Page { std::size_t first, last, next; };
    static Page page(std::size_t count, std::size_t requested) {
        if (!count) return {};
        const auto pages = 1 + (count - 1) / rows;
        const auto current = requested % pages;
        const auto start = current * rows;
        return {start, start + std::min(rows, count - start), (current + 1) % pages};
    }
    enum class Message { none, list, listing, details, party };
    static Message classify(std::span<const std::uint8_t> d, const Mac &source, const Mac &local) {
        if (d.size() < 24 || d[4] != 1 || d[6] != 0x66 || 24u + 256u * d[8] + d[9] != d.size()) return Message::none;
        const auto address = d.subspan(14, 6);
        if (d[7] == 1 && d[5] == 16 && d.size() == 24 &&
            std::all_of(address.begin(), address.end(), [](auto b) { return b == 255; })) return Message::list;
        if (!std::equal(address.begin(), address.end(), local.begin())) return Message::none;
        if (d[7] == 2 && d[5] == 16 && d.size() == 119 &&
            std::equal(source.begin(), source.end(), d.begin() + 26)) return Message::listing;
        if (d[7] == 5 && d[5] == 1 && d.size() == 24) return Message::details;
        if (d[7] == 5 && d[5] == 2 && d.size() >= 25) {
            const auto members = d[24];
            // After the count, the native reply carries 193 bytes per member, host first.
            if (members >= 1 && members <= 4 && d.size() == 25u + 193u * members &&
                std::equal(source.begin(), source.end(), d.begin() + 27)) return Message::party;
        }
        return Message::none;
    }
};
}
