// The extended halls' room code is a valid room code: an invalid one would put the hub in the public halls.
#include "check.hpp"
#include "hall_extended.hpp"
#include "mhf/psp/runtime.hpp"

int main() {
    MHF_CHECK(mhf::psp::adhoc_room_code(hall::kExtendedHallsRoom) == hall::kExtendedHallsRoom);
    return mhf::test::finish("test_hall_extended");
}
