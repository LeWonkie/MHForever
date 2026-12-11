#include "check.hpp"
#include "hall_guest_calls.hpp"
#include "mhfu_region_data.hpp"
#include <algorithm>
#include <array>

using namespace mhf::psp;
using namespace mhf::mhfu;
namespace region = mhf::psp::generated::mhfu_region_data;
namespace {
unsigned calls = 0;
std::array<std::uint32_t, 4> previous{};
void synthetic(Runtime&, Context& c) {
    ++calls;
    std::copy_n(c.gpr.begin() + 4, 4, previous.begin());
    c.gpr[2] = 17;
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
    return mhf::test::finish("test_hall_guest_calls");
}
