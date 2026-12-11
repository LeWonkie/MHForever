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
class Loader final : public HallGuestAsyncLoader {
public:
    Loader(Runtime& rt, const Context& c) : HallGuestAsyncLoader(rt), context(c) {}
    const Context& context;
    bool owned = true, exact = true, live = true;
    bool dispatcher = true, queue_empty = true;
    bool owns_native(std::uint64_t) noexcept override { return owned; }
    bool current(const HallRefreshRequest&) noexcept override { return live; }
    HallReloadReadiness commit_evidence(const HallRefreshRequest&) noexcept override { return {}; }
    HallReloadBackend::Commit replace(const HallRefreshRequest&, std::uint64_t) noexcept override {
        return HallReloadBackend::Commit::uncertain;
    }
    Drain drain(std::uint64_t, bool) noexcept override { return Drain::clean; }
    void block_staging() noexcept override { owned = false; }
protected:
    ReservationCandidate reservation_candidate() noexcept override { return {4, dispatcher, queue_empty}; }
    StagedLoad staged_load(const HallRefreshRequest&, std::uint64_t) noexcept override { return {&context, 4, exact}; }
};
void synthetic(Runtime& rt, Context& c) {
    ++calls;
    std::copy_n(c.gpr.begin() + 4, 4, previous.begin());
    if (simulate_loader) {
        MHF_CHECK(c.gpr[4] == manager_address && c.gpr[5] == 4);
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
    HallGuestCalls bridge;
    const std::array entries{region::mh_hall_clear_body, region::mh_hall_clear_weapon,
        region::mh_hall_exchange_resources, region::mh_hall_bind_body, region::mh_hall_bind_weapon,
        region::mh_hall_load_slot, region::mh_hall_release_slot};
    const std::array<std::uint32_t, 4> args{1, 2, 3, 4};
    MHF_CHECK(!bridge.mapped(rt));
    MHF_CHECK(!bridge.invoke(rt, ctx, HallGuestStep::exchange, args, true, true));
    if (!entries[0]) {
        MHF_CHECK(std::none_of(entries.begin(), entries.end(), [](auto a) { return a.has_value(); }));
        MHF_CHECK(calls == 0);
        return mhf::test::finish("test_hall_guest_calls_unmapped");
    }
    std::array<FunctionEntry, entries.size()> functions{};
    for (std::size_t i = 0; i < entries.size(); ++i) {
        MHF_CHECK(entries[i].has_value());
        if (!entries[i]) return 1;
        functions[i] = {*entries[i], synthetic};
    }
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
    const auto saved_pose = hall_guest_pose(rt, 1);
    MHF_CHECK(saved_pose && saved_pose->integer_candidate());
    mem.store32(player + 0xd0, std::bit_cast<std::uint32_t>(2.5f));
    MHF_CHECK(!hall_guest_pose(rt, 1)->integer_candidate());
    mem.store32(player + 0xd0, std::bit_cast<std::uint32_t>(2.0f));
    mem.store32(player + 0xf0, 1);
    MHF_CHECK(!hall_guest_pose(rt, 1)->integer_candidate());
    mem.store32(player + 0xf0, 0);
    MHF_CHECK(hall_guest_pose(rt, 1) == saved_pose);
    mem.store32(player + 0x200, 123);
    MHF_CHECK(hall_guest_pose(rt, 1) != saved_pose);
    MHF_CHECK(!hall_guest_pose(rt, 0));
    const auto record = sys_address + 0x30 + 140 * 4;
    const auto counter = manager_address + 0x24 + 4 * 4;
    simulate_loader = true;
    Loader loader(rt, ctx);
    HallStagingLease lease;
    HallAsyncReload async(loader, lease);
    const HallRefreshRequest request{1,2,3,4};
    loader.queue_empty = false;
    MHF_CHECK(!async.start(request, true));
    loader.queue_empty = true;
    loader.dispatcher = false;
    MHF_CHECK(!async.start(request, true));
    loader.dispatcher = true;
    MHF_CHECK(async.start(request, true));
    mem.store8(record, 1); // staged only after reserving the vacant slot
    for (unsigned step = 0; step < 7; ++step)
        MHF_CHECK(async.tick(true) == HallAsyncResult::loading);
    MHF_CHECK(async.tick(true) == HallAsyncResult::waiting_boundary);
    MHF_CHECK(mem.load32(counter) == 0);
    MHF_CHECK(async.tick(true) == HallAsyncResult::waiting_boundary); // no verified pose or boundary
    MHF_CHECK(async.tick(false) == HallAsyncResult::retry);
    const auto previous_calls = calls;
    mem.store8(record, 0);
    MHF_CHECK(loader.poll_load(request, 2) == HallAsyncOperations::Load::failed);
    mem.store8(record, 1);
    mem.store32(manager_address + 0x0c + 4 * 4, 0x08893000);
    MHF_CHECK(loader.poll_load(request, 2) == HallAsyncOperations::Load::failed);
    MHF_CHECK(calls == previous_calls);
    return mhf::test::finish("test_hall_guest_calls");
}
