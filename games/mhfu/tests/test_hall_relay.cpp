// Two synthetic clients, independent PDP endpoints, no guest or public target.
#include "adhoc_link_aemu.hpp"
#include "adhoc_sockets.hpp"
#include "adhocctl.hpp"
#include "hall_channel.hpp"

#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <string>
#include <thread>

using namespace mhf::psp::adhoc;
using mhf::mhfu::HallChannel;
using namespace std::chrono_literals;

namespace {
template<class F> bool wait_until(F ready) {
    const auto deadline = std::chrono::steady_clock::now() + 8s;
    do {
        if (ready()) return true;
        std::this_thread::sleep_for(10ms);
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}
#define REQUIRE(expr) do { if (!(expr)) { std::fprintf(stderr, "failed line %d\n", __LINE__); return 1; } } while (false)
} // namespace

int main() {
    const char *target = std::getenv("MHF_HALL_LOOPBACK");
    if (!target) return 77;
    std::string host;
    std::uint16_t port = 0;
    REQUIRE(AemuLink::split_address(target, host, port));
    REQUIRE(host == "127.0.0.1" && port && port < 65535);
    AemuLink::Config a;
    a.host = host + ":" + std::to_string(port);
    a.product_code = "ULTEST002";
    a.nickname = "One";
    a.mac = Mac{2,1,2,3,4,1};
    auto b = a;
    b.nickname = "Two";
    b.mac[5] = 2;
    AemuLink first(a);
    Adhocctl sender(&first);
    REQUIRE(sender.init() == 0);
    REQUIRE(wait_until([&] { (void)sender.poll(); return sender.online(); }));
    AemuLink second(b);
    Adhocctl receiver(&second);
    REQUIRE(receiver.init() == 0);
    REQUIRE(wait_until([&] { (void)receiver.poll(); return receiver.online(); }));
    const GroupName room{'H','A','L','L','L','A','B','2'};
    REQUIRE(sender.connect(room) == 0);
    REQUIRE(wait_until([&] { (void)sender.poll(); return sender.state() == State::Connected; }));
    REQUIRE(receiver.connect(room) == 0);
    REQUIRE(wait_until([&] {
        (void)sender.poll();
        (void)receiver.poll();
        return sender.peers().size() == 1 && receiver.peers().size() == 1;
    }));
    REQUIRE(receiver.peers()[0].mac == a.mac);
    Sockets::Config config;
    config.host = host;
    config.relay_port = static_cast<std::uint16_t>(port + 1);
    config.mac = a.mac;
    Sockets tx(config);
    config.mac = b.mac;
    Sockets rx(config);
    const int outgoing = static_cast<int>(tx.pdp_create(3100));
    const int incoming = static_cast<int>(rx.pdp_create(3101));
    REQUIRE(outgoing > 0 && incoming > 0);
    std::this_thread::sleep_for(800ms);
    // An isolated test harness supplies consent and join identity out of band.
    HallChannel channel;
    HallChannel::Publisher publisher;
    std::array<HallChannel::Entry, 1> catalog{};
    catalog[0].handle = 42;
    for (std::uint8_t i=0; i<6; ++i) catalog[0].pieces[i*12+1] = i;
    REQUIRE(channel.open(1,7,9,1,1) && publisher.start(7,1,1));
    REQUIRE(publisher.publish(catalog[0]));
    const auto early = *publisher.latest();
    REQUIRE(publisher.publish(catalog[0]));
    auto transfer = [&](const HallChannel::Frame &frame, bool accepted) {
        if (!wait_until([&] {
            return tx.pdp_send(outgoing,b.mac,3101,frame.data(),static_cast<std::uint32_t>(frame.size())) == 0;
        })) return false;
        HallChannel::Frame received{};
        Mac source{};
        std::uint16_t from = 0;
        std::uint32_t length = 0;
        if (!wait_until([&] {
            length = static_cast<std::uint32_t>(received.size());
            return rx.pdp_recv(incoming,source,from,received.data(),length) == 0;
        })) return false;
        (void)receiver.poll();
        return source == a.mac && from == 3100 && length == received.size() && received == frame &&
               receiver.peers().size() == 1 && receiver.peers()[0].mac == source &&
               channel.receive(1,received,catalog) == accepted;
    };
    REQUIRE(transfer(*publisher.latest(),true));
    REQUIRE(transfer(early,false));
    REQUIRE(transfer(*publisher.latest(),false));
    REQUIRE(channel.current({1,7,2,42}));
    REQUIRE(channel.close(1,7));
    REQUIRE(transfer(early,false));
    std::puts("Isolated PDP snapshot, reordering, duplicate and closed session passed");
    return 0;
}
