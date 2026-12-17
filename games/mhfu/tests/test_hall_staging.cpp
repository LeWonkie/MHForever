#include "check.hpp"
#include "hall_staging.hpp"
using namespace mhf::mhfu;

int main() {
    std::array<std::uint32_t, 8> sizes{};
    sizes.fill(staging_bytes/8);
    std::array<ResourceRange, 48> resources{};
    constexpr std::uint32_t base = 1u << 20;
    auto plan = [&] { return plan_staging(base,sizes,resources,{64,128}); };
    MHF_CHECK(plan().has_value());
    sizes[7]++;
    MHF_CHECK(!plan());
    sizes[7]=0xffffffffu;
    MHF_CHECK(!plan());
    sizes[7]=0;
    MHF_CHECK(!plan());
    sizes.fill(65);
    const auto layout = plan();
    MHF_CHECK(layout && layout->at(1).address == base+128);
    MHF_CHECK(!plan_staging(base+1,sizes,resources,{64,128}));
    MHF_CHECK(!plan_staging(0xffffffc0u,sizes,resources,{64,128}));
    MHF_CHECK(!plan_staging(base,sizes,resources,{base-1,2}));
    for (auto &entry : resources) {
        entry = {base-1,2};
        MHF_CHECK(!plan());
        entry = {};
    }
    resources[32] = {base,65};
    MHF_CHECK(plan().has_value());
    resources[32].size++;
    MHF_CHECK(!plan());
    return mhf::test::finish("hall_staging");
}
