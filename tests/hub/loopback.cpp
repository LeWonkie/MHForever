#define NOMINMAX
#ifdef NDEBUG
#error Run this test with assertions enabled
#endif
// Synthetic localhost transport only. No game, guest RAM or public endpoint.
#include <winsock2.h>
#include "adhoc_hub_seats.hpp"
#include "hall_board.hpp"
#include <cassert>
#include <cstdio>
#pragma comment(lib,"Ws2_32.lib")
using namespace mhf::psp::adhoc::hub;
struct Peer {
    SOCKET fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    sockaddr_in addr{};
    Mac mac{};
    Peer() {
        addr.sin_family=AF_INET;
        addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        int n=sizeof(addr), timeout=2000;
        assert(fd!=INVALID_SOCKET);
        assert(bind(fd,reinterpret_cast<sockaddr*>(&addr),n)==0);
        assert(getsockname(fd,reinterpret_cast<sockaddr*>(&addr),&n)==0);
        assert(setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&timeout),sizeof(timeout))==0);
    }
    ~Peer(){closesocket(fd);}
};
void run(int n){
    std::vector<Peer> peers(n);
    auto &viewer=peers.back();
    hall::Roster roster;
    for(int i=0;i<n;++i) peers[i].mac={2,0,0,0,0,static_cast<unsigned char>(i+1)};
    for(int cycle=0;cycle<2;++cycle){
        for(int i=0;i<n-1;++i){
            auto &p=peers[i];
            std::array<unsigned char,119> d{};
            d[4]=1; d[5]=16; d[6]=0x66; d[7]=2; d[9]=95;
            std::copy(viewer.mac.begin(),viewer.mac.end(),d.begin()+14);
            std::copy(p.mac.begin(),p.mac.end(),d.begin()+26);
            assert(sendto(p.fd,reinterpret_cast<char*>(d.data()),119,0,reinterpret_cast<sockaddr*>(&viewer.addr),sizeof(viewer.addr))==119);
            d.fill(0);
            sockaddr_in from{};
            int len=sizeof(from);
            assert(recvfrom(viewer.fd,reinterpret_cast<char*>(d.data()),119,0,reinterpret_cast<sockaddr*>(&from),&len)==119);
            assert(from.sin_port==p.addr.sin_port);
            assert(hall::Board::classify(d,p.mac,viewer.mac)==hall::Board::Message::listing);
            roster.add(p.mac,i+1);
        }
        assert(roster.count==static_cast<unsigned>(n-1));
    }
    auto m=[&](int i){return peers[i].mac;};
    auto a=seat({m(1),m(2)},{m(1),m(2),m(3),m(3),m(4)},3);
    assert((a==std::vector<Mac>{m(1),m(2),m(3)}));
    assert(seat(a,{m(4),m(3),m(1),m(2)},3)==a);
    if(n>=8){
        auto b=seat({},{m(5),m(6),m(7)},3);
        assert(shown(m(1),false,{},&peers[4].mac,&b).empty());
        assert(shown(m(5),false,{},&peers[0].mac,&a).empty());
        assert(shown(m(5),false,{},&peers[4].mac,&b).size()==3);
    }
    std::printf("PASS sockets=%d listings=%d distinct=%zu\n",n,2*(n-1),roster.count);
}
int main(){
    WSADATA data{};
    assert(WSAStartup(MAKEWORD(2,2),&data)==0);
    for(int n:{5,8,20}) run(n);
    WSACleanup();
}
