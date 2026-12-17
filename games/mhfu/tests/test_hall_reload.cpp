#include "check.hpp"
#include "hall_reload.hpp"
#include <string_view>

using namespace mhf::mhfu;
namespace {
struct Fake final : HallReloadBackend {
    HallReloadReadiness evidence{true, true, true, true, true, true};
    bool free = true, pose = true, current = true, clean = true;
    Commit outcome = Commit::applied;
    char calls[16]{};
    unsigned n = 0;
    void mark(char c) noexcept { calls[n++] = c; }
    HallReloadReadiness readiness(const HallRefreshRequest&) noexcept override { mark('r'); return evidence; }
    bool acquire() noexcept override { mark('a'); return free; }
    bool stage(const HallRefreshRequest&) noexcept override { mark('s'); return pose; }
    bool can_commit(const HallRefreshRequest&) noexcept override { mark('v'); return current; }
    Commit commit(const HallRefreshRequest&) noexcept override { mark('c'); return outcome; }
    bool finish(bool applied) noexcept override { mark(applied ? 'f' : 'b'); return clean; }
    void quarantine() noexcept override { mark('q'); }
    std::string_view trace() const { return {calls, n}; }
};
}
int main() {
    {
        HallStagingLease lease;
        const HallStagingEvidence available{true, true, true, true, true};
        MHF_CHECK(!lease.acquire({}));
        for (auto field : {&HallStagingEvidence::dispatcher_exclusive, &HallStagingEvidence::entity_absent,
                           &HallStagingEvidence::record_absent, &HallStagingEvidence::resource_unowned,
                           &HallStagingEvidence::work_queue_empty}) {
            auto evidence = available;
            evidence.*field = false;
            MHF_CHECK(!lease.acquire(evidence));
        }
        const auto first = lease.acquire(available);
        MHF_CHECK(first && lease.owns(*first));
        if (!first) return 1;
        MHF_CHECK(!lease.acquire(available));
        MHF_CHECK(lease.release(*first, true, true));
        const auto next = lease.acquire(available);
        MHF_CHECK(next && *next != *first);
        if (!next) return 1;
        MHF_CHECK(!lease.release(*first, true, true));
        MHF_CHECK(!lease.quarantine(*first));
        MHF_CHECK(lease.owns(*next));
        MHF_CHECK(!lease.release(*next, false, true));
        MHF_CHECK(!lease.owns(*next));
        MHF_CHECK(!lease.acquire(available));
        MHF_CHECK(!lease.release(*next, true, true));
    }    const HallRefreshRequest request{1, 2, 3, 4};
    MHF_CHECK(!HallReloadReadiness{}.complete());
    for (auto field : {&HallReloadReadiness::region_verified, &HallReloadReadiness::hall_active,
                       &HallReloadReadiness::current_eligible_peer, &HallReloadReadiness::frame_boundary,
                       &HallReloadReadiness::dispatcher_exclusive, &HallReloadReadiness::pose_compatible}) {
        HallReloadTransaction tx; Fake f;
        f.evidence.*field = false;
        MHF_CHECK(tx.run(f, request, true) == HallReloadResult::deferred);
        MHF_CHECK(f.trace() == "r");
    }
    {
        HallReloadTransaction tx; Fake f;
        MHF_CHECK(tx.run(f, request, false) == HallReloadResult::deferred);
        MHF_CHECK(f.trace().empty());
        f.evidence.region_verified = false;
        MHF_CHECK(tx.run(f, request, true) == HallReloadResult::deferred);
        MHF_CHECK(f.trace() == "r");
    }
    {
        HallReloadTransaction tx; Fake f; f.free = false;
        MHF_CHECK(tx.run(f, request, true) == HallReloadResult::deferred);
        MHF_CHECK(f.trace() == "ra");
    }
    {
        HallReloadTransaction tx; Fake f; f.pose = false;
        MHF_CHECK(tx.run(f, request, true) == HallReloadResult::retry);
        MHF_CHECK(f.trace() == "rasb");
    }
    {
        HallReloadTransaction tx; Fake f; f.current = false;
        MHF_CHECK(tx.run(f, request, true) == HallReloadResult::retry);
        MHF_CHECK(f.trace() == "rasvb");
        Fake next;
        MHF_CHECK(tx.run(next, request, true) == HallReloadResult::applied);
        MHF_CHECK(next.trace() == "rasvcf");
    }
    {
        HallReloadTransaction tx; Fake f; f.outcome = Fake::Commit::unchanged;
        MHF_CHECK(tx.run(f, request, true) == HallReloadResult::retry);
        MHF_CHECK(f.trace() == "rasvcb");
    }
    {
        HallReloadTransaction tx; Fake f; f.outcome = Fake::Commit::uncertain;
        MHF_CHECK(tx.run(f, request, true) == HallReloadResult::quarantined);
        MHF_CHECK(f.trace() == "rasvcq");
        Fake next;
        MHF_CHECK(tx.run(next, request, true) == HallReloadResult::quarantined);
        MHF_CHECK(next.trace().empty());
    }
    for (const bool applied : {false, true}) {
        HallReloadTransaction tx; Fake f; f.clean = false; f.pose = applied;
        MHF_CHECK(tx.run(f, request, true) == HallReloadResult::quarantined);
        MHF_CHECK(f.trace() == (applied ? "rasvcfq" : "rasbq"));
        MHF_CHECK(tx.run(f, request, true) == HallReloadResult::quarantined);
    }
    return mhf::test::finish("test_hall_reload");
}
