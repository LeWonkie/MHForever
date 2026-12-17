#pragma once

#include <array>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <optional>
#include <string_view>
#include <utility>

namespace hall_lab {
struct Models {
    std::uint32_t object{}, reserved{};
    std::array<std::uint8_t,6> referenced{}, ready{}, pending{}, other{};
    bool operator==(const Models &) const = default;
};

// ULES01213 v1.01 only. Do not follow any model or VRAM pointer.
template<class Memory>
std::optional<Models> read_models(const Memory &mem) {
    constexpr std::uint32_t global = 0x08a62c5c, extent = 0x803d8 + 48;
    if (!mem.contains(global,4)) return {};
    Models m;
    m.object = mem.load32(global);
    if (m.object < 0x08800000u || m.object > 0x0a000000u - extent ||
        (m.object & 3u) || !mem.contains(m.object,extent)) return {};
    m.reserved = mem.load32(m.object+0x80234);
    for (unsigned i = 0; i < 48; ++i) {
        const auto group = i/8;
        const auto bit = static_cast<std::uint8_t>(1u << (i%8));
        if (mem.load32(m.object+0x80258+4*i)) m.referenced[group] |= bit;
        const auto state = mem.load8(m.object+0x803d8+i);
        if (state == 3) m.ready[group] |= bit;
        else if (state == 1 || state == 2) m.pending[group] |= bit;
        else if (state) m.other[group] |= bit;
    }
    return m;
}

struct Slots {
    std::uint32_t sys{}, manager{}, local{};
    unsigned loading{}, id_mismatch{}, unreadable{}, presence{};
    std::array<std::uint32_t, 6> pointers{};
    std::optional<Models> models;
};

template<class Memory>
std::optional<Slots> read_slots(const Memory &mem, std::uint32_t sys_global, std::uint32_t manager_global) {
    auto valid = [&](std::uint32_t p, std::uint32_t n) {
        return p >= 0x08800000u && p <= 0x0a000000u - n && !(p & 3u) && mem.contains(p, n);
    };
    if (!valid(sys_global, 4) || !valid(manager_global, 4)) return {};
    Slots s;
    s.sys = mem.load32(sys_global);
    s.manager = mem.load32(manager_global);
    if (!valid(s.sys, 0x30 + 140*5 + 1) || !valid(s.manager, 0x3c)) return {};
    s.local = mem.load8(s.sys + 0x28);
    if (s.local >= s.pointers.size()) return {};
    for (unsigned i = 0; i < s.pointers.size(); ++i) {
        const auto p = mem.load32(s.manager + 0x0c + 4 * i);
        if (p && !valid(p, 4)) return {};
        s.pointers[i] = p;
        const unsigned bit = 1u << i;
        // EU lobby stage zero sets this byte before the Player exists.
        if (mem.load8(s.sys + 0x30 + 140*i)) s.presence |= bit;
        if (mem.load32(s.manager + 0x24 + 4*i)) s.loading |= bit;
        // The EU registration routine stores the index at Player+0x1e4.
        if (p && !valid(p, 0x1e5)) s.unreadable |= bit;
        else if (p && mem.load8(p + 0x1e4) != i) s.id_mismatch |= bit;
    }
    return s;
}

enum class Area { Outside, Lobby, Quest };
struct Change {
    bool baseline{};
    unsigned occupied{}, appeared{}, cleared{}, replaced{}, aliases{};
};

class Observer {
    std::optional<Slots> last_;
    Area area_ = Area::Outside;

public:
    bool reset() {
        const bool active = last_.has_value();
        last_.reset();
        area_ = Area::Outside;
        return active;
    }

    std::optional<Change> update(Area area, const Slots &next) {
        Change c;
        c.baseline = !last_ || area != area_ || next.manager != last_->manager || next.sys != last_->sys;
        if (!c.baseline && last_->pointers == next.pointers && last_->local == next.local &&
            last_->loading == next.loading && last_->id_mismatch == next.id_mismatch &&
            last_->unreadable == next.unreadable && last_->presence == next.presence &&
            last_->models == next.models) return {};
        for (unsigned i = 0; i < next.pointers.size(); ++i) {
            const unsigned bit = 1u << i;
            const auto p = next.pointers[i];
            if (p) {
                c.occupied |= bit;
                for (unsigned j = 0; j < i; ++j)
                    if (next.pointers[j] == p) c.aliases |= bit | (1u << j);
            }
            if (c.baseline || last_->pointers[i] == p) continue;
            if (!p) c.cleared |= bit;
            else if (!last_->pointers[i]) c.appeared |= bit;
            else c.replaced |= bit;
        }
        area_ = area;
        last_ = next;
        return c;
    }
};

// Read only on the emulation thread. Never install an additional guest hook.
template<class Runtime>
void attach_trace(std::function<void()> &poll, Runtime &runtime, std::uint32_t sys,
                  std::uint32_t manager, std::uint32_t overlay_base) {
    poll = [previous = std::move(poll), &runtime, sys, manager, overlay_base,
            observer = Observer{}, next = std::uint64_t{}]() mutable {
        if (previous) previous();
        const auto now = runtime.now_us();
        if (now < next) return;
        next = now + 16000;
        const auto *program = runtime.active_overlay_at(overlay_base + 64u);
        const std::string_view name = program && program->name ? program->name : "";
        const Area area = name.ends_with("_ovl_lobby_task") ? Area::Lobby :
                          name.ends_with("_ovl_game_task") ? Area::Quest : Area::Outside;
        auto slots = area == Area::Outside ? std::nullopt : read_slots(runtime.memory(), sys, manager);
        if (slots && area == Area::Lobby) slots->models = read_models(runtime.memory());
        const auto stamp = static_cast<unsigned long long>(now);
        if (!slots) {
            if (observer.reset()) std::fprintf(stderr, "[eu-slots] us=%llu reset\n", stamp);
            return;
        }
        if (auto c = observer.update(area, *slots)) {
            std::fprintf(stderr, "[eu-slots] us=%llu overlay=%s baseline=%u local=%u occupied=%02x "
                         "appeared=%02x cleared=%02x replaced=%02x aliases=%02x loading=%02x mismatch=%02x unreadable=%02x presence=%02x\n",
                         stamp, area == Area::Lobby ? "lobby_task" : "game_task",
                         unsigned(c->baseline), unsigned(slots->local), c->occupied,
                         c->appeared, c->cleared, c->replaced, c->aliases,
                         slots->loading, slots->id_mismatch, slots->unreadable, slots->presence);
            if (area == Area::Lobby) {
                if (!slots->models) {
                    std::fprintf(stderr,"[eu-models] us=%llu unavailable\n",stamp);
                    return;
                }
                const auto &m = *slots->models;
                std::fprintf(stderr,"[eu-models] us=%llu reserved=%x",stamp,unsigned(m.reserved));
                for (unsigned i = 0; i < 6; ++i)
                    std::fprintf(stderr," g%u=%02x/%02x/%02x/%02x",i,unsigned(m.referenced[i]),
                                 unsigned(m.pending[i]),unsigned(m.ready[i]),unsigned(m.other[i]));
                std::fputc('\n',stderr);
            }
        }
    };
}
} // namespace hall_lab
