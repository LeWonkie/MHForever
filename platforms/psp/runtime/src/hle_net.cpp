// sceNet, sceWlan, sceNetApctl, sceNetInet (stubs: the game never reaches the internet), sceNetAdhoc (init, term),
// sceNetAdhocctl and sceNetAdhocDiscover: the PSP's ad hoc networking on top of an ad hoc server (docs/08-multiplayer.md
// section 1.2). The socket calls (PDP and PTP) are in hle_net_sockets.cpp.

#include "hle_net.hpp"
#include "adhoc_hub_seats.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <random>
#include <unordered_map>

namespace mhf::psp::hle {

namespace {

namespace ad = mhf::psp::adhoc;

constexpr std::uint32_t kErrorAlreadyInitialized = 0x80410713u;
constexpr std::uint32_t kErrorInvalidArg = 0x80410B04u;
constexpr std::uint32_t kErrorAdhocctlNotInitialized = 0x80410B08u;

// Sizes of the structures the game reads back (packed, as on the PSP).
constexpr std::uint32_t kPeerInfoSize = 152; // next, nickname[128], mac[6], padding[2], flags, last_recv (u64)
constexpr std::uint32_t kScanInfoSize = 28;  // next, channel, group name[8], bssid (mac[6] + padding[2]), mode

constexpr std::uint32_t kDiscoverResultOffset = 16; // SceNetAdhocDiscoverParam {mode, groupName[8], timeoutSec, result}
constexpr std::int32_t kDiscoverCanceled = 1;

std::unordered_map<const Runtime *, std::unique_ptr<NetState>> g_net;

// The MAC address of this console on the virtual network: the one the launcher gave, or one made from the nickname (a
// locally administered address, the same every time).
ad::Mac make_mac(const RuntimeOptions &o) {
    ad::Mac mac{};
    std::memcpy(mac.data(), o.adhoc_mac.data(), mac.size());
    if (std::any_of(mac.begin(), mac.end(), [](std::uint8_t b) { return b != 0; })) return mac;
    std::uint64_t h = 0xCBF29CE484222325ull;
    for (const char c : o.adhoc_nickname + o.adhoc_product_code) {
        h ^= static_cast<std::uint8_t>(c);
        h *= 0x100000001B3ull;
    }
    mac[0] = 0x02;
    for (std::size_t i = 1; i < mac.size(); ++i) mac[i] = static_cast<std::uint8_t>(h >> (8u * (i - 1u)));
    return mac;
}

NetState &net(Runtime &rt) {
    auto &slot = g_net[&rt];
    if (!slot) {
        slot = std::make_unique<NetState>();
        slot->rt = &rt;
        slot->mac = make_mac(rt.options());
        slot->room = ad::normalize_room_code(rt.options().adhoc_room);
        slot->server = rt.options().adhoc_server;
        slot->adhocctl = std::make_unique<ad::Adhocctl>(nullptr);
    }
    return *slot;
}

std::unique_ptr<ad::AemuLink> make_link(const NetState &s, const std::string &server) {
    if (server.empty()) return nullptr;
    const RuntimeOptions &o = s.rt->options();
    ad::AemuLink::Config config;
    config.host = server;
    config.product_code = o.adhoc_product_code;
    config.nickname = o.adhoc_nickname;
    config.mac = s.mac;
    return std::make_unique<ad::AemuLink>(std::move(config));
}

// The sockets go through the relay of the server (the next port up, as with PPSSPP's servers); null without one.
std::unique_ptr<ad::Sockets> make_sockets(const NetState &s) {
    std::string host;
    std::uint16_t port = 0;
    if (!ad::AemuLink::split_address(s.server, host, port)) return nullptr;
    ad::Sockets::Config config;
    config.host = host;
    config.relay_port = static_cast<std::uint16_t>(port + 1);
    config.mac = s.mac;
    return std::make_unique<ad::Sockets>(std::move(config));
}

// Moves to the server Runtime::set_adhoc_server chose once that cannot cut anything off: in no hall, joining or
// scanning none, no socket open (the village; a hall or a quest has to be left first).
void apply_server(NetState &s) {
    if (!s.server_pending) return;
    if (!s.poller_added) { // nothing contacted yet: start_link uses it
        s.server = s.next_server;
        s.server_pending = false;
        return;
    }
    if (!s.adhocctl->idle() || (s.sockets && !s.sockets->empty())) return;
    std::unique_ptr<ad::AemuLink> link = make_link(s, s.next_server);
    if (!s.adhocctl->set_link(link.get())) return;
    s.link = std::move(link); // the old one logs out
    s.server = s.next_server;
    s.server_pending = false;
    if (s.adhoc_inited) s.sockets = make_sockets(s);
    NET_TRACE("server changed: %s", s.server.c_str());
}

// Starts talking to the ad hoc server the first time the game uses the ad hoc libraries: nothing is contacted before.
void start_link(NetState &s) {
    if (s.poller_added) return;
    apply_server(s);
    s.poller_added = true;
    const RuntimeOptions &o = s.rt->options();
    s.link = make_link(s, s.server);
    const bool was_initialized = s.adhocctl->initialized();
    s.adhocctl = std::make_unique<ad::Adhocctl>(s.link.get());
    if (was_initialized) (void)s.adhocctl->init();
    s.adhocctl->set_room(s.room);
    for (const std::string &text : o.adhoc_hall_prefixes) {
        ad::HallPrefix prefix{};
        std::copy_n(text.begin(), std::min(text.size(), prefix.size()), prefix.begin());
        s.adhocctl->add_hall_prefix(prefix);
    }
    if (!o.adhoc_room.empty()) {
        NET_TRACE("room mode: %s", s.room.empty() ? "public (invalid code)" : "private");
    }
    NetState *state = &s;
    s.rt->kernel().pollers.push_back([state] {
        apply_server(*state);
        state->deliver();
    });
}

void write_mac(Runtime &rt, std::uint32_t address, const ad::Mac &mac) {
    for (std::uint32_t i = 0; i < mac.size(); ++i) rt.memory().store8(address + i, mac[i]);
}

// ---------------------------------------------------------------- sceNet

void NetInit(Runtime &, Context &ctx) { ret(ctx, 0); }
void NetTerm(Runtime &, Context &ctx) { ret(ctx, 0); }
void NetFreeThreadinfo(Runtime &, Context &ctx) { ret(ctx, 0); }
void NetGetLocalEtherAddr(Runtime &rt, Context &ctx) {
    if (arg(ctx, 0) != 0) write_mac(rt, arg(ctx, 0), net(rt).mac);
    ret(ctx, 0);
}

// ---------------------------------------------------------------- sceWlanDrv

void WlanGetEtherAddr(Runtime &rt, Context &ctx) {
    if (arg(ctx, 0) != 0) write_mac(rt, arg(ctx, 0), net(rt).mac);
    ret(ctx, 0);
}
void WlanGetSwitchState(Runtime &, Context &ctx) { ret(ctx, 1); } // the wireless switch is on

// ---------------------------------------------------------------- sceNetApctl, sceNetInet: no internet

void ApctlOk(Runtime &, Context &ctx) { ret(ctx, 0); }
void ApctlGetInfo(Runtime &, Context &ctx) { ret(ctx, 0x80410B03u); } // as with the wireless switch off: nothing to report
void InetFail(Runtime &, Context &ctx) { ret(ctx, 0xFFFFFFFFu); }

// ---------------------------------------------------------------- sceNetAdhoc (sockets are in hle_net_sockets.cpp)

void AdhocInit(Runtime &rt, Context &ctx) {
    NetState &s = net(rt);
    NET_TRACE("sceNetAdhocInit");
    if (s.adhoc_inited) return ret(ctx, kErrorAlreadyInitialized);
    s.adhoc_inited = true;
    start_link(s);
    s.sockets = make_sockets(s);
    ret(ctx, 0);
}
void AdhocTerm(Runtime &rt, Context &ctx) {
    NET_TRACE("sceNetAdhocTerm");
    NetState &s = net(rt);
    s.adhoc_inited = false;
    s.sockets.reset(); // every socket closes
    ret(ctx, 0);
}

// ---------------------------------------------------------------- sceNetAdhocctl

void AdhocctlInit(Runtime &rt, Context &ctx) {
    NetState &s = net(rt);
    NET_TRACE("sceNetAdhocctlInit");
    start_link(s);
    ret(ctx, s.adhocctl->init());
}
void AdhocctlTerm(Runtime &rt, Context &ctx) {
    NET_TRACE("sceNetAdhocctlTerm");
    ret(ctx, net(rt).adhocctl->term());
}

void AdhocctlAddHandler(Runtime &rt, Context &ctx) {
    NET_TRACE("sceNetAdhocctlAddHandler(%08X, %08X)", arg(ctx, 0), arg(ctx, 1));
    ret(ctx, static_cast<std::uint32_t>(net(rt).adhocctl->add_handler(arg(ctx, 0), arg(ctx, 1))));
}
void AdhocctlDelHandler(Runtime &rt, Context &ctx) { ret(ctx, net(rt).adhocctl->del_handler(sarg(ctx, 0))); }
void AdhocctlDisconnect(Runtime &rt, Context &ctx) {
    NET_TRACE("sceNetAdhocctlDisconnect");
    ret(ctx, net(rt).adhocctl->disconnect());
}
} // namespace

bool NetState::hub_on() const {
    return visible_peers != 0 && adhocctl != nullptr && adhocctl->joined_room() == hub_room;
}

bool NetState::peer_visible(const adhoc::Mac &mac) const {
    if (!hub_on()) return true;
    const auto &peers = adhocctl->peers();
    if (std::none_of(peers.begin(), peers.end(), [&](const adhoc::Peer &p) { return p.mac == mac; })) {
        return true; // not (yet) a member: left to the game, as before
    }
    return std::find(hub_shown.begin(), hub_shown.end(), mac) != hub_shown.end();
}

namespace {
constexpr std::uint8_t kHubSeniority = 'S';
constexpr std::uint64_t kHubSayEvery = 500'000, kHubSettleAfter = 2'000'000, kHubSettleAtLatest = 6'000'000;

std::string hub_mac_text(const adhoc::Mac &m) {
    char b[18];
    std::snprintf(b, sizeof b, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    return b;
}
} // namespace

bool NetState::hub_take(const adhoc::Mac &source, const std::uint8_t *data, std::uint32_t length, std::uint64_t now_us) {
    if (length < 13 || !std::equal(Runtime::kAdhocMessageMagic.begin(), Runtime::kAdhocMessageMagic.end(), data) ||
        data[4] != kHubSeniority) {
        return false;
    }
    std::uint32_t seniority_ms = 0;
    std::memcpy(&seniority_ms, data + 8, 4);
    const std::uint64_t said = static_cast<std::uint64_t>(seniority_ms) * 1000u;
    auto [it, fresh] = hub_peers.try_emplace(source);
    if (fresh) it->second.joined_us = now_us > said ? now_us - said : 0; // the first word counts: it stays put
    it->second.settled = data[12] != 0;
    if (length >= 20) { // the quest state (a03a005's messages stop at 13)
        it->second.quest_flags = data[13];
        std::copy(data + 14, data + 20, it->second.target.begin());
        it->second.has_target = std::any_of(it->second.target.begin(), it->second.target.end(), [](std::uint8_t b) { return b != 0; });
    }
    it->second.seats.clear();
    it->second.peek.clear();
    if (length >= 41) { // the hosts its open board lists
        const std::size_t n = std::min<std::size_t>(data[40], adhoc::hub::kMaxSeats);
        for (std::size_t i = 0; i < n && length >= 41 + 6 * (i + 1); ++i) {
            adhoc::Mac m{};
            std::copy(data + 41 + 6 * i, data + 47 + 6 * i, m.begin());
            it->second.peek.push_back(m);
        }
    }
    if (length >= 22) { // a host's seats
        const std::size_t n = std::min<std::size_t>(data[21], adhoc::hub::kMaxSeats);
        for (std::size_t i = 0; i < n && length >= 22 + 6 * (i + 1); ++i) {
            adhoc::Mac m{};
            std::copy(data + 22 + 6 * i, data + 28 + 6 * i, m.begin());
            it->second.seats.push_back(m);
        }
    }
    return true;
}

void NetState::prune_unsure(std::uint64_t now_us) {
    constexpr std::uint64_t kUnsureFor = 4'000'000;
    if (adhocctl == nullptr) return;
    std::vector<adhoc::Mac> gone;
    for (const adhoc::Peer &p : adhocctl->peers()) {
        if (!p.unsure) continue;
        const auto [it, fresh] = unsure_since.try_emplace(p.mac, now_us);
        if (!fresh && now_us - it->second >= kUnsureFor) gone.push_back(p.mac);
    }
    for (auto it = unsure_since.begin(); it != unsure_since.end();) {
        const auto &peers = adhocctl->peers();
        const bool still = std::any_of(peers.begin(), peers.end(), [&](const adhoc::Peer &p) { return p.mac == it->first && p.unsure; });
        it = still ? std::next(it) : unsure_since.erase(it);
    }
    for (const adhoc::Mac &m : gone) {
        adhocctl->drop_peer(m);
        unsure_since.erase(m);
        std::fprintf(stderr, "[adhoc] %s left (it said nothing since the server said a player of its address left)\n",
                     hub_mac_text(m).c_str());
    }
}

void NetState::hub_update(std::uint64_t now_us) {
    if (visible_peers == 0 || adhocctl == nullptr) return;
    if (adhocctl->state() != adhoc::State::Connected || !hub_on()) {
        hub_peers.clear();
        hub_shown.clear();
        hub_joined_us = hub_last_said_us = 0;
        hub_settled = false;
        hub_seats.clear();
        return;
    }
    if (hub_joined_us == 0) {
        hub_joined_us = now_us;
        hub_settled = false;
    }
    const auto &peers = adhocctl->peers();
    const auto member = [&](const adhoc::Mac &m) {
        return std::any_of(peers.begin(), peers.end(), [&](const adhoc::Peer &p) { return p.mac == m; });
    };
    for (auto it = hub_peers.begin(); it != hub_peers.end();) it = member(it->first) ? std::next(it) : hub_peers.erase(it);
    if (!hub_settled) {
        const bool heard_all =
            std::all_of(peers.begin(), peers.end(), [&](const adhoc::Peer &p) { return hub_peers.contains(p.mac); });
        const std::uint64_t in_group = now_us - hub_joined_us;
        hub_settled = (heard_all && in_group >= kHubSettleAfter) || in_group >= kHubSettleAtLatest;
    }
    if (now_us - hub_last_said_us >= kHubSayEvery) {
        hub_last_said_us = now_us;
        std::vector<std::uint8_t> m(41 + 6 * adhoc::hub::kMaxSeats, 0);
        std::copy(Runtime::kAdhocMessageMagic.begin(), Runtime::kAdhocMessageMagic.end(), m.begin());
        m[4] = kHubSeniority;
        m[5] = 1;
        const auto seniority_ms = static_cast<std::uint32_t>((now_us - hub_joined_us) / 1000u);
        std::memcpy(m.data() + 8, &seniority_ms, 4);
        m[12] = hub_settled ? 1 : 0;
        m[13] = hub_quest_flags;
        if (hub_has_target) std::copy(hub_target.begin(), hub_target.end(), m.begin() + 14);
        m[21] = static_cast<std::uint8_t>(hub_seats.size());
        for (std::size_t i = 0; i < hub_seats.size(); ++i) std::copy(hub_seats[i].begin(), hub_seats[i].end(), m.begin() + 22 + 6 * i);
        const std::size_t peeks = std::min(hub_peek.size(), adhoc::hub::kMaxSeats);
        m[40] = static_cast<std::uint8_t>(peeks);
        for (std::size_t i = 0; i < peeks; ++i) std::copy(hub_peek[i].begin(), hub_peek[i].end(), m.begin() + 41 + 6 * i);
        if (host_outbox.size() >= 64) host_outbox.erase(host_outbox.begin());
        host_outbox.push_back({std::move(m), std::nullopt});
    }
    // The ranking: this player and the settled players it heard, oldest first.
    std::vector<std::pair<std::uint64_t, adhoc::Mac>> ranked;
    std::vector<adhoc::Mac> shown;
    if (hub_settled) {
        ranked.emplace_back(hub_joined_us, mac);
        for (const auto &[m, p] : hub_peers) {
            if (p.settled) ranked.emplace_back(p.joined_us, m);
        }
        std::sort(ranked.begin(), ranked.end());
        // Parties, owned by their host (adhoc_hub_seats.hpp): the game sees only the players of this player's party.
        const bool hosting = (hub_quest_flags & Runtime::kAdhocHubHosting) != 0;
        if (hosting) {
            std::vector<adhoc::Mac> askers; // oldest first
            for (const auto &entry : ranked) {
                const auto it = hub_peers.find(entry.second);
                if (it == hub_peers.end() || !it->second.has_target || it->second.target != mac) continue;
                const std::uint8_t f = it->second.quest_flags;
                if ((f & Runtime::kAdhocHubHosting) == 0 && (f & Runtime::kAdhocHubInParty) != 0) {
                    askers.push_back(entry.second);
                }
            }
            hub_seats = adhoc::hub::seat(hub_seats, askers, std::min(visible_peers, adhoc::hub::kMaxSeats));
        } else {
            hub_seats.clear();
        }
        const auto host = hub_has_target ? hub_peers.find(hub_target) : hub_peers.end();
        const bool host_ok = host != hub_peers.end() && host->second.settled &&
                             (host->second.quest_flags & Runtime::kAdhocHubHosting) != 0;
        shown = adhoc::hub::shown(mac, hosting, hub_seats, hub_has_target ? &hub_target : nullptr,
                                  host_ok ? &host->second.seats : nullptr);
        // An open board: this player's game sees the hosts it lists, and a host sees the players whose open board lists
        // it (oldest first, while it has room after its party), so that it can answer when they pick its quest.
        for (const adhoc::Mac &m : hub_peek) {
            if (shown.size() >= visible_peers) break;
            if (member(m) && std::find(shown.begin(), shown.end(), m) == shown.end()) shown.push_back(m);
        }
        if (hosting) {
            for (const auto &entry : ranked) {
                if (shown.size() >= visible_peers) break;
                const auto it = hub_peers.find(entry.second);
                if (it == hub_peers.end() || std::find(it->second.peek.begin(), it->second.peek.end(), mac) == it->second.peek.end()) continue;
                if (std::find(shown.begin(), shown.end(), entry.second) == shown.end()) shown.push_back(entry.second);
            }
        }
    } else {
        hub_seats.clear();
    }
    hub_shown = shown;
    std::string line = "me " + hub_mac_text(mac) + (hub_settled ? "" : " (settling)") + ", server list (" +
                       std::to_string(peers.size()) + "):";
    for (const adhoc::Peer &p : peers) line += " " + hub_mac_text(p.mac).substr(12);
    line += "; oldest first:";
    for (const auto &entry : ranked) line += " " + hub_mac_text(entry.second).substr(12);
    line += "; shown to the game:";
    for (const adhoc::Mac &m : shown) line += " " + hub_mac_text(m).substr(12);
    if (line != hub_last_log) {
        hub_last_log = line;
        std::fprintf(stderr, "[hub-net] %s\n", line.c_str());
    }
}

std::size_t NetState::game_peer_count() const {
    const auto &peers = adhocctl->peers();
    return static_cast<std::size_t>(std::count_if(peers.begin(), peers.end(), [&](const adhoc::Peer &p) { return peer_visible(p.mac); }));
}

namespace {
void AdhocctlScan(Runtime &rt, Context &ctx) {
    NET_TRACE("sceNetAdhocctlScan");
    ret(ctx, net(rt).adhocctl->scan());
}

// GetScanInfo(&size, buffer): without a buffer the size needed is reported; with one, as many entries as fit are filled
// in, chained through their `next` pointers, and the size is what was written. Inside a group there is nothing to scan.
void AdhocctlGetScanInfo(Runtime &rt, Context &ctx) {
    ad::Adhocctl &c = *net(rt).adhocctl;
    if (!c.initialized()) return ret(ctx, kErrorAdhocctlNotInitialized);
    const std::uint32_t size_address = arg(ctx, 0), buffer = arg(ctx, 1);
    NET_TRACE("sceNetAdhocctlGetScanInfo(%08X, %08X): %zu group(s)", size_address, buffer, c.groups().size());
    if (size_address == 0) return ret(ctx, kErrorInvalidArg);
    auto &m = rt.memory();
    const auto &groups = c.groups();
    const std::uint32_t available = c.state() == ad::State::Connected ? 0u : static_cast<std::uint32_t>(groups.size());
    if (buffer == 0) {
        m.store32(size_address, available * kScanInfoSize);
        return ret(ctx, 0);
    }
    const std::uint32_t capacity = m.load32(size_address) / kScanInfoSize;
    const std::uint32_t count = std::min(capacity, available);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t entry = buffer + i * kScanInfoSize;
        for (std::uint32_t b = 0; b < kScanInfoSize; ++b) m.store8(entry + b, 0);
        m.store32(entry, i + 1 < count ? entry + kScanInfoSize : 0u); // next
        m.store32(entry + 4, 1);                                       // channel
        for (std::uint32_t b = 0; b < 8; ++b) m.store8(entry + 8 + b, static_cast<std::uint8_t>(groups[i].name[b]));
        write_mac(rt, entry + 16, groups[i].leader); // bssid
    }
    m.store32(size_address, count * kScanInfoSize);
    if (net_tracing() && count > 0) {
        std::string names;
        for (std::uint32_t i = 0; i < count; ++i) names += (i == 0 ? "" : " ") + ad::printable(groups[i].name);
        NET_TRACE("  groups: %s", names.c_str());
    }
    ret(ctx, 0);
}

// GetPeerList(&size, buffer): the other members of the group, the same way.
void AdhocctlGetPeerList(Runtime &rt, Context &ctx) {
    ad::Adhocctl &c = *net(rt).adhocctl;
    if (!c.initialized()) return ret(ctx, kErrorAdhocctlNotInitialized);
    const std::uint32_t size_address = arg(ctx, 0), buffer = arg(ctx, 1);
    NET_TRACE("sceNetAdhocctlGetPeerList(%08X, %08X): %zu peer(s)", size_address, buffer, c.peers().size());
    net(rt).prune_unsure(rt.now_us());
    net(rt).hub_update(rt.now_us());
    if (size_address == 0) return ret(ctx, kErrorInvalidArg);
    auto &m = rt.memory();
    std::vector<ad::Peer> peers;
    for (const ad::Peer &p : c.peers()) {
        if (net(rt).peer_visible(p.mac)) peers.push_back(p);
    }
    const std::uint32_t available = static_cast<std::uint32_t>(peers.size());
    if (buffer == 0) {
        m.store32(size_address, available * kPeerInfoSize);
        return ret(ctx, 0);
    }
    const std::uint32_t capacity = m.load32(size_address) / kPeerInfoSize;
    const std::uint32_t count = std::min(capacity, available);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t entry = buffer + i * kPeerInfoSize;
        for (std::uint32_t b = 0; b < kPeerInfoSize; ++b) m.store8(entry + b, 0);
        m.store32(entry, i + 1 < count ? entry + kPeerInfoSize : 0u); // next
        const std::string &name = peers[i].nickname;
        for (std::uint32_t b = 0; b < 127 && b < name.size(); ++b) m.store8(entry + 4 + b, static_cast<std::uint8_t>(name[b]));
        write_mac(rt, entry + 132, peers[i].mac);
        m.store32(entry + 140, 0x0400u); // flags, as PPSSPP reports them
        // When the peer was last heard from, on the clock the game reads with sceKernelGetSystemTimeWide: games judge a peer's
        // connection by it. PPSSPP reports "10 ms ago" for every peer of the group (one that never says anything would
        // be flagged as lost), and so do we while the server keeps the group together.
        const std::uint64_t now = rt.now_us();
        const std::uint64_t heard = now > 10'000u ? now - 10'000u : 0u;
        m.store32(entry + 144, static_cast<std::uint32_t>(heard));
        m.store32(entry + 148, static_cast<std::uint32_t>(heard >> 32u));
    }
    m.store32(size_address, count * kPeerInfoSize);
    ret(ctx, 0);
}

// ---------------------------------------------------------------- sceNetAdhocDiscover
// A stub that finds nobody, with the states a game checks (PPSSPP does the same).

void DiscoverInitStart(Runtime &rt, Context &ctx) {
    NetState &s = net(rt);
    NET_TRACE("sceNetAdhocDiscoverInitStart(%08X)", arg(ctx, 0));
    if (arg(ctx, 0) == 0) return ret(ctx, kErrorInvalidArg);
    s.discover_params = arg(ctx, 0);
    s.discover_stopping = false;
    s.discover_status = kDiscoverInProgress;
    ret(ctx, 0);
}
void DiscoverUpdate(Runtime &rt, Context &ctx) {
    NetState &s = net(rt);
    if (s.discover_status == kDiscoverInProgress && s.discover_stopping) {
        s.discover_status = kDiscoverCompleted;
        if (s.discover_params != 0) rt.memory().store32(s.discover_params + kDiscoverResultOffset, static_cast<std::uint32_t>(kDiscoverCanceled));
    }
    ret(ctx, 0);
}
void DiscoverGetStatus(Runtime &rt, Context &ctx) { ret(ctx, static_cast<std::uint32_t>(net(rt).discover_status)); }
void DiscoverTerm(Runtime &rt, Context &ctx) {
    NetState &s = net(rt);
    s.discover_status = kDiscoverNone;
    s.discover_stopping = false;
    ret(ctx, 0);
}
void DiscoverRequestSuspend(Runtime &rt, Context &ctx) {
    net(rt).discover_stopping = true;
    ret(ctx, 0);
}

const HleFunction kFunctions[] = {
    {"sceNet", 0x39AF39A6u, "sceNetInit", &NetInit},
    {"sceNet", 0x281928A9u, "sceNetTerm", &NetTerm},
    {"sceNet", 0x50647530u, "sceNetFreeThreadinfo", &NetFreeThreadinfo},
    {"sceNet", 0x0BF0A3AEu, "sceNetGetLocalEtherAddr", &NetGetLocalEtherAddr},
    {"sceWlanDrv", 0x0C622081u, "sceWlanGetEtherAddr", &WlanGetEtherAddr},
    {"sceWlanDrv", 0xD7763699u, "sceWlanGetSwitchState", &WlanGetSwitchState},
    {"sceNetApctl", 0xE2F91F9Bu, "sceNetApctlInit", &ApctlOk},
    {"sceNetApctl", 0xB3EDD0ECu, "sceNetApctlTerm", &ApctlOk},
    {"sceNetApctl", 0x8ABADD51u, "sceNetApctlAddHandler", &ApctlOk},
    {"sceNetApctl", 0x5963991Bu, "sceNetApctlDelHandler", &ApctlOk},
    {"sceNetApctl", 0x24FE91A1u, "sceNetApctlDisconnect", &ApctlOk},
    {"sceNetApctl", 0x2BEFDF23u, "sceNetApctlGetInfo", &ApctlGetInfo},
    {"sceNetInet", 0x17943399u, "sceNetInetInit", &ApctlOk},
    {"sceNetInet", 0xA9ED66B9u, "sceNetInetTerm", &ApctlOk},
    {"sceNetInet", 0x8B7B220Fu, "sceNetInetSocket", &InetFail},
    {"sceNetInet", 0x1A33F9AEu, "sceNetInetBind", &InetFail},
    {"sceNetInet", 0x2FE71FE7u, "sceNetInetSetsockopt", &InetFail},
    {"sceNetInet", 0x410B34AAu, "sceNetInetConnect", &InetFail},
    {"sceNetInet", 0x7AA671BCu, "sceNetInetSend", &InetFail},
    {"sceNetInet", 0xCDA85C99u, "sceNetInetRecv", &InetFail},
    {"sceNetInet", 0x805502DDu, "sceNetInetCloseWithRST", &InetFail},
    {"sceNetInet", 0x8D7284EAu, "sceNetInetClose", &InetFail},
    {"sceNetInet", 0xD10A1A7Au, "sceNetInetListen", &InetFail},
    {"sceNetInet", 0xDB094E1Bu, "sceNetInetAccept", &InetFail},
    {"sceNetInet", 0xE247B6D6u, "sceNetInetGetpeername", &InetFail},
    {"sceNetInet", 0xB75D5B0Au, "sceNetInetInetAddr", &InetFail},
    {"sceNetInet", 0xB3888AD4u, "sceNetInetGetTcpcbstat", &InetFail},
    {"sceNetInet", 0x8CA3A97Eu, "sceNetInetGetPspError", &InetFail},
    {"sceNetAdhoc", 0xE1D621D7u, "sceNetAdhocInit", &AdhocInit},
    {"sceNetAdhoc", 0xA62C6F57u, "sceNetAdhocTerm", &AdhocTerm},
    {"sceNetAdhocctl", 0xE26F226Eu, "sceNetAdhocctlInit", &AdhocctlInit},
    {"sceNetAdhocctl", 0x9D689E13u, "sceNetAdhocctlTerm", &AdhocctlTerm},
    {"sceNetAdhocctl", 0x20B317A0u, "sceNetAdhocctlAddHandler", &AdhocctlAddHandler},
    {"sceNetAdhocctl", 0x6402490Bu, "sceNetAdhocctlDelHandler", &AdhocctlDelHandler},
    {"sceNetAdhocctl", 0x34401D65u, "sceNetAdhocctlDisconnect", &AdhocctlDisconnect},
    {"sceNetAdhocctl", 0x08FFF7A0u, "sceNetAdhocctlScan", &AdhocctlScan},
    {"sceNetAdhocctl", 0x81AEE1BEu, "sceNetAdhocctlGetScanInfo", &AdhocctlGetScanInfo},
    {"sceNetAdhocctl", 0xE162CB14u, "sceNetAdhocctlGetPeerList", &AdhocctlGetPeerList},
    {"sceNetAdhocDiscover", 0x941B3877u, "sceNetAdhocDiscoverInitStart", &DiscoverInitStart},
    {"sceNetAdhocDiscover", 0x52DE1B97u, "sceNetAdhocDiscoverUpdate", &DiscoverUpdate},
    {"sceNetAdhocDiscover", 0x944DDBC6u, "sceNetAdhocDiscoverGetStatus", &DiscoverGetStatus},
    {"sceNetAdhocDiscover", 0xA2246614u, "sceNetAdhocDiscoverTerm", &DiscoverTerm},
    {"sceNetAdhocDiscover", 0xA423A21Bu, "sceNetAdhocDiscoverRequestSuspend", &DiscoverRequestSuspend},
};

} // namespace

