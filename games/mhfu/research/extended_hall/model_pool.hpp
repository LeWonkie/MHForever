#pragma once

#include "proxy.hpp"
#include <memory>

namespace hall_lab {

// Host-only storage. No guest slot number or address crosses this API.
using Bytes = std::span<const std::uint8_t>;
using Parts = std::array<Bytes, 7>;
struct ModelKey {
    Word room;
    Member owner;
    Word revision;
    bool operator==(const ModelKey &) const = default;
};

class ModelPool {
    // EU getPlayerFixVram part starts and one end sentinel. These gaps
    // are ceilings for the lab, not lengths inferred from game files.
    static constexpr std::array<std::size_t, 8> bounds{
        0, 0x5800, 0x6800, 0x9000, 0xe800, 0x12800, 0x17000, 0x1a800
    };
    struct Block {
        alignas(16) std::array<std::uint8_t, bounds.back()> bytes{};
        std::array<std::size_t, 7> lengths{};
    };
    struct Entry {
        ModelKey key;
        Pose pose;
        std::unique_ptr<Block> block;
    };
    std::vector<Entry> entries_;

public:
    static constexpr std::size_t capacity(std::size_t part) {
        return part < 7 ? bounds[part+1]-bounds[part] : 0;
    }
    std::size_t size() const { return entries_.size(); }
    std::size_t allocated_bytes() const {
        return std::count_if(entries_.begin(), entries_.end(),
            [](const Entry &e) { return bool(e.block); }) * bounds.back();
    }

    // Refresh on the same thread before every render pass. A missing native
    // mapping, a quest transition or a lost hall confirmation drops all extras.
    void sync(const Scene &scene, const std::array<Member, 4> &native, bool confirmed_hall) {
        if (!confirmed_hall || !scene.can_depart(native)) {
            entries_.clear();
            return;
        }
        std::vector<Entry> next;
        next.reserve(scene.actors().size()-native.size());
        for (const auto &actor : scene.actors()) {
            if (!actor.last || std::find(native.begin(),native.end(),actor.member) != native.end()) continue;
            const auto &s = *actor.last;
            const ModelKey key{s.room,actor.member,s.pose.equipment_revision};
            Entry &entry = next.emplace_back(Entry{key,s.pose,{}});
            for (auto &old : entries_) {
                if (old.key == key) {
                    entry.block = std::move(old.block);
                    break;
                }
            }
        }
        entries_.swap(next);
    }

    // Local model resolver only. Never accept executable display lists from a peer.
    // Validate the entire input before replacing a previous complete revision.
    bool stage(ModelKey key, const Parts &parts) {
        auto it = std::find_if(entries_.begin(),entries_.end(),
                               [&](const Entry &e) { return e.key == key; });
        if (it == entries_.end()) return false;
        for (std::size_t i = 0; i < parts.size(); ++i)
            if (parts[i].empty() || parts[i].size() > capacity(i)) return false;
        auto block = std::make_unique<Block>();
        for (std::size_t i = 0; i < parts.size(); ++i) {
            std::copy(parts[i].begin(),parts[i].end(),block->bytes.begin()+bounds[i]);
            block->lengths[i] = parts[i].size();
        }
        it->block = std::move(block);
        return true;
    }

    // Borrowed spans are valid only during the callback. No PSP draw submission.
    template<class Sink>
    void visit(const Draw &camera, Sink &&sink) const {
        for (const auto &entry : entries_) {
            if (!entry.block) continue;
            const auto rig = project(entry.pose,camera);
            if (!rig) continue;
            Parts views;
            for (std::size_t i = 0; i < views.size(); ++i)
                views[i] = Bytes(entry.block->bytes).subspan(bounds[i],entry.block->lengths[i]);
            sink(entry.key,*rig,views);
        }
    }
};
} // namespace hall_lab
