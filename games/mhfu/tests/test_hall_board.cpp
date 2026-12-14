#include "check.hpp"
#include "hall_board.hpp"

int main() {
    using hall::Board;
    using M = Board::Message;
    const auto first = Board::page(5, 0);
    const auto second = Board::page(5, first.next);
    MHF_CHECK(first.first == 0 && first.last == 4 && first.next == 1);
    MHF_CHECK(second.first == 4 && second.last == 5 && second.next == 0);
    MHF_CHECK(Board::page(4, 0).last == 4 && Board::page(4, 0).next == 0);
    MHF_CHECK(Board::page(0, 3).last == 0);
    MHF_CHECK(Board::page(1, 3).next == 0);
    const hall::Mac host{2, 0, 0, 0, 0, 1}, client{2, 0, 0, 0, 0, 2};
    std::array<std::uint8_t, 798> packet{};
    packet[4] = 1;
    packet[6] = 0x66;
    auto check = [&](std::size_t size, std::uint8_t op, std::uint8_t version, M expected) {
        packet[5] = version;
        packet[7] = op;
        packet[8] = static_cast<std::uint8_t>((size - 24) >> 8);
        packet[9] = static_cast<std::uint8_t>(size - 24);
        auto data = std::span(packet).first(size);
        MHF_CHECK(Board::classify(data, host, client) == expected);
        for (std::size_t i = 0; i < size; ++i) MHF_CHECK(Board::classify(data.first(i), host, client) == M::none);
        MHF_CHECK(Board::classify(std::span(packet).first(size + 1), host, client) == M::none);
        packet[7] = 3;
        MHF_CHECK(Board::classify(data, host, client) == M::none);
    };
    std::fill_n(packet.begin() + 14, 6, 255);
    check(24, 1, 16, M::list);
    std::copy(client.begin(), client.end(), packet.begin() + 14);
    check(24, 1, 16, M::none);
    check(24, 5, 1, M::details);
    check(119, 2, 16, M::none);
    std::copy(host.begin(), host.end(), packet.begin() + 26);
    check(119, 2, 16, M::listing);
    std::copy(host.begin(), host.end(), packet.begin() + 27);
    for (std::uint8_t members = 1; members <= 4; ++members) {
        packet[24] = members;
        check(25u + 193u * members, 5, 2, M::party);
    }
    packet[24] = 3;
    check(411, 5, 2, M::none);
    packet[24] = 2;
    packet[27] ^= 1;
    check(411, 5, 2, M::none);
    packet[27] ^= 1;
    packet[14] ^= 1;
    check(411, 5, 2, M::none);
    return mhf::test::finish("test_hall_board");
}