std::span<const HleFunction> net_functions() { return kFunctions; }

NetState &net_state(Runtime &rt) { return net(rt); }
void net_apply_server(NetState &s) { apply_server(s); }

bool net_tracing() {
    static const bool on = [] {
        const char *v = std::getenv("MHF_TRACE_ADHOC");
        return v != nullptr && (v[0] == '1' || v[0] == '2');
    }();
    return on;
}

bool net_tracing_packets() {
    static const bool on = [] {
        const char *v = std::getenv("MHF_TRACE_ADHOC");
        return v != nullptr && v[0] == '2';
    }();
    return on;
}

void net_trace_packet(const char *direction, double seconds, int socket, const std::uint8_t *data, std::uint32_t length) {
    char text[3 * 64 + 1];
    std::size_t n = 0;
    for (std::uint32_t i = 0; i < length && i < 64; ++i) n += static_cast<std::size_t>(std::snprintf(text + n, sizeof(text) - n, "%02X ", data[i]));
    text[n] = 0;
    std::fprintf(stderr, "[packet] %.3f %s socket %d len %u: %s\n", seconds, direction, socket, length, text);
}

void net_release(Runtime &rt) { g_net.erase(&rt); }

void net_trace(const char *line) { NET_TRACE("%s", line); }

// What the network configuration dialog needs (hle_utility.cpp).
adhoc::Adhocctl &net_adhocctl(Runtime &rt) {
    NetState &s = net(rt);
    start_link(s);
    return *s.adhocctl;
}

} // namespace mhf::psp::hle

