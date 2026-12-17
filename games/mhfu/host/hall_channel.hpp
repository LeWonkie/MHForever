#pragma once

#include "hall_refresh_queue.hpp"
#include <algorithm>
#include <array>
#include <span>

namespace mhf::mhfu {
// Laboratory side channel. Only the trusted control plane may open a link.
// The transport must authenticate the link and supply a fresh join generation.
class HallChannel {
public:
    using Bytes = std::span<const std::uint8_t>;
    using Appearance = std::array<std::uint8_t, 72>;
    struct Entry {
        Appearance pieces; // six canonical 12-byte entries from a local catalog
        std::uint64_t handle;
    };
    static constexpr std::uint32_t capability = 1;
    static constexpr std::size_t frame_size = 96;

    using Frame = std::array<std::uint8_t, frame_size>;
    static constexpr std::array<std::uint8_t, 8> header{'M','H','F','X','E',2,0,0};

    // One retained snapshot per recipient. Retry the latest revision on the
    // transport's periodic refresh, never enqueue a history of swaps.
    class Publisher {
    public:
        bool start(std::uint64_t generation, std::uint32_t local, std::uint32_t remote) {
            stop();
            if (!(local & remote & capability) || generation <= newest_) return false;
            generation_ = newest_ = generation;
            return true;
        }

        bool publish(const Entry &entry) {
            if (!generation_ || !entry.handle || revision_ == UINT64_MAX ||
                !distinct(entry.pieces)) return false;
            Frame frame{};
            std::copy(header.begin(), header.end(), frame.begin());
            ++revision_;
            for (unsigned i = 0; i < 8; ++i) {
                frame[8+i] = static_cast<std::uint8_t>(generation_ >> (8*i));
                frame[16+i] = static_cast<std::uint8_t>(revision_ >> (8*i));
            }
            std::copy(entry.pieces.begin(), entry.pieces.end(), frame.begin()+24);
            latest_ = frame;
            return true;
        }

        const std::optional<Frame> &latest() const { return latest_; }
        void stop() {
            latest_.reset();
            generation_ = revision_ = 0;
        }
    private:
        std::optional<Frame> latest_;
        std::uint64_t newest_ = 0, generation_ = 0, revision_ = 0;
    };

    bool open(std::uint64_t link, std::uint64_t generation, std::uint64_t current,
              std::uint32_t local, std::uint32_t remote) {
        if (!(local & remote & capability) || !link || !current || generation <= newest_ ||
            count_ >= 3 || !queue_.join(link, generation, current)) return false;
        newest_ = generation;
        ++count_;
        return true;
    }

    bool close(std::uint64_t link, std::uint64_t generation) {
        if (!queue_.leave(link, generation)) return false;
        --count_;
        return true;
    }

    // Complete snapshots tolerate gaps. No network bytes are copied into guest RAM.
    bool receive(std::uint64_t link, Bytes frame, std::span<const Entry> catalog) {
        if (frame.size() != frame_size || !std::equal(header.begin(), header.end(), frame.begin()))
            return false;
        const auto read = [&](std::size_t offset) {
            std::uint64_t n = 0;
            for (unsigned i = 0; i < 8; ++i) n |= std::uint64_t(frame[offset + i]) << (8 * i);
            return n;
        };
        const auto generation = read(8), revision = read(16);
        if (!generation || !revision) return false;
        const auto payload = frame.subspan(24);
        if (!distinct(payload)) return false;
        for (const auto &entry : catalog) {
            if (entry.handle && std::equal(payload.begin(), payload.end(), entry.pieces.begin()))
                return queue_.announce({link, generation, revision, entry.handle}, true);
        }
        return false;
    }

    bool current(const HallRefreshRequest &r) const { return queue_.current(r); }
    HallReloadResult dispatch(HallReloadBackend &backend, bool enabled) {
        return queue_.dispatch(backend, enabled);
    }

private:
    static bool distinct(Bytes payload) {
        for (unsigned i = 0; i < 6; ++i)
            for (unsigned j = 0; j < i; ++j)
                if (payload[12*i+1] == payload[12*j+1]) return false;
        return true;
    }

    HallRefreshQueue queue_;
    std::uint64_t newest_ = 0;
    unsigned count_ = 0;
};
} // namespace mhf::mhfu
