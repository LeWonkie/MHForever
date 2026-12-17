#pragma once

#include "adhocctl.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace hall_lab {
using mhf::psp::adhoc::Mac;
using mhf::psp::adhoc::Peer;
using Word = std::uint32_t;

// All identifiers and units here belong to the simulation, never guest memory.
struct Pose {
    std::array<Word, 3> position; // millimetres, biased by 1,000,000
    Word yaw;                    // hundredths of a degree
    Word animation;
    Word equipment_revision;     // change marker only
    bool operator==(const Pose &) const = default;
};

struct Sample {
    Word room, incarnation, sequence;
    Pose pose;
    bool operator==(const Sample &) const = default;
};

using Packet = std::array<std::uint8_t, 40>;
inline Packet encode(const Sample &s) {
    Packet bytes{'H', 'E', 'U', 1};
    std::size_t offset = 4;
    for (Word value : {s.room, s.incarnation, s.sequence, s.pose.position[0], s.pose.position[1],
                       s.pose.position[2], s.pose.yaw, s.pose.animation, s.pose.equipment_revision}) {
        for (unsigned shift = 0; shift < 32; shift += 8)
            bytes[offset++] = static_cast<std::uint8_t>(value >> shift);
    }
    return bytes;
}

inline std::optional<Sample> decode(std::span<const std::uint8_t> bytes) {
    if (bytes.size() != Packet{}.size() || bytes[0] != 'H' || bytes[1] != 'E' ||
        bytes[2] != 'U' || bytes[3] != 1) return {};
    std::size_t offset = 4;
    auto read = [&] {
        Word value = 0;
        for (unsigned shift = 0; shift < 32; shift += 8)
            value |= Word{bytes[offset++]} << shift;
        return value;
    };
    Sample s{read(), read(), read(), {{read(), read(), read()}, read(), read(), read()}};
    if (!s.room || !s.incarnation || !s.sequence || s.pose.yaw >= 36000 || s.pose.animation > 65535 ||
        std::any_of(s.pose.position.begin(), s.pose.position.end(), [](Word x) { return x > 2000000; }))
        return {};
    return s;
}

struct Member {
    Mac mac;
    Word link_id;
    Word incarnation; // assigned by a trusted coordinator, unique and increasing per room
    bool operator==(const Member &) const = default;
};
struct Avatar {
    Member member;
    std::optional<Sample> last;
    Word highest = 0;
    std::uint64_t received = 0;
};

class Scene {
    Word room_, latest_ = 0;
    std::size_t capacity_;
    std::vector<Avatar> actors_;

public:
    Scene(Word room, std::size_t limit) : room_(room), capacity_(limit <= 20 ? limit : 0) {}
    const auto &actors() const { return actors_; }

    // One observer's view, including self. Admissions are ordered control events,
    // never triggered by pose traffic. Unsupported clients stay on the stock path.
    bool admit(Member m, bool negotiated) {
        if (!room_ || !negotiated || m.mac == Mac{} || (m.mac[0] & 1u) ||
            m.incarnation <= latest_ || actors_.size() >= capacity_) return false;
        for (const auto &a : actors_)
            if (a.member.mac == m.mac || a.member.link_id == m.link_id) return false;
        actors_.push_back({m, {}});
        latest_ = m.incarnation;
        return true;
    }

    // Feed the current control roster after every poll. Include the local identity separately.
    void reconcile(Member self, std::span<const Peer> peers, bool connected) {
        std::erase_if(actors_, [&](const Avatar &a) {
            if (!connected) return true;
            if (a.member == self) return false;
            return std::none_of(peers.begin(), peers.end(), [&](const Peer &p) {
                return p.mac == a.member.mac && p.id == a.member.link_id;
            });
        });
    }

    // Monotonic observer time, never a sender timestamp. Keep replay state.
    void expire(std::uint64_t now, std::uint64_t ttl) {
        for (auto &a : actors_)
            if (now >= a.received && now - a.received >= ttl) a.last.reset();
    }

    bool receive(const Mac &source, Word link, std::span<const std::uint8_t> bytes,
                 std::uint64_t now = 0) {
        const auto s = decode(bytes);
        if (!s || s->room != room_) return false;
        for (auto &a : actors_) {
            if (a.member != Member{source, link, s->incarnation}) continue;
            if (s->sequence <= a.highest || now < a.received) return false;
            a.highest = s->sequence;
            a.received = now;
            a.last = s;
            return true;
        }
        return false;
    }

    // Validate the explicit host order again at departure. No automatic replacement.
    bool can_depart(std::span<const Member> party) const {
        if (party.empty() || party.size() > 4) return false;
        for (std::size_t i = 0; i < party.size(); ++i) {
            for (std::size_t j = 0; j < i; ++j)
                if (party[j] == party[i]) return false;
            if (std::none_of(actors_.begin(), actors_.end(), [&](const Avatar &a) {
                    return a.member == party[i] && a.last.has_value();
                })) return false;
        }
        return true;
    }
};
} // namespace hall_lab
