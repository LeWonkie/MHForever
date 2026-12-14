#pragma once
// --hall-hub parties: a quest's host owns its seats. Players that ask for its quest (they picked it at the board, or
// joined it) are given a seat while one is free, in the order they asked; a seated player keeps it while it asks.
// The host says its seats to the hall, and the game of a player shows only the players of the party it has a seat
// in: the host and the other seated players. Nobody else is ever shown: the rest of the hall are figurants.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace mhf::psp::adhoc::hub {

using Mac = std::array<std::uint8_t, 6>;
inline constexpr std::size_t kMaxSeats = 3;

// The host's seats: those of `previous` still asking, in their order, then new askers in the order given (oldest
// first), at most `places`.
inline std::vector<Mac> seat(const std::vector<Mac> &previous, const std::vector<Mac> &askers, std::size_t places) {
    std::vector<Mac> seats;
    const auto asking = [&](const Mac &m) { return std::find(askers.begin(), askers.end(), m) != askers.end(); };
    for (const Mac &m : previous) {
        if (asking(m) && seats.size() < places) seats.push_back(m);
    }
    for (const Mac &m : askers) {
        if (seats.size() >= places) break;
        if (std::find(seats.begin(), seats.end(), m) == seats.end()) seats.push_back(m);
    }
    return seats;
}

// The players `me`'s game shows. A host: its seats. A player asking a host (`target`): that host and its other
// seated players, once the host's seats (`host_seats`, as the host said them) hold `me`. Otherwise nobody.
inline std::vector<Mac> shown(const Mac &me, bool hosting, const std::vector<Mac> &my_seats, const Mac *target,
                              const std::vector<Mac> *host_seats) {
    if (hosting) return my_seats;
    if (target == nullptr || host_seats == nullptr ||
        std::find(host_seats->begin(), host_seats->end(), me) == host_seats->end()) {
        return {};
    }
    std::vector<Mac> party{*target};
    for (const Mac &m : *host_seats) {
        if (m != me && m != *target) party.push_back(m);
    }
    return party;
}

// A queue of answers given to the game, one per source: a newer one replaces the older of the same source (the board
// asks again and again), and past `cap` entries the oldest goes.
template <class Entry>
void push_latest(std::vector<Entry> &queue, Entry entry, std::size_t cap) {
    std::erase_if(queue, [&](const Entry &e) { return e.source == entry.source; });
    if (queue.size() >= cap) queue.erase(queue.begin());
    queue.push_back(std::move(entry));
}

} // namespace mhf::psp::adhoc::hub
