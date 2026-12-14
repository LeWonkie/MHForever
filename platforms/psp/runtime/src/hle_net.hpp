#pragma once

// The state of the ad hoc networking of one Runtime, shared by the HLE of the control library (hle_net.cpp) and of the sockets
// (hle_net_sockets.cpp). docs/08-multiplayer.md section 1.2.

#include "hle.hpp"
#include "kernel.hpp"

#include "adhoc_link_aemu.hpp"
#include "adhoc_sockets.hpp"
#include "adhocctl.hpp"
#include "network_diagnostics.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mhf::psp::hle {

// MHF_TRACE_ADHOC=1 logs the ad hoc calls the game makes and what the library tells its handlers.
[[nodiscard]] bool net_tracing();
// MHF_TRACE_ADHOC=2 also dumps the start of every datagram (for working out what a game sends).
[[nodiscard]] bool net_tracing_packets();
void net_trace_packet(const char *direction, double seconds, int socket, const std::uint8_t *data, std::uint32_t length);
#define NET_TRACE(...)                                    \
    do {                                                  \
        if (::mhf::psp::hle::net_tracing()) {             \
            std::fprintf(stderr, "[adhoc] " __VA_ARGS__); \
            std::fputc('\n', stderr);                     \
        }                                                 \
    } while (0)

constexpr std::int32_t kDiscoverNone = 0, kDiscoverInProgress = 1, kDiscoverCompleted = 2;

struct NetState {
    Runtime *rt{};
    std::unique_ptr<adhoc::AemuLink> link; // null: no server configured
    std::unique_ptr<adhoc::Adhocctl> adhocctl;
    std::unique_ptr<adhoc::Sockets> sockets; // between sceNetAdhocInit and sceNetAdhocTerm, with a server
    bool adhoc_inited = false;               // sceNetAdhocInit
    bool poller_added = false;
    std::string room; // the private room (Runtime::set_adhoc_room), kept here until the library exists
    std::string server;      // the ad hoc server in use ("" none)
    std::string next_server; // Runtime::set_adhoc_server, waiting for the game to be in no hall (server_pending)
    bool server_pending = false;
    adhoc::Mac mac{};
    // Runtime::send_adhoc_message: waiting for the game's next datagram, which says the socket and port to use.
    struct HostMessage {
        std::vector<std::uint8_t> data;
        std::optional<adhoc::Mac> destination;
    };
    std::vector<HostMessage> host_outbox;
    int host_socket = -1;          // the socket and port of the game's last send, where host_outbox goes
    std::uint16_t host_port = 0;
    Runtime::AdhocMessageHandler host_handler = nullptr;
    Runtime::AdhocSendObserver send_observer = nullptr;
    std::size_t visible_peers = 0; // Runtime::set_adhoc_visible_peers: 0 shows every player to the game
    std::string hub_room; // Runtime::set_adhoc_hub_room: the hub applies in this room's halls only ("" the public ones)
    // The hub applies to the group joined last: on, and joined in the hub's room.
    [[nodiscard]] bool hub_on() const;
    // Whether the game sees this player of the group: one of hub_shown, below (hle_net.cpp).
    [[nodiscard]] bool peer_visible(const adhoc::Mac &mac) const;
    [[nodiscard]] std::size_t game_peer_count() const;
    // --hall-hub: the groups go by seniority in the group (who joined first), not by MAC, so that a newcomer never takes
    // the place of a player the game already shows. Each player says how long it has been in the group ("MHFX" 'S'
    // messages, every half second); hub_update() ranks the players that are settled by when they joined (then by MAC)
    // and keeps in hub_shown the players of this player's quest (see hub_update). A newcomer is settled, and shows
    // anyone to its game, once it has heard every player of its list (or after a while), so its list is complete.
    struct HubPeer {
        std::uint64_t joined_us = 0; // in this runtime's clock: when the message came, less the time it said
        bool settled = false;
        std::uint8_t quest_flags = 0; // Runtime::kAdhocHubHosting, kAdhocHubInParty
        bool has_target = false;      // asks for that host's quest (picked it at the board, or joined it)
        adhoc::Mac target{};
        std::vector<adhoc::Mac> seats; // a host's: the players it gave a seat (adhoc_hub_seats.hpp)
        std::vector<adhoc::Mac> peek;  // the hosts whose quests its open board lists (Runtime::set_adhoc_hub_peek)
    };
    std::map<adhoc::Mac, HubPeer> hub_peers;
    std::uint64_t hub_joined_us = 0, hub_last_said_us = 0;
    bool hub_settled = false;
    std::vector<adhoc::Mac> hub_shown;
    std::uint8_t hub_quest_flags = 0; // this player's, Runtime::set_adhoc_hub_quest
    bool hub_has_target = false;
    adhoc::Mac hub_target{};
    std::vector<adhoc::Mac> hub_seats; // this player's, while it hosts
    std::vector<adhoc::Mac> hub_peek;  // Runtime::set_adhoc_hub_peek
    struct Given {
        adhoc::Mac source;
        std::vector<std::uint8_t> data;
        std::uint64_t at_us;
    };
    std::vector<Given> game_inbox; // Runtime::give_adhoc_datagram: answers for the board in use, dropped when it is closed
    std::string hub_last_log;
    void hub_update(std::uint64_t now_us);
    // A seniority message: taken here, never given to the game nor to the game program.
    bool hub_take(const adhoc::Mac &source, const std::uint8_t *data, std::uint32_t length, std::uint64_t now_us);
    // The players the server's word left unsure (adhoc::Peer::unsure), since when: dropped after kUnsureFor without a
    // datagram. prune_unsure() runs with the game's peer list calls and the game program's message pump.
    std::map<adhoc::Mac, std::uint64_t> unsure_since;
    void prune_unsure(std::uint64_t now_us);
    std::int32_t discover_status = kDiscoverNone;
    std::uint32_t discover_params = 0;
    bool discover_stopping = false;

