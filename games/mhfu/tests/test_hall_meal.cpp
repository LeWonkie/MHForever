#include "check.hpp"
#include "hall_meal.hpp"

int main() {
    mhf::mhfu::HallMeal menu;
    MHF_CHECK(!menu.begin(0,1));
    MHF_CHECK(menu.begin(1,2));
    MHF_CHECK(!menu.begin(3,2));
    MHF_CHECK(!menu.poll(3,2));
    MHF_CHECK(menu.poll(1,2));
    MHF_CHECK(!menu.poll(1,2));
    MHF_CHECK(!menu.finish(2,0));
    MHF_CHECK(menu.poll(1,2));
    MHF_CHECK(menu.finish(2,1));
    MHF_CHECK(!menu.finish(2,1));
    MHF_CHECK(!menu.begin(1,2));
    menu.closed = false;
    MHF_CHECK(menu.begin(1,2));
    MHF_CHECK(menu.poll(1,2));
    MHF_CHECK(!menu.finish(2,-1) && menu.closed);
    menu = {};
    MHF_CHECK(menu.begin(1,2));
    MHF_CHECK(!menu.poll(1,3) && !menu.player);
    MHF_CHECK(menu.begin(1,2));
    MHF_CHECK(menu.poll(1,2));
    MHF_CHECK(!menu.finish(3,1) && !menu.player);
    MHF_CHECK(menu.begin(1,2));
    MHF_CHECK(menu.poll(1,2));
    menu = {};
    MHF_CHECK(!menu.finish(2,1));
    return mhf::test::finish("hall_meal");
}
