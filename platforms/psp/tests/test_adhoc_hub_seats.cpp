// --hall-hub parties (adhoc_hub_seats.hpp): the host owns its seats, and only a party's players see each other.
#include "adhoc_hub_seats.hpp"
#include "check.hpp"

using mhf::psp::adhoc::hub::Mac;
using mhf::psp::adhoc::hub::push_latest;
using mhf::psp::adhoc::hub::seat;
using mhf::psp::adhoc::hub::shown;

int main() {
    const Mac host{2, 0, 0, 0, 0, 1}, a{2, 0, 0, 0, 0, 2}, b{2, 0, 0, 0, 0, 3}, c{2, 0, 0, 0, 0, 4}, d{2, 0, 0, 0, 0, 5};

    // Seats go in the order asked, at most `places`; the fourth asker gets none.
    auto seats = seat({}, {a, b, c, d}, 3);
    MHF_CHECK((seats == std::vector<Mac>{a, b, c}));
    // A seated player keeps its seat over an older newcomer; one that stops asking gives it back.
    seats = seat({c}, {d, c}, 3);
    MHF_CHECK((seats == std::vector<Mac>{c, d}));
    seats = seat({a, b, c}, {a, c, d}, 3);
    MHF_CHECK((seats == std::vector<Mac>{a, c, d}));
    MHF_CHECK(seat({a, b}, {}, 3).empty());

    // A host sees its seats; nobody else is shown anything without a seat.
    MHF_CHECK((shown(host, true, {a, b}, nullptr, nullptr) == std::vector<Mac>{a, b}));
    MHF_CHECK(shown(a, false, {}, nullptr, nullptr).empty());                 // in the hall: figurants only
    const std::vector<Mac> host_seats{a, b};
    MHF_CHECK(shown(c, false, {}, &host, &host_seats).empty());               // asked, no seat (yet): nobody
    MHF_CHECK(shown(a, false, {}, &host, nullptr).empty());                   // its host is not hosting (any more)
    // A seated player sees its host and the other seated players: mutual with the host and with them.
    MHF_CHECK((shown(a, false, {}, &host, &host_seats) == std::vector<Mac>{host, b}));
    MHF_CHECK((shown(b, false, {}, &host, &host_seats) == std::vector<Mac>{host, a}));
    return mhf::test::finish("test_adhoc_hub_seats");

    // The board's answers: one per host, the newest kept, the oldest dropped past the cap.
    struct Given { Mac source; int n; };
    std::vector<Given> q;
    push_latest(q, Given{a, 1}, 2);
    push_latest(q, Given{b, 2}, 2);
    push_latest(q, Given{a, 3}, 2); // replaces a's, which goes behind b's
    MHF_CHECK(q.size() == 2 && q[0].source == b && q[1].source == a && q[1].n == 3);
    push_latest(q, Given{c, 4}, 2); // full: b, the oldest, goes
    MHF_CHECK(q.size() == 2 && q[0].source == a && q[1].source == c);
}
