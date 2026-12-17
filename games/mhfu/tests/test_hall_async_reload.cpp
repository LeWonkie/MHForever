#include "check.hpp"
#include "hall_async_reload.hpp"
using namespace mhf::mhfu;
namespace {
struct Fake final : HallAsyncOperations {
    bool owned = true, live = true, pose = false, boundary = false, blocked = false;
    unsigned loads = 0, commits = 0, drains = 0;
    HallStagingEvidence availability() noexcept override { return {true,true,true,true,true}; }
    std::uint64_t reservation = 0;
    bool reserve_native(std::uint64_t token) noexcept override {
        if (!owned || reservation) return false;
        reservation = token;
        return true;
    }
    bool release_native(std::uint64_t token) noexcept override {
        if (!owns_native(token)) return false;
        reservation = 0;
        return true;
    }
    bool owns_native(std::uint64_t token) noexcept override { return owned && token && token == reservation; }
    bool current(const HallRefreshRequest&) noexcept override { return live; }
    Load poll_load(const HallRefreshRequest&, std::uint64_t) noexcept override { return ++loads < 3 ? Load::pending : Load::ready; }
    HallReloadReadiness commit_evidence(const HallRefreshRequest&) noexcept override { return {true,true,true,boundary,true,pose}; }
    HallReloadBackend::Commit replace(const HallRefreshRequest&, std::uint64_t) noexcept override { ++commits; return HallReloadBackend::Commit::applied; }
    Drain drain(std::uint64_t, bool) noexcept override { return ++drains < 2 ? Drain::pending : Drain::clean; }
    void block_staging() noexcept override { blocked = true; }
};
}
int main() {
    const HallRefreshRequest request{1,2,3,4};
    {
        HallStagingLease lease; Fake f; HallAsyncReload reload(f,lease), other(f,lease);
        f.owned=false;
        MHF_CHECK(!reload.start(request,true));
        f.owned=true;
        MHF_CHECK(reload.start(request,true));
        MHF_CHECK(!other.start(request,true));
        MHF_CHECK(reload.tick(true)==HallAsyncResult::loading);
        MHF_CHECK(reload.tick(true)==HallAsyncResult::loading);
        MHF_CHECK(reload.tick(true)==HallAsyncResult::waiting_boundary);
        MHF_CHECK(reload.tick(true)==HallAsyncResult::waiting_boundary);
        f.boundary=true;
        MHF_CHECK(reload.tick(true)==HallAsyncResult::waiting_boundary);
        MHF_CHECK(f.commits==0);
        f.pose=true;
        MHF_CHECK(reload.tick(true)==HallAsyncResult::draining);
        MHF_CHECK(f.commits==1);
        MHF_CHECK(reload.tick(true)==HallAsyncResult::draining);
        MHF_CHECK(!other.start(request,true));
        MHF_CHECK(reload.tick(true)==HallAsyncResult::applied);
        MHF_CHECK(other.start(request,true));
    }
    {
        HallStagingLease lease; Fake f; HallAsyncReload reload(f,lease);
        MHF_CHECK(reload.start(request,true));
        MHF_CHECK(reload.tick(true)==HallAsyncResult::loading);
        f.live=false;
        MHF_CHECK(reload.tick(true)==HallAsyncResult::draining);
        MHF_CHECK(reload.tick(true)==HallAsyncResult::retry);
        MHF_CHECK(f.commits==0);
    }
    {
        HallStagingLease lease; Fake f; HallAsyncReload reload(f,lease);
        MHF_CHECK(reload.start(request,true));
        f.owned=false;
        MHF_CHECK(reload.tick(true)==HallAsyncResult::quarantined);
        MHF_CHECK(f.blocked && f.commits==0);
        MHF_CHECK(!reload.start(request,true));
    }
    for (unsigned budget : {1u, 5u}) {
        HallStagingLease lease; Fake f; HallAsyncReload reload(f,lease,budget,2);
        MHF_CHECK(reload.start(request,true));
        for (unsigned i=0; i<budget; ++i) (void)reload.tick(true);
        MHF_CHECK(reload.tick(true)==HallAsyncResult::draining);
        MHF_CHECK(reload.tick(true)==HallAsyncResult::retry);
        MHF_CHECK(f.commits==0 && !f.reservation && lease.available());
    }
    {
        HallStagingLease lease; Fake f; HallAsyncReload reload(f,lease,1,1);
        MHF_CHECK(reload.start(request,true));
        MHF_CHECK(reload.tick(false)==HallAsyncResult::draining);
        MHF_CHECK(reload.tick(false)==HallAsyncResult::quarantined);
        MHF_CHECK(f.blocked && f.reservation && !lease.available());
    }
    return mhf::test::finish("test_hall_async_reload");
}
