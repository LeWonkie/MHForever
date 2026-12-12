#include "check.hpp"
#include "hall_guest_calls.hpp"
#include "mhfu_region_data.hpp"
#include <algorithm>
#include <array>
#include <bit>

using namespace mhf::psp;
using namespace mhf::mhfu;
namespace region = mhf::psp::generated::mhfu_region_data;
namespace {
unsigned calls = 0;
std::array<std::uint32_t, 4> previous{};
constexpr std::uint32_t manager_address = 0x08891000, sys_address = 0x08892000;
bool simulate_loader = false;
HallGuestCalls* competing_bridge = nullptr;
class Loader final : public HallGuestAsyncLoader {
public:
    Loader(HallGuestCalls& bridge, const Context& c) : HallGuestAsyncLoader(bridge), context(c) {}
    const Context& context;
    bool owned = true, exact = true, live = true;
    bool dispatcher = true, boundary = false;
    using HallGuestAsyncLoader::restore_hierarchy;
    bool current(const HallRefreshRequest&) noexcept override { return live; }
    HallReloadReadiness boundary_evidence(const HallRefreshRequest&) noexcept override { return {true,true,true,boundary,true,true}; }
    HallReloadBackend::Commit replace(const HallRefreshRequest&, std::uint64_t) noexcept override {
        return HallReloadBackend::Commit::uncertain;
    }
    Drain drain(std::uint64_t, bool) noexcept override { return Drain::clean; }
    void block_staging() noexcept override { owned = false; }
protected:
    ReservationCandidate reservation_candidate() noexcept override { return {4, dispatcher}; }
    StagedLoad staged_load(const HallRefreshRequest&, std::uint64_t) noexcept override { return {&context, 4, exact}; }
};
constexpr std::uint32_t clip = 0x08898000;
bool fail_second_seek = false;
enum class Fault { none, leave, invalidate_first, change_action, queue_job, replace_root, detach };
Fault fault = Fault::none;
unsigned resolves = 0, seeks = 0;
void resolve_clip(Runtime& rt, Context& ctx) {
    ++resolves;
    auto& mem = rt.memory();
    if (fault == Fault::leave) mem.store32(manager_address + 0x10, 0);
    if (fault == Fault::replace_root) mem.store32(ctx.gpr[4] + 0x190, 0);
    if (fault == Fault::detach) mem.store32(ctx.gpr[4] + 0x1090, 0);
    if (fault == Fault::invalidate_first && ctx.gpr[5] == 1) mem.store32(clip + 0x10, 0);
    if (fault == Fault::queue_job) mem.store32(mem.load32(*region::mh_hall_job_queue), 1);
    ctx.gpr[2] = clip + 32 * ctx.gpr[5];
}
void seek_clip(Runtime& rt, Context& ctx) {
    ++seeks;
    if (fault == Fault::change_action) rt.memory().store8(ctx.gpr[4] - 0x80 + 0x298, 1);
    const auto i = ctx.gpr[8];
    MHF_CHECK(i < 2 && ctx.gpr[7] == 0);
    if (i > 1 || (i == 1 && fail_second_seek)) return;
    auto& mem = rt.memory();
    const auto chain = ctx.gpr[4] + i * 0x40;
    mem.store32(chain + 0x38, ctx.gpr[5]);
    mem.store32(chain + 0x10, std::bit_cast<std::uint32_t>(static_cast<float>(ctx.gpr[6])));
    mem.store32(chain + 0x18, mem.load32(ctx.gpr[5] + 0x10));
}
void synthetic(Runtime& rt, Context& c) {
    ++calls;
    std::copy_n(c.gpr.begin() + 4, 4, previous.begin());
    if (simulate_loader) {
        MHF_CHECK(c.gpr[4] == manager_address && c.gpr[5] == 4);
        // Simulate a higher-priority consumer entering while the loader is on the stack.
        const std::array<std::uint32_t, 2> args{manager_address, 4};
        MHF_CHECK(!competing_bridge->invoke(rt, c, HallGuestStep::release_slot, args, true, true));
        const auto addr = manager_address + 0x24 + 4 * 4;
        const auto step = rt.memory().load32(addr);
        rt.memory().store32(addr, step == 7 ? 0u : step + 1);
        c.gpr[2] = step == 7 ? 1u : 0u;
    } else c.gpr[2] = 17;
    c.gpr[16] = 0x1234;
}
}
int main() {
    Runtime rt(RuntimeOptions{});
    Context ctx{};
    ctx.gpr[16] = 42;
    HallGuestCalls bridge(rt);
    const std::array entries{region::mh_hall_clear_body, region::mh_hall_clear_weapon,
        region::mh_hall_exchange_resources, region::mh_hall_bind_body, region::mh_hall_bind_weapon,
        region::mh_hall_load_slot, region::mh_hall_release_slot};
    const std::array<std::uint32_t, 4> args{1, 2, 3, 4};
    MHF_CHECK(!bridge.mapped(rt));
    MHF_CHECK(!bridge.invoke(rt, ctx, HallGuestStep::exchange, args, true, true));
    if (!entries[0]) {
        MHF_CHECK(!hall_fuc_equipment_layout());
        MHF_CHECK(std::none_of(entries.begin(), entries.end(), [](auto a) { return a.has_value(); }));
        MHF_CHECK(calls == 0);
        return mhf::test::finish("test_hall_guest_calls_unmapped");
    }
    std::array<FunctionEntry, entries.size() + 2> functions{};
    for (std::size_t i = 0; i < entries.size(); ++i) {
        MHF_CHECK(entries[i].has_value());
        if (!entries[i]) return 1;
        functions[i] = {*entries[i], synthetic};
    }
    functions[entries.size()] = {*region::mh_hall_resolve_motion, resolve_clip};
    functions[entries.size()+1] = {*region::mh_hall_seek_motion, seek_clip};
    std::sort(functions.begin(), functions.end(), [](auto a, auto b) { return a.address < b.address; });
    const Program program{"synthetic", 0, 0, functions, {}, 0x08804000, 0x08910000, -1, {}};
    rt.add_program(program);
    MHF_CHECK(bridge.mapped(rt));
    MHF_CHECK(!bridge.invoke(rt, ctx, HallGuestStep::exchange, args, false, true));
    MHF_CHECK(!bridge.invoke(rt, ctx, HallGuestStep::exchange, args, true, false));
    MHF_CHECK(!bridge.invoke(rt, ctx, HallGuestStep::clear_body, args, true, true));
    MHF_CHECK(calls == 0);
    MHF_CHECK(bridge.invoke(rt, ctx, HallGuestStep::exchange, args, true, true) == 17u);
    MHF_CHECK(previous == args);
    const auto pair = std::span(args).first(2);
    MHF_CHECK(!bridge.invoke(rt, ctx, HallGuestStep::load_slot, pair, true, true));
    MHF_CHECK(bridge.invoke(rt, ctx, HallGuestStep::load_slot, pair, true, false) == 17u);
    MHF_CHECK(previous[0] == 1 && previous[1] == 2 && previous[2] == 0 && previous[3] == 0);
    MHF_CHECK(ctx.gpr[16] == 42 && ctx.gpr[2] == 0 && calls == 2);
    auto& mem = rt.memory();
    mem.store32(*region::mh_player_manager, manager_address);
    mem.store32(*region::mh_game_sys, sys_address);
    constexpr std::uint32_t obj = 0x088a0000, descriptors = 0x08894000, player = 0x08895000;
    mem.store32(*region::mh_hall_obj_manager, obj);
    mem.store32(*region::mh_hall_motion_descriptors, descriptors);
    const auto vacant = hall_guest_resources(rt, 4);
    MHF_CHECK(vacant && vacant->vacant());
    mem.store8(obj + 0x803d8 + 32, 3);
    MHF_CHECK(!hall_guest_resources(rt, 4)->vacant());
    mem.store8(obj + 0x803d8 + 32, 0);
    mem.store32(descriptors + 12 * 5 + 4, 0x08896000);
    MHF_CHECK(!hall_guest_resources(rt, 4)->vacant());
    mem.store32(descriptors + 12 * 5 + 4, 0);
    mem.store32(manager_address + 0x0c + 4, player);
    mem.store16(player + 0x1e6, 1);
    for (unsigned i = 0; i < 2; ++i) {
        mem.store32(player + 0x90 + i*0x40, std::bit_cast<std::uint32_t>(2.0f));
        mem.store32(player + 0x98 + i*0x40, std::bit_cast<std::uint32_t>(10.0f));
    }
    constexpr auto vtable = 0x08897000u;
    mem.store32(player, vtable);
    mem.store32(vtable + 0x20, *region::mh_hall_resolve_motion);
    mem.store16(player + 0x326, 1);
    const auto length = std::bit_cast<std::uint32_t>(10.0f);
    mem.store32(clip + 0x10, length);
    mem.store32(clip + 32 + 0x10, length);
    const auto saved_pose = hall_guest_pose(rt, 1);
    MHF_CHECK(saved_pose && saved_pose->integer_candidate());
    mem.store32(player + 0xd0, std::bit_cast<std::uint32_t>(2.5f));
    MHF_CHECK(!hall_guest_pose(rt, 1)->integer_candidate());
    mem.store32(player + 0xd0, std::bit_cast<std::uint32_t>(2.0f));
    mem.store32(player + 0xf0, 1);
    MHF_CHECK(!hall_guest_pose(rt, 1)->integer_candidate());
    mem.store32(player + 0xf0, 0);
    MHF_CHECK(hall_guest_pose(rt, 1) == saved_pose);
    const HallReloadReadiness ready{true,true,true,true,true,true};
    mem.store32(player + 0x90, 0);
    mem.store32(player + 0xd0, 0);
    mem.store32(clip + 32 + 0x10, 0);
    MHF_CHECK(bridge.seek_motion(ctx, 1, *saved_pose, ready) == HallMotionSeek::deferred);
    MHF_CHECK(!mem.load32(player + 0x90));
    mem.store32(clip + 32 + 0x10, length);
    fault = Fault::leave;
    resolves = seeks = 0;
    MHF_CHECK(bridge.seek_motion(ctx, 1, *saved_pose, ready) == HallMotionSeek::deferred);
    MHF_CHECK(resolves == 1 && seeks == 0);
    mem.store32(manager_address + 0x10, player);
    fault = Fault::invalidate_first;
    MHF_CHECK(bridge.seek_motion(ctx, 1, *saved_pose, ready) == HallMotionSeek::deferred);
    MHF_CHECK(seeks == 0);
    mem.store32(clip + 0x10, length);
    fault = Fault::change_action;
    seeks = 0;
    MHF_CHECK(bridge.seek_motion(ctx, 1, *saved_pose, ready) == HallMotionSeek::uncertain);
    MHF_CHECK(seeks == 1 && !mem.load32(player + 0xd0));
    mem.store8(player + 0x298, 0);
    fault = Fault::none;
    fail_second_seek = true;
    MHF_CHECK(bridge.seek_motion(ctx, 1, *saved_pose, ready) == HallMotionSeek::uncertain);
    fail_second_seek = false;
    MHF_CHECK(bridge.seek_motion(ctx, 1, *saved_pose, ready) == HallMotionSeek::restored);
    MHF_CHECK(hall_guest_pose(rt, 1) == saved_pose);
    mem.store32(player + 0x200, 123);
    MHF_CHECK(hall_guest_pose(rt, 1) != saved_pose);
    MHF_CHECK(!hall_guest_pose(rt, 0));
    const auto record = sys_address + 0x30 + 140 * 4;
    const auto counter = manager_address + 0x24 + 4 * 4;
    competing_bridge = &bridge;
    simulate_loader = true;
    Loader loader(bridge, ctx);
    HallStagingLease lease;
    HallAsyncReload async(loader, lease);
    const HallRefreshRequest request{1,2,3,4};
    constexpr std::uint32_t jobs = 0x08899000;
    mem.store32(*region::mh_hall_job_queue, jobs);
    MHF_CHECK(!async.start(request, true)); // queue address belongs to an inactive overlay
    const auto entry = *region::mh_hall_job_enqueue;
    const Program lobby{"synthetic_ovl_lobby_task", entry, 0, {}, {}, entry, entry+4, 50, {}};
    rt.add_overlay(lobby);
    MHF_CHECK(rt.activate_overlay(50));
    mem.store32(jobs + 7 * 132, 2);
    MHF_CHECK(!async.start(request, true));
    mem.store32(jobs + 7 * 132, 0);
    loader.dispatcher = false;
    MHF_CHECK(!async.start(request, true));
    loader.dispatcher = true;
    MHF_CHECK(async.start(request, true));
    constexpr auto root = 0x088b0000u, child = root + 0x250u;
    constexpr auto rebound = root + 0x1000u, rebound_child = rebound + 0x250u;
    mem.store32(player + 0x190, root);
    mem.store32(root + 0x14c, child);
    mem.store32(child + 0x144, root);
    mem.store16(child + 0x114, 7);
    mem.store32(child + 0x120, 171);
    mem.store32(root + 0x150, 43);
    mem.store32(child + 0x218, 91);
    mem.store32(player + 0x90, std::bit_cast<std::uint32_t>(2.5f));
    mem.store32(player + 0xb0, 3);
    mem.store32(player + 0xb4, std::bit_cast<std::uint32_t>(0.25f));
    mem.store8(player + 0xbe, 1);
    const auto hierarchy = hall_capture_hierarchy(rt, 1);
    MHF_CHECK(hierarchy && hierarchy->joints.size() == 2);
    if (!hierarchy) return 1;
    mem.store32(player + 0x190, rebound);
    mem.store32(rebound + 0x14c, rebound_child);
    mem.store32(rebound_child + 0x144, rebound);
    mem.store16(rebound_child + 0x114, 7);
    mem.store32(rebound_child + 0x148, rebound_child);
    MHF_CHECK(!hall_capture_hierarchy(rt, 1));
    mem.store32(rebound_child + 0x148, 0);
    mem.store32(player + 0x90, 0);
    mem.store32(player + 0xb0, 0);
    mem.store32(player + 0xb4, 0);
    mem.store8(player + 0xbe, 0);
    loader.boundary = true;
    MHF_CHECK(loader.restore_hierarchy(request, 1, 1, *hierarchy, ctx) == HallMotionSeek::deferred);
    MHF_CHECK(!mem.load32(rebound + 0x150) && !mem.load32(player + 0x90));
    mem.store32(rebound_child + 0x120, 171);
    fault = Fault::queue_job;
    resolves = 0;
    MHF_CHECK(loader.restore_hierarchy(request, 1, 1, *hierarchy, ctx) == HallMotionSeek::deferred);
    MHF_CHECK(resolves == 1 && !mem.load32(rebound + 0x150));
    mem.store32(jobs, 0);
    fault = Fault::replace_root;
    resolves = 0;
    MHF_CHECK(loader.restore_hierarchy(request, 1, 1, *hierarchy, ctx) == HallMotionSeek::deferred);
    MHF_CHECK(resolves == 1 && !mem.load32(rebound + 0x150));
    mem.store32(player + 0x190, rebound);
    fault = Fault::none;
    auto stale = *hierarchy;
    stale.chains[1][0] = 0x7fc00000; // raw cursor disagrees with the validated snapshot
    MHF_CHECK(loader.restore_hierarchy(request, 1, 1, stale, ctx) == HallMotionSeek::deferred);
    MHF_CHECK(!mem.load32(rebound + 0x150) && !mem.load32(player + 0x90));
    MHF_CHECK(loader.restore_hierarchy(request, 2, 1, *hierarchy, ctx) == HallMotionSeek::deferred);
    MHF_CHECK(loader.restore_hierarchy(request, 1, 1, *hierarchy, ctx) == HallMotionSeek::restored);
    MHF_CHECK(mem.load32(rebound + 0x150) == 43 && mem.load32(rebound_child + 0x218) == 91);
    MHF_CHECK(hall_guest_pose(rt, 1) == hierarchy->player);
    MHF_CHECK(mem.load32(player + 0xb4) == std::bit_cast<std::uint32_t>(0.25f));
    MHF_CHECK(mem.load32(rebound_child + 0x144) == rebound && mem.load32(player + 0xf8) == clip + 32);
    // Synthetic RAM, FUC field offsets. Keys may repeat across different models.
    constexpr HallEquipmentLayout parts{0x9e0, 0xb20, 0xc60, 0xda0, 0xee0, 0x1090};
    MHF_CHECK(hall_fuc_equipment_layout() == parts);
    mem.store16(player + 0x1a0, 1);
    mem.store32(player + 0x1a4, 2);
    constexpr auto source = root + 0x3000u, target = root + 0x5000u;
    for (unsigned i = 0; i < parts.size(); ++i) {
        mem.store32(player + parts[i], source + 0x300*i);
        mem.store16(player + parts[i] + 0x10, 1);
        mem.store32(player + parts[i] + 0x14, 1);
        mem.store32(source + 0x300*i + 0x150, 100 + i);
        mem.store32(source + 0x300*i + 0x218, 200 + i);
    }
    const auto full = hall_capture_hierarchy(rt, 1, parts);
    MHF_CHECK(full && full->joints.size() == 8);
    if (!full) return 1;
    auto invalid = parts;
    invalid[1] = 0;
    MHF_CHECK(!hall_capture_hierarchy(rt, 1, invalid));
    invalid[1] = 0xa10; // a valid model base, but not its root table
    MHF_CHECK(!hall_capture_hierarchy(rt, 1, invalid));
    invalid[1] = parts[0];
    MHF_CHECK(!hall_capture_hierarchy(rt, 1, invalid));
    mem.store32(player + parts.back(), source + 4);
    MHF_CHECK(!hall_capture_hierarchy(rt, 1, parts));
    for (unsigned i = 0; i < parts.size(); ++i) mem.store32(player + parts[i], target + 0x300*i);
    mem.store32(rebound + 0x150, 0);
    constexpr auto last = target + 5*0x300;
    const auto header = player + parts.back();
    for (unsigned roots : {0u, 2u, 5u}) {
        mem.store16(header + 0x10, static_cast<std::uint16_t>(roots));
        MHF_CHECK(loader.restore_hierarchy(request, 1, 1, *full, ctx, parts) == HallMotionSeek::deferred);
    }
    mem.store16(header + 0x10, 1);
    for (unsigned count : {0u, 2u, 1024u, 0xffffffffu}) {
        mem.store32(header + 0x14, count);
        MHF_CHECK(!hall_capture_hierarchy(rt, 1, parts));
    }
    mem.store32(header + 0x14, 1);
    mem.store32(header, target + 0x220); // overlaps only the tail of the first joint
    MHF_CHECK(!hall_capture_hierarchy(rt, 1, parts));
    mem.store32(header, last);
    MHF_CHECK(!mem.load32(rebound + 0x150) && !mem.load32(target + 0x150));
    mem.store32(last + 0x120, 42);
    MHF_CHECK(loader.restore_hierarchy(request, 1, 1, *full, ctx, parts) == HallMotionSeek::deferred);
    MHF_CHECK(!mem.load32(rebound + 0x150) && !mem.load32(target + 0x150));
    mem.store32(last + 0x120, 0);
    MHF_CHECK(loader.restore_hierarchy(request, 1, 1, *full, ctx) == HallMotionSeek::deferred);
    fault = Fault::detach;
    resolves = 0;
    MHF_CHECK(loader.restore_hierarchy(request, 1, 1, *full, ctx, parts) == HallMotionSeek::deferred);
    MHF_CHECK(resolves == 1 && !mem.load32(rebound + 0x150) && !mem.load32(target + 0x150));
    fault = Fault::none;
    mem.store32(player + parts.back(), last);
    MHF_CHECK(loader.restore_hierarchy(request, 1, 1, *full, ctx, parts) == HallMotionSeek::restored);
    const auto after = hall_capture_hierarchy(rt, 1, parts);
    MHF_CHECK(after == full && mem.load32(player + parts.back()) == last);
    if (!after) return 1;

    // Independent expected step: one blend tick and a change to the final attachment.
    const HallPoseFrame control{7, 42, *full}, restored{7, 42, *after};
    HallPoseFrame expected{7, 43, *full};
    expected.pose.chains[0][8] = expected.pose.player.transition_count[0] = 2;
    expected.pose.joints.back().banks[1].back() = 206;
    mem.store32(player + 0xb0, 2);
    mem.store32(last + 0x218, 206);
    const auto stepped = hall_capture_hierarchy(rt, 1, parts);
    MHF_CHECK(stepped.has_value());
    if (!stepped) return 1;
    HallPoseFrame observed{7, 43, *stepped};
    MHF_CHECK(hall_compare_progression(control, expected, restored, observed) == HallFrameCheck::matched);
    observed.pose.joints.back().banks[1].back() = 205;
    MHF_CHECK(hall_compare_progression(control, expected, restored, observed) == HallFrameCheck::progression_mismatch);
    observed.pose = *after;
    MHF_CHECK(hall_compare_progression(control, expected, restored, observed) == HallFrameCheck::progression_mismatch);
    observed.tick = 44;
    MHF_CHECK(hall_compare_progression(control, expected, restored, observed) == HallFrameCheck::incomparable);
    observed = expected;
    observed.peer_generation++;
    MHF_CHECK(hall_compare_progression(control, expected, restored, observed) == HallFrameCheck::incomparable);
    auto wrong = restored;
    wrong.pose.flags[0] ^= 1;
    MHF_CHECK(hall_compare_progression(control, expected, wrong, expected) == HallFrameCheck::initial_mismatch);
    mem.store32(player + 0xb0, 3);
    // The FUC attachment update touches bank zero of joints 2 and 3.
    // Reproduce the observed word locations without invoking an extra guest tick.
    constexpr auto held = root + 0x8000u;
    mem.store32(header, held);
    mem.store32(header + 0x14, 4);
    for (unsigned i = 1; i < 4; ++i) {
        const auto joint = held + i * 0x250;
        mem.store16(joint + 0x114, static_cast<std::uint16_t>(i));
        mem.store32(joint + 0x144, held);
        if (i < 3) mem.store32(joint + 0x148, joint + 0x250);
    }
    mem.store32(held + 0x14c, held + 0x250);
    const auto baseline = hall_capture_hierarchy(rt, 1, parts);
    MHF_CHECK(baseline && baseline->joints.size() == 11);
    if (!baseline) return 1;
    const HallPoseFrame start{7, 50, *baseline};
    mem.store32(held + 0x620, std::bit_cast<std::uint32_t>(1.5f));
    mem.store32(held + 0x870, std::bit_cast<std::uint32_t>(2.5f));
    const auto advanced = hall_capture_hierarchy(rt, 1, parts);
    MHF_CHECK(advanced.has_value());
    if (!advanced) return 1;
    const HallPoseFrame reference{7, 51, *advanced};
    MHF_CHECK(advanced->joints[9].banks[0][12] == std::bit_cast<std::uint32_t>(1.5f));
    MHF_CHECK(advanced->joints[10].banks[0][12] == std::bit_cast<std::uint32_t>(2.5f));
    MHF_CHECK(loader.restore_hierarchy(request, 1, 1, *baseline, ctx, parts) == HallMotionSeek::restored);
    MHF_CHECK(hall_capture_hierarchy(rt, 1, parts) == baseline);
    mem.store32(held + 0x620, std::bit_cast<std::uint32_t>(1.5f));
    const auto partial = hall_capture_hierarchy(rt, 1, parts);
    if (!partial) return 1;
    MHF_CHECK(hall_compare_progression(start, reference, start, HallPoseFrame{7, 51, *partial})
              == HallFrameCheck::progression_mismatch);
    mem.store32(held + 0x870, std::bit_cast<std::uint32_t>(2.5f));
    MHF_CHECK(hall_capture_hierarchy(rt, 1, parts) == advanced);
    loader.boundary = false;
    mem.store8(record, 1); // staged only after reserving the vacant slot
    for (unsigned step = 0; step < 7; ++step)
        MHF_CHECK(async.tick(true) == HallAsyncResult::loading);
    MHF_CHECK(async.tick(true) == HallAsyncResult::waiting_boundary);
    MHF_CHECK(mem.load32(counter) == 0);
    MHF_CHECK(async.tick(true) == HallAsyncResult::waiting_boundary); // no verified pose or boundary
    MHF_CHECK(async.tick(false) == HallAsyncResult::retry);
    mem.store8(record, 0);
    MHF_CHECK(async.start(request, true));
    const auto previous_calls = calls;
    MHF_CHECK(loader.poll_load(request, 2) == HallAsyncOperations::Load::failed);
    mem.store8(record, 1);
    mem.store32(manager_address + 0x0c + 4 * 4, 0x08893000);
    MHF_CHECK(loader.poll_load(request, 2) == HallAsyncOperations::Load::failed);
    MHF_CHECK(calls == previous_calls);
    mem.store32(manager_address + 0x0c + 4 * 4, 0);
    mem.store32(jobs, 3);
    MHF_CHECK(async.tick(true) == HallAsyncResult::draining);
    MHF_CHECK(calls == previous_calls);
    return mhf::test::finish("test_hall_guest_calls");
}
