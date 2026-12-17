#include "hall_guest_calls.hpp"
#include "mhfu_region_data.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <set>

namespace mhf::mhfu {
namespace {
namespace region = psp::generated::mhfu_region_data;
constexpr unsigned joint_bytes = 0x250;
constexpr std::array<unsigned, 2> bank_offsets{0x150, 0x1d0};

struct Node {
    std::uint32_t address;
    int parent;
    unsigned tree;
    bool operator==(const Node&) const = default;
};

// The native lookup traverses sibling and child links. Require unique keys,
// canonical disjoint RAM ranges and consistent parents before touching banks.
bool read_tree(psp::Runtime& rt, std::uint32_t player, unsigned tree, unsigned offset, bool strict,
               std::set<std::uint32_t>& starts, std::vector<Node>& nodes) {
    auto& mem = rt.memory();
    const auto root = mem.load32(player + offset);
    if (!root) return false;
    const auto first = nodes.size();
    const auto count = mem.load32(player + offset + 0x14);
    // The constructor fills a root table, not a single unconditional pointer.
    // Accept only one root at allocation start and a complete contiguous traversal.
    if (strict && (mem.load16(player + offset + 0x10) != 1 || !count ||
                   count > 1024 - first || !mem.contains(root, count * joint_bytes))) return false;
    std::vector<Node> pending{{root, -1, tree}};
    std::set<std::uint16_t> keys;
    while (!pending.empty()) {
        const auto node = pending.back();
        pending.pop_back();
        const auto p = node.address;
        if (strict && (p < root || (p - root) % joint_bytes || (p - root) / joint_bytes >= count))
            return false;
        if (p % 4 || p < mem.kPhysicalBase || p >= mem.kPhysicalBase + mem.size() ||
            !mem.contains(p, joint_bytes) || (p < player + 0x1120 && p + joint_bytes > player) ||
            nodes.size() >= 1024) return false;
        const auto next = starts.lower_bound(p);
        if ((next != starts.end() && *next < p + joint_bytes) ||
            (next != starts.begin() && *std::prev(next) + joint_bytes > p)) return false;
        starts.insert(next, p);
        if (!keys.insert(mem.load16(p + 0x114)).second ||
            mem.load32(p + 0x144) != (node.parent < 0 ? 0u : nodes[node.parent].address)) return false;
        const auto sibling = mem.load32(p + 0x148), child = mem.load32(p + 0x14c);
        if (sibling) pending.push_back({sibling, node.parent, tree});
        if (child) pending.push_back({child, static_cast<int>(nodes.size()), tree});
        nodes.push_back(node);
    }
    return !strict || nodes.size() - first == count;
}

bool read_nodes(psp::Runtime& rt, std::uint32_t player, const HallEquipmentLayout& layout,
                std::vector<Node>& nodes) {
    auto& mem = rt.memory();
    if (player != mem.canonical(player) || !mem.contains(player, 0x1120)) return false;
    std::set<std::uint32_t> starts;
    const bool strict = layout != HallEquipmentLayout{};
    if (strict && hall_fuc_equipment_layout() != layout) return false;
    if (!read_tree(rt, player, 0, 0x190, strict, starts, nodes)) return false;
    for (unsigned i = 0; i < layout.size(); ++i) {
        const unsigned offset = layout[i];
        if (!offset) continue;
        if (!read_tree(rt, player, i + 1, offset, true, starts, nodes)) return false;
    }
    return true;
}
}

std::optional<HallEquipmentLayout> hall_fuc_equipment_layout() noexcept {
#if MHF_MHFU_FUC
    if (region::mh_hall_bind_body && region::mh_hall_bind_weapon &&
        region::mh_hall_clear_body && region::mh_hall_clear_weapon) {
        HallEquipmentLayout result{};
        for (unsigned i = 0; i < 5; ++i) result[i] = 0x8d0 + 0x140*i + 0x110;
        result[5] = 0xf80 + 0x110;
        return result;
    }
#endif
    return std::nullopt;
}

std::optional<HallHierarchyPose> hall_capture_hierarchy(psp::Runtime& rt, unsigned slot,
    const HallEquipmentLayout& layout) {
    const auto player = hall_guest_pose(rt, slot);
    if (!player) return std::nullopt;
    auto& mem = rt.memory();
    std::vector<Node> nodes;
    if (!read_nodes(rt, player->player, layout, nodes)) return std::nullopt;
    HallHierarchyPose pose;
    pose.layout = layout;
    pose.player = *player;
    for (const auto& node : nodes) {
        auto& joint = pose.joints.emplace_back();
        joint.tree = node.tree;
        joint.parent = node.parent;
        joint.key = mem.load16(node.address + 0x114);
        for (unsigned j = 0; j < joint.bind.size(); ++j)
            joint.bind[j] = mem.load32(node.address + 0x120 + j * 4);
        for (unsigned b = 0; b < bank_offsets.size(); ++b)
            for (unsigned j = 0; j < joint.banks[b].size(); ++j)
                joint.banks[b][j] = mem.load32(node.address + bank_offsets[b] + j * 4);
    }
    for (unsigned i = 0; i < 2; ++i) {
        const auto chain = player->player + 0x80 + i * 0x40;
        for (unsigned j = 0; j < pose.chains[i].size(); ++j)
            pose.chains[i][j] = mem.load32(chain + 0x10 + j * 4);
        pose.flags[i] = mem.load16(chain + 0x3c);
    }
    return pose;
}

HallFrameCheck hall_compare_progression(const HallPoseFrame& control, const HallPoseFrame& control_next,
    const HallPoseFrame& restored, const HallPoseFrame& restored_next) noexcept {
    if (!control.peer_generation || control.tick == UINT64_MAX || control_next.tick != control.tick + 1 ||
        restored.tick != control.tick || restored_next.tick != control_next.tick ||
        !control.pose.player.player || control.pose.joints.empty()) return HallFrameCheck::incomparable;
    for (const auto* f : {&control_next, &restored, &restored_next}) {
        if (f->peer_generation != control.peer_generation || f->pose.player.player != control.pose.player.player ||
            f->pose.layout != control.pose.layout || f->pose.joints.empty()) return HallFrameCheck::incomparable;
    }
    if (control.pose != restored.pose) return HallFrameCheck::initial_mismatch;
    return control_next.pose == restored_next.pose ? HallFrameCheck::matched : HallFrameCheck::progression_mismatch;
}

HallMotionSeek HallGuestAsyncLoader::restore_hierarchy(const HallRefreshRequest& request,
    std::uint64_t generation, unsigned slot, const HallHierarchyPose& saved, const psp::Context& interrupted,
    const HallEquipmentLayout& layout) noexcept {
    bool writing = false;
    try {
        if (!owns_native(generation) || !current(request) || !commit_evidence(request).complete())
            return HallMotionSeek::deferred;
        auto& mem = runtime_.memory();
        const auto pose = hall_guest_pose(runtime_, slot);
        if (!pose || pose->player != saved.player.player || pose->action != saved.player.action ||
            pose->motion != saved.player.motion || pose->transform != saved.player.transform)
            return HallMotionSeek::deferred;
        const auto resolve = region::mh_hall_resolve_motion;
        const auto vtable = mem.load32(pose->player);
        if (!resolve || runtime_.active_overlay_at(*resolve) || !runtime_.lookup(*resolve) ||
            !mem.contains(vtable, 0x24) || mem.load32(vtable + 0x20) != *resolve) return HallMotionSeek::deferred;
        std::array<std::uint32_t, 2> clips{};
        std::vector<Node> nodes;
        if (saved.layout != layout || !read_nodes(runtime_, pose->player, layout, nodes) ||
            nodes.size() != saved.joints.size()) return HallMotionSeek::deferred;
        const std::array bound{mem.load32(pose->player + 0xb8), mem.load32(pose->player + 0xf8)};
        // Validate the words that will actually be copied, before entering guest code.
        for (unsigned i = 0; i < 2; ++i) {
            if (saved.chains[i][0] != saved.player.cursor[i] || saved.chains[i][1] != saved.player.rate[i] ||
                saved.chains[i][2] != saved.player.duration[i] || saved.chains[i][8] != saved.player.transition_count[i])
                return HallMotionSeek::deferred;
        }
        for (unsigned i = 0; i < 2; ++i) {
            auto ctx = interrupted;
            ctx.gpr[4] = pose->player;
            ctx.gpr[5] = pose->motion[i];
            runtime_.call(ctx, *resolve);
            clips[i] = ctx.gpr[2];
            if (!owns_native(generation) || !current(request) || !commit_evidence(request).complete() ||
                hall_guest_pose(runtime_, slot) != pose || mem.load32(pose->player) != vtable ||
                mem.load32(vtable + 0x20) != *resolve || runtime_.active_overlay_at(*resolve) ||
                !runtime_.lookup(*resolve) ||
                mem.load32(pose->player + 0xb8) != bound[0] || mem.load32(pose->player + 0xf8) != bound[1] ||
                clips[i] != bound[i]) return HallMotionSeek::deferred;
            std::vector<Node> observed;
            if (!read_nodes(runtime_, pose->player, layout, observed) || observed != nodes)
                return HallMotionSeek::deferred;
        }
        // No more guest callbacks between validation and the bank copy.
        for (unsigned i = 0; i < 2; ++i) {
            const auto frame = std::bit_cast<float>(saved.player.cursor[i]);
            const auto duration = std::bit_cast<float>(saved.player.duration[i]);
            if (!std::isfinite(frame) || !std::isfinite(duration) || frame < 0 || frame >= duration ||
                !mem.contains(clips[i], 0x14) || mem.load32(clips[i] + 0x10) != saved.player.duration[i] ||
                mem.load32(pose->player + 0xb8 + i * 0x40) != clips[i]) return HallMotionSeek::deferred;
        }
        for (unsigned i = 0; i < nodes.size(); ++i) {
            const auto& joint = saved.joints[i];
            if (nodes[i].tree != joint.tree || nodes[i].parent != joint.parent ||
                mem.load16(nodes[i].address + 0x114) != joint.key)
                return HallMotionSeek::deferred;
            for (unsigned j = 0; j < joint.bind.size(); ++j)
                if (mem.load32(nodes[i].address + 0x120 + j * 4) != joint.bind[j])
                    return HallMotionSeek::deferred;
        }
        writing = true;
        for (unsigned i = 0; i < nodes.size(); ++i)
            for (unsigned b = 0; b < bank_offsets.size(); ++b)
                for (unsigned j = 0; j < saved.joints[i].banks[b].size(); ++j)
                    mem.store32(nodes[i].address + bank_offsets[b] + j * 4, saved.joints[i].banks[b][j]);
        for (unsigned i = 0; i < 2; ++i) {
            const auto chain = pose->player + 0x80 + i * 0x40;
            for (unsigned j = 0; j < saved.chains[i].size(); ++j)
                mem.store32(chain + 0x10 + j * 4, saved.chains[i][j]);
            mem.store16(chain + 0x3c, saved.flags[i]);
            mem.store8(chain + 0x3e, saved.player.transition_flag[i]);
        }
        return HallMotionSeek::restored;
    } catch (...) {
        return writing ? HallMotionSeek::uncertain : HallMotionSeek::deferred;
    }
}
} // namespace mhf::mhfu
