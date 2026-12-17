#include "presence.hpp"

#include <cstdio>
#include <cstdlib>
#include <utility>

namespace {
using namespace hall_lab;
using namespace mhf::psp::adhoc;
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); std::abort(); } } while (false)

struct Server final : AdhocLink {
    std::vector<LinkEvent> queue;
    void request_connect(const GroupName &) override {}
    void request_disconnect() override {}
    void request_scan() override {}
    bool online() const override { return true; }
    std::vector<LinkEvent> take_events() override { return std::exchange(queue, {}); }
    void emit(LinkEvent::Kind kind, Member m) {
        queue.push_back({kind, {}, m.mac, m.link_id, {}});
    }
};

Member member(Word i) { return {{2, 0, 0, 0, 0, static_cast<std::uint8_t>(i)}, 100 + i, i}; }
Sample sample(Word i, Word seq) { return {17, i, seq, {{1000000 + i, 1000000, 999900}, 9000, seq, i}}; }

void simulate(Word count) {
    std::vector<Member> team{member(count), member(1), member(2), member(3)};
    for (Word observer = 1; observer <= count; ++observer) {
        Server link;
        Adhocctl ctl(&link);
        CHECK(ctl.init() == 0);
        CHECK(ctl.connect({'H','A','L','L','T','E','S','T'}) == 0);
        Scene scene(17, count);
        Member self = member(observer);
        for (Word i = 1; i <= count; ++i) {
            if (i != observer) link.emit(LinkEvent::Kind::Connect, member(i));
            CHECK(!scene.admit(member(i), false));
            CHECK(scene.admit(member(i), true));
        }
        link.emit(LinkEvent::Kind::LeaderMac, member(1));
        CHECK(ctl.poll().size() == 1);
        CHECK(ctl.peers().size() == count - 1);
        scene.reconcile(self, ctl.peers(), ctl.state() == State::Connected);
        CHECK(scene.actors().size() == count);
        CHECK(!scene.admit(member(count + 1), true));
        CHECK(!scene.can_depart(team));
        for (Word i = count; i > 0; --i) {
            auto m = member(i);
            auto packet = encode(sample(i, 3));
            CHECK(!scene.receive(m.mac, 0, packet));
            CHECK(!scene.receive(member(i + 1).mac, m.link_id, packet));
            CHECK(scene.receive(m.mac, m.link_id, encode(sample(i, 1))));
            CHECK(scene.receive(m.mac, m.link_id, packet));
            CHECK(!scene.receive(m.mac, m.link_id, packet));
            CHECK(!scene.receive(m.mac, m.link_id, encode(sample(i, 2))));
            CHECK(scene.actors()[i - 1].last == sample(i, 3));
        }
        CHECK(scene.can_depart(team));
        scene.expire(49, 50);
        CHECK(scene.can_depart(team));
        scene.expire(50, 50);
        CHECK(!scene.can_depart(team));
        for (auto m : team) {
            CHECK(!scene.receive(m.mac, m.link_id, encode(sample(m.incarnation, 3)), 51));
            CHECK(scene.receive(m.mac, m.link_id, encode(sample(m.incarnation, 5)), 52));
        }
        CHECK(scene.can_depart(team));
        team.push_back(member(4));
        CHECK(!scene.can_depart(team));
        team.pop_back();
        auto duplicate = team;
        duplicate[2] = duplicate[0];
        CHECK(!scene.can_depart(duplicate));
        auto old = observer == count ? member(1) : member(count);
        link.emit(LinkEvent::Kind::Disconnect, old);
        (void)ctl.poll();
        scene.reconcile(self, ctl.peers(), true);
        CHECK(scene.actors().size() == count - 1 && !scene.can_depart(team));
        CHECK(!scene.admit(old, true));
        auto again = old;
        again.incarnation = count + 1;
        link.emit(LinkEvent::Kind::Connect, again);
        (void)ctl.poll();
        CHECK(scene.admit(again, true));
        scene.reconcile(self, ctl.peers(), true);
        CHECK(!scene.receive(old.mac, old.link_id, encode(sample(old.incarnation, 4))));
        CHECK(scene.receive(again.mac, again.link_id, encode(sample(again.incarnation, 1))));
        CHECK(!scene.can_depart(team));
        link.emit(LinkEvent::Kind::Error, old);
        (void)ctl.poll();
        scene.reconcile(self, ctl.peers(), ctl.state() == State::Connected);
        CHECK(scene.actors().empty());
    }
    std::printf("%u observers, %u participants OK\n", count, count);
}
} // namespace

int main() {
    auto s = sample(5, 0x12345678);
    s.pose.animation = 42;
    auto p = encode(s);
    CHECK(p[12] == 0x78 && p[15] == 0x12 && decode(p) == s);
    for (std::size_t n = 0; n < p.size(); ++n) CHECK(!decode(std::span(p).first(n)));
    std::vector<std::uint8_t> large(p.begin(), p.end());
    large.push_back(0);
    CHECK(!decode(large));
    for (int i = 0; i < 4; ++i) {
        auto bad = p;
        bad[i] ^= 1;
        CHECK(!decode(bad));
    }
    Scene scene(18, 5);
    CHECK(scene.admit(member(5), true));
    CHECK(!scene.receive(member(5).mac, member(5).link_id, p));
    s.pose.yaw = 36000;
    CHECK(!decode(encode(s)));
    s.pose.yaw = 0;
    s.pose.position[2] = 2000001;
    CHECK(!decode(encode(s)));
    CHECK(!decode(encode(sample(1, 0))));
    for (Word n : {4u, 5u, 8u, 12u, 16u, 20u}) simulate(n);
}