namespace mhf::psp {

void Runtime::set_adhoc_room(std::string_view code) {
    hle::NetState &s = hle::net_state(*this);
    s.room = adhoc::normalize_room_code(code);
    s.adhocctl->set_room(s.room);
    NET_TRACE("room changed: %s", s.room.empty() ? "public halls" : "private");
}

std::string Runtime::adhoc_room() { return hle::net_state(*this).room; }

void Runtime::set_adhoc_message_handler(AdhocMessageHandler handler) { hle::net_state(*this).host_handler = handler; }

void Runtime::set_adhoc_visible_peers(std::size_t count) { hle::net_state(*this).visible_peers = count; }

void Runtime::set_adhoc_hub_room(std::string_view code) { hle::net_state(*this).hub_room = adhoc::normalize_room_code(code); }

bool Runtime::adhoc_hub_on() { return hle::net_state(*this).hub_on(); }

void Runtime::set_adhoc_hub_quest(std::uint8_t flags, const std::array<std::uint8_t, 6> *target) {
    auto &s = hle::net_state(*this);
    s.hub_quest_flags = flags;
    s.hub_has_target = target != nullptr;
    if (target != nullptr) s.hub_target = *target;
}

void Runtime::set_adhoc_hub_peek(const std::vector<std::array<std::uint8_t, 6>> &hosts) {
    auto &s = hle::net_state(*this);
    s.hub_peek = hosts;
    if (hosts.empty()) s.game_inbox.clear(); // the board is closed: its answers are not for the next one
}

void Runtime::give_adhoc_datagram(const std::array<std::uint8_t, 6> &source, std::vector<std::uint8_t> datagram) {
    auto &inbox = hle::net_state(*this).game_inbox;
    adhoc::hub::push_latest(inbox, hle::NetState::Given{source, std::move(datagram), now_us()}, 32);
}

void Runtime::set_adhoc_send_observer(AdhocSendObserver observer) { hle::net_state(*this).send_observer = observer; }

bool Runtime::adhoc_peer_hidden(const std::array<std::uint8_t, 6> &mac) {
    const hle::NetState &s = hle::net_state(*this);
    const auto &peers = s.adhocctl->peers();
    const bool member = std::any_of(peers.begin(), peers.end(), [&](const adhoc::Peer &p) { return p.mac == mac; });
    return member && !s.peer_visible(mac);
}

void Runtime::pump_adhoc_messages() { hle::net_pump_host_messages(*this, hle::net_state(*this)); }

void Runtime::send_adhoc_message(std::vector<std::uint8_t> message) {
    auto &outbox = hle::net_state(*this).host_outbox;
    if (outbox.size() >= 64) outbox.erase(outbox.begin()); // nothing sends: keep the newest
    outbox.push_back({std::move(message), std::nullopt});
}

void Runtime::send_adhoc_message_to(const adhoc::Mac &destination, std::vector<std::uint8_t> message) {
    auto &outbox = hle::net_state(*this).host_outbox;
    if (outbox.size() >= 64) return;
    outbox.push_back({std::move(message), destination});
}

void Runtime::set_adhoc_server(std::string_view server) {
    hle::NetState &s = hle::net_state(*this);
    const std::string text(server);
    if (text == (s.server_pending ? s.next_server : s.server)) return;
    s.next_server = text;
    s.server_pending = text != s.server;
    NET_TRACE("server chosen: %s%s", text.c_str(), s.server_pending ? " (applies once the game is in no hall)" : "");
    hle::net_apply_server(s);
}

std::string Runtime::adhoc_server() {
    const hle::NetState &s = hle::net_state(*this);
    return s.server_pending ? s.next_server : s.server;
}

bool Runtime::adhoc_server_pending() { return hle::net_state(*this).server_pending; }

bool Runtime::adhoc_in_hall() { return hle::net_state(*this).adhocctl->state() == adhoc::State::Connected; }

Runtime::AdhocHall Runtime::adhoc_hall() {
    const adhoc::Adhocctl &c = *hle::net_state(*this).adhocctl;
    AdhocHall hall;
    if (c.state() != adhoc::State::Connected) return hall;
    hall.in = true;
    hall.room = c.joined_room();
    for (const adhoc::Peer &p : c.peers()) {
        std::string name; // printable, as the menu draws it
        for (const char ch : p.nickname) {
            if (static_cast<unsigned char>(ch) >= 0x20 && ch != 0x7F) name.push_back(ch);
        }
        hall.players.push_back(name.substr(0, 32));
        if (hall.players.size() == 16) break;
    }
    return hall;
}

std::string adhoc_room_code(std::string_view text) { return adhoc::normalize_room_code(text); }

std::string new_adhoc_room_code() {
    static const char *alphabet = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
    std::random_device random;
    std::string code;
    for (int i = 0; i < 8; ++i) code.push_back(alphabet[random() & 31u]);
    return code;
}

bool parse_adhoc_mac(std::string_view text, std::array<std::uint8_t, 6> &mac) {
    unsigned v[6];
    char sep[5];
    if (std::sscanf(std::string(text).c_str(), "%2x%c%2x%c%2x%c%2x%c%2x%c%2x", &v[0], &sep[0], &v[1], &sep[1], &v[2],
                    &sep[2], &v[3], &sep[3], &v[4], &sep[4], &v[5]) != 11) {
        return false;
    }
    for (const char c : sep) {
        if (c != ':' && c != '-') return false;
    }
    for (std::size_t i = 0; i < mac.size(); ++i) mac[i] = static_cast<std::uint8_t>(v[i]);
    return true;
}

std::string format_adhoc_room_code(const std::string &code) {
    return code.size() == 8 ? code.substr(0, 4) + "-" + code.substr(4) : code;
}

} // namespace mhf::psp
