#include "check.hpp"
#include "hall_refresh_queue.hpp"
#include "hall_native_backend.hpp"
#include <vector>

using namespace mhf::mhfu;
namespace {
struct Operations final : HallNativeOperations {
    HallRefreshQueue& queue;
    std::vector<HallRefreshRequest> attempts;
    bool free = true, stale = false, restored = true, blocked = false;
    unsigned replaced = 0;
    explicit Operations(HallRefreshQueue& q) : queue(q) { attempts.reserve(50); }
    HallReloadReadiness inspect(const HallRefreshRequest& r) noexcept override {
        attempts.push_back(r);
        return {true, true, queue.current(r), true, true, true};
    }
    HallStagingEvidence inspect_staging() noexcept override { return {true, free, true, true, true}; }
    bool prepare(const HallRefreshRequest&, std::uint64_t) noexcept override { return true; }
    bool still_safe(const HallRefreshRequest& r, std::uint64_t) noexcept override { return !stale && queue.current(r); }
    HallReloadBackend::Commit replace(const HallRefreshRequest&, std::uint64_t) noexcept override {
        ++replaced;
        return HallReloadBackend::Commit::applied;
    }
    bool dispose(bool, std::uint64_t) noexcept override { return restored; }
    void block_staging() noexcept override { blocked = true; }
};
}
int main() {
    HallRefreshQueue queue;
    Operations operations(queue);
    HallStagingLease lease;
    HallNativeBackend backend(operations, lease);
    MHF_CHECK(queue.join(1, 10, 100));
    MHF_CHECK(!queue.join(1, 11, 100));
    MHF_CHECK(!queue.join(3, 0, 300));
    MHF_CHECK(queue.dispatch(backend, true) == HallReloadResult::deferred);
    MHF_CHECK(queue.announce({1, 10, 1, 100}, true));
    MHF_CHECK(queue.dispatch(backend, true) == HallReloadResult::deferred);
    MHF_CHECK(!queue.announce({1, 10, 1, 101}, true));
    MHF_CHECK(!queue.announce({1, 10, 2, 101}, false));
    MHF_CHECK(queue.announce({1, 10, 2, 101}, true));
    MHF_CHECK(queue.announce({1, 10, 3, 102}, true));
    MHF_CHECK(!queue.current({1, 10, 2, 101}));
    MHF_CHECK(queue.current({1, 10, 3, 102}));
    MHF_CHECK(queue.dispatch(backend, false) == HallReloadResult::deferred);
    MHF_CHECK(operations.attempts.empty());
    operations.free = false;
    MHF_CHECK(queue.dispatch(backend, true) == HallReloadResult::deferred);
    MHF_CHECK(operations.attempts.back().appearance == 102);
    MHF_CHECK(queue.join(2, 20, 200));
    MHF_CHECK(queue.announce({2, 20, 1, 201}, true));
    operations.free = true;
    MHF_CHECK(queue.dispatch(backend, true) == HallReloadResult::applied);
    MHF_CHECK(operations.attempts.back().peer == 2);
    operations.stale = true;
    MHF_CHECK(queue.dispatch(backend, true) == HallReloadResult::retry);
    MHF_CHECK(operations.attempts.back().peer == 1);
    MHF_CHECK(!queue.leave(1, 99));
    MHF_CHECK(queue.leave(1, 10));
    MHF_CHECK(queue.join(1, 11, 103));
    MHF_CHECK(!queue.announce({1, 10, 4, 999}, true));
    MHF_CHECK(queue.dispatch(backend, true) == HallReloadResult::deferred);
    MHF_CHECK(queue.announce({1, 11, 1, 104}, true));
    operations.stale = false;
    MHF_CHECK(queue.dispatch(backend, true) == HallReloadResult::applied);
    MHF_CHECK(queue.dispatch(backend, true) == HallReloadResult::deferred);
    MHF_CHECK(queue.announce({1, 11, 2, 105}, true));
    operations.restored = false;
    MHF_CHECK(queue.dispatch(backend, true) == HallReloadResult::quarantined);
    MHF_CHECK(operations.blocked);
    MHF_CHECK(operations.replaced == 3);
    const auto count = operations.attempts.size();
    MHF_CHECK(queue.dispatch(backend, true) == HallReloadResult::quarantined);
    MHF_CHECK(operations.attempts.size() == count);
    return mhf::test::finish("test_hall_refresh_queue");
}