    // MHF_TRACE_ADHOC=1: what the game does with its datagrams, summed up once a second.
    struct Traffic {
        std::uint64_t window_start_us = 0;
        int sent = 0, send_blocked = 0, received = 0, receive_empty = 0;
        std::uint64_t sent_bytes = 0, received_bytes = 0;
    } traffic;
    SocketDiagnostics socket_diagnostics;
    // Counts one datagram call and prints the summary when a second has passed.
    void note_datagram(char kind, std::uint32_t result, std::uint32_t bytes) {
        if (!net_tracing()) return;
        if (kind == 's') {
            if (result == 0) { ++traffic.sent; traffic.sent_bytes += bytes; }
            else ++traffic.send_blocked;
        } else {
            if (result == 0) { ++traffic.received; traffic.received_bytes += bytes; }
            else ++traffic.receive_empty;
        }
        const std::uint64_t now = rt->now_us();
        if (traffic.window_start_us == 0) traffic.window_start_us = now;
        if (now - traffic.window_start_us < 1'000'000) return;
        std::fprintf(stderr, "[adhoc] %.1f s: sent %d (%llu bytes, %d refused), received %d (%llu bytes), %d empty reads\n",
                     static_cast<double>(now) / 1e6, traffic.sent, static_cast<unsigned long long>(traffic.sent_bytes), traffic.send_blocked,
                     traffic.received, static_cast<unsigned long long>(traffic.received_bytes), traffic.receive_empty);
        traffic = {};
        traffic.window_start_us = now;
    }

    // Called by the kernel on every scheduler pass: tells the game's handlers what the library saw.
    void deliver() {
        if (sockets) sockets->pump_writes();
        if (!adhocctl || !adhocctl->initialized()) return;
        for (const adhoc::Notification &n : adhocctl->poll()) {
            NET_TRACE("event %d error %d to %zu handler(s)", n.event, n.error, adhocctl->handlers().size());
            const std::vector<adhoc::Handler> handlers = adhocctl->handlers(); // a handler may add or remove handlers
            for (const adhoc::Handler &h : handlers) {
                if (h.function != 0) {
                    rt->kernel().call_from_interrupt(h.function, {static_cast<std::uint32_t>(n.event),
                                                                  static_cast<std::uint32_t>(n.error), h.argument});
                }
            }
        }
    }
};

[[nodiscard]] NetState &net_state(Runtime &rt);
// Moves to the server Runtime::set_adhoc_server chose, when nothing would be cut off by it.
void net_apply_server(NetState &s);
void net_pump_host_messages(Runtime &rt, NetState &s); // hle_net_sockets.cpp

} // namespace mhf::psp::hle
