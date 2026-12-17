#include "check.hpp"
#include "hall_channel.hpp"

using namespace mhf::mhfu;

struct Observer final : HallReloadBackend {
    HallRefreshRequest applied{};
    HallReloadReadiness readiness(const HallRefreshRequest &) noexcept override {
        return {true,true,true,true,true,true};
    }
    bool acquire() noexcept override { return true; }
    bool stage(const HallRefreshRequest &) noexcept override { return true; }
    bool can_commit(const HallRefreshRequest &) noexcept override { return true; }
    Commit commit(const HallRefreshRequest &r) noexcept override {
        applied = r;
        return Commit::applied;
    }
    bool finish(bool applied_ok) noexcept override { return applied_ok; }
    void quarantine() noexcept override {}
};

int main() {
    HallChannel channel;
    std::array<HallChannel::Entry, 1> catalog{};
    catalog[0].handle = 77;
    for (std::uint8_t i = 0; i < 6; ++i) catalog[0].pieces[i*12+1] = i;
    std::array<std::uint8_t, 97> bytes{'M','H','F','X','E',2,0,0,1};
    bytes[16] = 1;
    std::copy(catalog[0].pieces.begin(), catalog[0].pieces.end(), bytes.begin()+24);
    auto packet = std::span(bytes).first(96);
    MHF_CHECK(!channel.open(1,1,3,1,0));
    MHF_CHECK(!channel.open(1,1,3,0,1));
    MHF_CHECK(channel.open(1,1,3,1,1));
    MHF_CHECK(channel.open(2,2,3,1,1));
    MHF_CHECK(channel.open(3,3,3,1,1));
    MHF_CHECK(!channel.open(4,4,3,1,1));
    for (unsigned n=0; n<96; ++n) MHF_CHECK(!channel.receive(1,packet.first(n),catalog));
    MHF_CHECK(!channel.receive(1,bytes,catalog));
    MHF_CHECK(!channel.receive(2,packet,catalog));
    MHF_CHECK(!channel.receive(99,packet,catalog));
    MHF_CHECK(!channel.receive(1,packet,{}));
    for (unsigned i=0; i<96; ++i) {
        if (i>=16 && i<24) continue;
        bytes[i] ^= 1;
        MHF_CHECK(!channel.receive(1,packet,catalog));
        bytes[i] ^= 1;
    }
    MHF_CHECK(channel.receive(1,packet,catalog));
    MHF_CHECK(!channel.receive(1,packet,catalog));
    bytes[16]=9;
    MHF_CHECK(channel.receive(1,packet,catalog));
    bytes[16]=2;
    MHF_CHECK(!channel.receive(1,packet,catalog));
    bytes[8]=2;
    MHF_CHECK(channel.receive(2,packet,catalog));
    MHF_CHECK(channel.current({1,1,9,77}));
    MHF_CHECK(channel.current({2,2,2,77}));
    MHF_CHECK(channel.close(1,1));
    MHF_CHECK(!channel.current({1,1,9,77}));
    MHF_CHECK(!channel.open(1,1,3,1,1));
    MHF_CHECK(channel.open(1,4,3,1,1));
    bytes[8]=1;
    MHF_CHECK(!channel.receive(1,packet,catalog));
    bytes[8]=4;
    for (unsigned n=1; n<=10000; ++n) {
        bytes[16]=static_cast<std::uint8_t>(n);
        bytes[17]=static_cast<std::uint8_t>(n>>8);
        MHF_CHECK(channel.receive(1,packet,catalog));
    }
    MHF_CHECK(channel.current({1,4,10000,77}));
    HallChannel receiver;
    HallChannel::Publisher sender;
    Observer observer;
    constexpr auto session = 0x1122334455667788ULL;
    MHF_CHECK(!sender.start(session,1,0));
    MHF_CHECK(!sender.publish(catalog[0]));
    MHF_CHECK(sender.start(session,1,1));
    MHF_CHECK(receiver.open(6,session,3,1,1));
    auto invalid = catalog[0];
    invalid.pieces[13] = invalid.pieces[1];
    MHF_CHECK(!sender.publish(invalid));
    MHF_CHECK(sender.publish(catalog[0]));
    const auto delayed = sender.latest();
    MHF_CHECK(sender.publish(catalog[0]));
    MHF_CHECK(receiver.receive(6,*sender.latest(),catalog));
    MHF_CHECK(!receiver.receive(6,*delayed,catalog));
    MHF_CHECK(receiver.dispatch(observer,false) == HallReloadResult::deferred);
    MHF_CHECK(receiver.dispatch(observer,true) == HallReloadResult::applied);
    const HallRefreshRequest expected{6,session,2,77};
    MHF_CHECK(observer.applied == expected);
    MHF_CHECK(receiver.dispatch(observer,true) == HallReloadResult::deferred);
    sender.stop();
    MHF_CHECK(!sender.latest() && !sender.start(session,1,1));
    return mhf::test::finish("hall_channel");
}
