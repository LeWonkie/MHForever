"""Exercise production callbacks with a controlled clock, no game data."""
from pathlib import Path
import tempfile, subprocess, shutil
root = Path("games/mhfu/host").resolve()
s = (root/"main.cpp").read_text(encoding="utf-8")
def section(a,b):
    start = s.index(a)
    return s[start:s.index(b,start)]
def fn(name):
    return section(name,"\n}")+"\n}\n"
code = r"""
#include "hall_board.hpp"
#include <vector>
#include <optional>
#include <cstdio>
#include <cassert>
#include <string>
std::string mac_text(const hall::Mac&){return {};}
struct Context { unsigned gpr[32]{}; };
bool g_hall_hub=true;
namespace region { unsigned addr=1; unsigned *mh_hall_local_mac=&addr; }
struct Runtime {
    enum { kAdhocHubHosting=1,kAdhocHubInParty=2 };
    unsigned now=100,status=1,flags=0;
    hall::Mac local{2,1};
    bool targeted=false;
    std::vector<std::uint8_t> sent;
    void send_adhoc_message_to(const hall::Mac &,std::vector<std::uint8_t> msg){sent=std::move(msg);}
    unsigned now_us(){return now;}
    bool adhoc_peer_hidden(const hall::Mac&){return true;}
    bool present=true;
    bool adhoc_peer_present(const hall::Mac&){return present;}
    Runtime &memory(){return *this;}
    void copy_out(unsigned,hall::Mac& m){m=local;}
    std::array<std::uint8_t,64> ram{};
    bool contains(unsigned p,unsigned n){return p<=ram.size() && n<=ram.size()-p;}
    void copy_in(unsigned p,std::span<const std::uint8_t> bytes){
        assert(contains(p,bytes.size()));
        std::copy(bytes.begin(),bytes.end(),ram.begin()+p);
    }
    void store16(unsigned,unsigned){}
    unsigned load8(unsigned){return status;}
    unsigned load16(unsigned){return 0;}
    unsigned printed=0, measured=0, calls=0;
    unsigned load32(unsigned){return 1;}
    void call(Context &c,unsigned id){
        ++calls;
        if(id==10) printed=c.gpr[9];
    }
    void set_adhoc_hub_quest(int f,const hall::Mac* m){flags=f;targeted=m!=nullptr;}
};
void hub_log(const char*,...){}
namespace psprecomp {using GuestMemory=Runtime;}
namespace region {
    unsigned print=10, width=11;
    auto mh_guide_order_food_text=&addr, mh_guide_quest_board_text=&addr, mh_text_manager_ptr=&addr;
    auto mh_font_ptr=&addr, mh_text_get=&addr, mh_guide_colon_text=&addr, mh_guide_format=&addr;
    auto mh_font_print_at=&print, mh_font_text_width=&width, mh_guide_box=&addr, mh_guide_button=&addr;
}
constexpr bool kHallMealMapped=true,kHallMealGuideMapped=true;
constexpr unsigned kGuideFrameColour=0,kGuideTriangleSprite=0x34,kGuideCockpitAlpha=1;
bool g_hall_meal_guide=false;
unsigned meal_call(Runtime &rt,Context&,unsigned id,unsigned,unsigned value){
    if(id==11) rt.measured=value;
    return 9;
}
"""
code += next(l for l in s.splitlines() if l.startswith("constexpr std::uint64_t kQuestHeardFor"))+"\n"
code += section("struct HallQuest {","void observe_departure_member(")
code += "".join(fn(n+"(") for n in ["void quest_state_changed","void quest_forget","void on_board_join_result","bool board_host","bool board_incoming"])
code += r"""
std::vector<std::uint8_t> hub_message(std::uint8_t type,std::size_t n){
    std::vector<std::uint8_t> out(n+8);out[4]=type;out[5]=1;return out;
}
bool hub_in_lobby(Runtime &){return true;}
""" + fn("void on_board_poll(") + fn("void send_board(") + fn("void on_hall_guide_done(") + r"""
void tick(Runtime &rt){
    const auto now=rt.now_us();
""" + section("// A departing host withdraws", "// Square at the board") + section("// Asked to join a quest and given", "rt.pump_adhoc_messages();") + r"""
}
void receive(Runtime &rt,const hall::Mac &source,std::span<const std::uint8_t> message){
    const bool g_hall_hub=true;
    auto hub_in_lobby=[](Runtime&){return true;};
""" + section("if (g_hall_hub && message.size() >= 8 && message[4] == 'B')", "            return;\n        }") + r"""
    }
}
void withdraw(const hall::Mac &source){
    std::array<unsigned char,8> message{};
    message[6]=1;
""" + section("if (message.size() == 8 && message[6] == 1)", "        auto q = std::find_if(g_hall_quests") + r"""
}
void transition(Runtime &rt,bool in_lobby){
""" + section("static bool left_hall = false;", "if (!in_lobby && !g_figurants.empty())") + r"""
}
void confirm(Runtime &rt,const hall::Mac &host){
    std::array<std::uint8_t,24> datagram{};
    std::copy(host.begin(),host.end(),datagram.begin()+14);
    const int sub=3;
    if(false){
""" + section("} else if (g_quest_in_party && !g_quest_hosting && sub == 3","        if (family == 0x66 && sub == 0x06)") + r"""
void post(Runtime &rt){
    const int family=0x66,sub=6;
    std::vector<std::uint8_t> datagram(24);
    auto announce_quest=[](Runtime&,bool){};
""" + section("if (family == 0x66 && sub == 0x06)", "} else if (family == 0x65 && sub == 0x07)") + r"""
    }
}
int main(){
    Runtime rt;
    Context ctx;
    rt.ram.fill(0x55);
    unsigned hints=0;
    for(unsigned char n=5;n<=19;++n){
        g_hall_quests.clear();
        for(unsigned char i=n;i>0;--i) g_hall_quests.push_back({{2,i},rt.now,true});
        g_hall_quests.push_back({{3,1},rt.now,false});
        for(unsigned char anchor=0;anchor<=n;++anchor){
            g_board_after=hall::Mac{2,anchor};
            g_board_hint=16;
            assert(board_hint(rt,9)==16);
            const std::string label(reinterpret_cast<const char*>(rt.ram.data()+16));
            set_board_open(rt,true);
            std::string expected=std::to_string(g_board_hosts.front()[1]);
            if(g_board_hosts.size()>1) expected+="-"+std::to_string(g_board_hosts.back()[1]);
            expected+="/"+std::to_string(n);
            assert(label==expected && rt.ram[15]==0x55 && rt.ram[32]==0x55);
            set_board_open(rt,false);
            ++hints;
        }
    }
    ctx.gpr[20]=1;
    g_board_guide=true;
    on_hall_guide_done(rt,ctx);
    assert(rt.calls==3 && rt.printed==16 && rt.measured==16 && !g_board_guide);
    on_hall_guide_done(rt,ctx);
    assert(rt.calls==3);
    const auto saved=rt.ram;
    g_hall_meal_guide=g_board_guide=true;
    on_hall_guide_done(rt,ctx);
    assert(rt.calls==6 && rt.printed==9 && rt.measured==9 && rt.ram==saved);
    puts("PASS guide draw, width, single consumption and meal precedence");
    g_board_hint=0;
    assert(board_hint(rt,9)==9);
    g_board_hint=55;
    assert(board_hint(rt,9)==9);
    g_board_hint=16;
    g_hall_hub=false;
    assert(board_hint(rt,9)==9);
    g_hall_hub=true;
    rt.now+=kQuestHeardFor+1;
    assert(board_hint(rt,9)==9 && rt.ram==saved);
    rt.now=100;
    quest_forget(rt);
    std::printf("PASS %u live board ranges and bounded fallback\n",hints);
    g_board_seen_us=99;
    g_board_after=hall::Mac{2,4};
    g_board_guide=true;
    transition(rt,false);
    transition(rt,true);
    const bool stale_board=g_board_seen_us || g_board_after || g_board_guide;
    g_quest_join_pending=g_quest_in_party=g_quest_has_target=true;
    g_quest_target={2,7};
    post(rt);
    const bool stale_guest=rt.flags!=1 || rt.targeted || g_quest_join_pending;
    std::printf("stale board=%d stale guest=%d\n",stale_board,stale_guest);
    if(stale_board || stale_guest) return 1;
    on_board_join_result(rt,ctx);
    assert(rt.flags==1 && !rt.targeted);
    transition(rt,false);
    assert(rt.flags==1);
    transition(rt,true);
    assert(!rt.flags && g_quest_posted.empty());
    for(unsigned char i=1;i<=6;++i) g_hall_quests.push_back({{2,i},100,true});
    set_board_open(rt,true);
    set_board_open(rt,false);
    next_board_page(rt.now);
    g_hall_quests.front().listed=false;
    set_board_open(rt,true);
    if(g_board_hosts.size()!=2 || g_board_hosts.front()[1]!=5){
        puts("FAIL host 5 skipped after host 1 withdrew");return 1;
    }
    quest_forget(rt);
    int trials=0;
    for(unsigned char n=6;n<=19;++n){
        for(unsigned char lost=1;lost<=n;++lost){
            for(int timing=0;timing<2;++timing){
                rt.now=kQuestHeardFor+100;
                for(unsigned char i=n;i>0;--i) g_hall_quests.push_back({{2,i},rt.now,true});
                set_board_open(rt,true);
                set_board_open(rt,false);
                if(timing) next_board_page(rt.now);
                g_hall_quests[n-lost].last_heard_us=1;
                if(!timing) next_board_page(rt.now);
                for(unsigned char expected=5;expected<=n;){
                    if(expected==lost){++expected;continue;}
                    set_board_open(rt,true);
                    assert(!g_board_hosts.empty() && g_board_hosts.size()<=4);
                    for(auto mac:g_board_hosts){
                        if(expected==lost) ++expected;
                        assert(mac[1]==expected++);
                    }
                    set_board_open(rt,false);
                    next_board_page(rt.now);
                }
                set_board_open(rt,true);
                assert(g_board_hosts.front()[1]==(lost==1?2:1));
                quest_forget(rt);
                ++trials;
            }
        }
    }
    std::printf("PASS %d expiration scenarios\n",trials);
    rt.now=100;
    for(unsigned char i=1;i<=19;i++) g_hall_quests.push_back({{2,i},100,true});
    for(int i=0;i<4;i++) next_board_page(rt.now);
    set_board_open(rt,true);
    assert(g_board_hosts.size()==3 && g_board_hosts.front()[1]==17);
    set_board_open(rt,false);
    next_board_page(rt.now);
    set_board_open(rt,true);
    assert(g_board_hosts.front()[1]==1);
    quest_forget(rt);
    for(unsigned char i=1;i<=5;i++) g_hall_quests.push_back({{2,i},100,true});
    next_board_page(rt.now);
    set_board_open(rt,true);
    hall::Mac h{2,5};
    assert(g_board_hosts.size()==1 && g_board_hosts.front()==h);
    std::vector<std::uint8_t> d(218);
    d[4]=1; d[5]=2; d[6]=0x66; d[7]=5; d[9]=194; d[24]=1;
    std::copy(h.begin(),h.end(),d.begin()+27);
    std::copy(rt.local.begin(),rt.local.end(),d.begin()+14);
    assert(board_incoming(rt,h,d) && !rt.flags && !rt.targeted);
    std::vector<std::uint8_t> wire(8);
    wire[4]='B'; wire[5]=1;
    wire.insert(wire.end(),d.begin(),d.end());
    std::vector<std::uint8_t> query(24);
    query[4]=1;query[5]=1;query[6]=0x66;query[7]=5;
    std::copy(h.begin(),h.end(),query.begin()+14);
    auto ask=[&](){
        send_board(rt,h,query);
        return static_cast<std::uint16_t>(rt.sent[6]*256+rt.sent[7]);
    };
    g_board_serial=65535;
    auto old=ask();
    assert(old && ask()==old);
    auto deliver=[&](std::uint16_t tag){
        auto request=query;
        std::copy(rt.local.begin(),rt.local.end(),request.begin()+14);
        std::vector<std::uint8_t> envelope(8);
        envelope[4]='B';envelope[5]=1;envelope[6]=tag>>8;envelope[7]=tag&255;
        envelope.insert(envelope.end(),request.begin(),request.end());
        g_quest_hosting=true;
        receive(rt,h,envelope);
        Context poll{};
        on_board_poll(rt,poll);
        assert(poll.gpr[2]==20 && g_board_pending.empty());
        g_quest_hosting=false;
    };
    deliver(old);
    send_board(rt,h,d);
    auto delayed=rt.sent;
    assert(delayed[6]*256+delayed[7]==old);
    assert(std::equal(d.begin(),d.end(),delayed.begin()+8));
    set_board_open(rt,false);
    set_board_open(rt,true);
    receive(rt,h,wire);
    if(!g_board_pending.empty()){puts("FAIL old party reached reopened board before new query for same MAC");return 1;}
    std::vector<std::uint8_t> list(24);
    list[4]=1;list[5]=16;list[6]=0x66;list[7]=1;
    std::fill_n(list.begin()+14,6,255);
    send_board(rt,h,list);
    auto listing=rt.sent;
    listing.resize(8+119);
    auto body=listing.begin()+8;
    body[4]=1; body[5]=16; body[6]=0x66; body[7]=2; body[9]=95;
    std::copy(rt.local.begin(),rt.local.end(),body+14);
    std::copy(h.begin(),h.end(),body+26);
    listing[7]^=4;
    receive(rt,h,listing);
    assert(g_board_pending.empty());
    listing[7]^=4;
    receive(rt,h,listing);
    assert(g_board_pending.size()==1);
    g_board_pending.clear();
    receive(rt,h,wire);
    assert(g_board_pending.empty()); // list is not a request for details
    auto current=ask();
    assert(current!=old);
    receive(rt,h,delayed);
    assert(g_board_pending.empty());
    deliver(current);
    send_board(rt,h,d);
    receive(rt,h,rt.sent);
    assert(g_board_pending.size()==1);
    g_board_pending.clear();
    puts("PASS same MAC reopen, delayed tagged party, list/detail isolation, wrap and fresh echo");
    for(int i=0;i<40;++i) receive(rt,h,wire);
    std::printf("pending after 40 retries: %zu\n",g_board_pending.size());
    assert(g_board_pending.size()==1);
    wire.back()^=1;
    receive(rt,h,wire);
    assert(g_board_pending.size()==2);
    const auto start=rt.now;
    rt.now+=999999;
    receive(rt,h,wire);
    assert(g_board_pending.size()==2 && g_board_pending.back().time==start);
    rt.now+=2;
    receive(rt,h,wire);
    assert(g_board_pending.size()==1 && g_board_pending.front().time==rt.now);
    hall::Mac other{2,3};
    g_board_pending.push_back({other,rt.now,d});
    withdraw(h);
    assert(!board_incoming(rt,h,d));
    g_hall_quests.back().listed=true;
    if(g_board_pending.size()!=1 || g_board_pending.front().source!=other){
        puts("FAIL previous quest still queued after repost");return 1;
    }
    receive(rt,h,wire);
    assert(g_board_pending.size()==1);
    assert(ask()!=current);
    receive(rt,h,wire);
    assert(g_board_pending.size()==2);
    g_board_pending.clear();
    rt.now=start;
    rt.now+=kQuestHeardFor;
    assert(board_incoming(rt,h,d));
    ++rt.now;
    if(board_incoming(rt,h,d)){puts("FAIL expired host accepted before sweep");return 1;}
    g_board_pending.push_back({h,rt.now,d});
    set_board_open(rt,false);
    assert(g_board_pending.empty() && !board_incoming(rt,h,d));
    for(auto &q:g_hall_quests) if(q.host!=h) q.last_heard_us=rt.now;
    set_board_open(rt,true);
    assert(g_board_hosts.size()==4 && !board_incoming(rt,h,d));
    g_quest_join_pending=g_quest_in_party=g_quest_has_target=true;
    quest_state_changed(rt);
    on_board_join_result(rt,ctx);
    assert(!rt.flags && !rt.targeted && !g_quest_join_pending);
    g_quest_target=h;
    g_quest_target_since_us=rt.now;
    g_quest_join_pending=g_quest_in_party=g_quest_has_target=true;
    quest_state_changed(rt);
    confirm(rt,other);
    assert(!g_quest_departing && g_quest_join_pending);
    confirm(rt,h);
    confirm(rt,h);
    assert(g_quest_departing && rt.targeted);
    rt.status=1;
    on_board_join_result(rt,ctx);
    if(!rt.targeted || rt.flags!=Runtime::kAdhocHubInParty){
        puts("FAIL late join failure released guest after 67/03");return 1;
    }
    assert(!g_quest_join_pending);
    puts("PASS matching 67/03 protects guest from late join failure");
    rt.now+=kSeatWaitFor+1;
    tick(rt);
    if(!rt.targeted){puts("FAIL seat lost during departure"); return 1;}
    rt.present=false;
    tick(rt);
    assert(!rt.targeted && !rt.flags && !g_quest_departing && !g_quest_join_pending);
    rt.present=true;
    g_quest_join_pending=g_quest_in_party=g_quest_has_target=true;
    quest_state_changed(rt);
    g_hall_quests={{h,rt.now,true}};
    tick(rt);
    assert(!rt.targeted && !rt.flags && !g_quest_join_pending);
    g_hall_quests.clear();
    g_quest_join_pending=g_quest_in_party=g_quest_has_target=true;
    quest_state_changed(rt);
    g_quest_departing=false;
    tick(rt);
    assert(!rt.targeted && !rt.flags && !g_quest_join_pending);
    g_quest_hosting=g_quest_departing=true;
    quest_state_changed(rt);
    quest_forget(rt);
    quest_forget(rt);
    assert(!rt.flags && !rt.targeted && !g_quest_departing && !g_board_open && !g_board_after && !g_board_last_shown);
    puts("PASS expiry, page shrink, close, join failure, return flags");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    Path(tmp,"board.cpp").write_text(code,encoding="utf-8")
    cl=shutil.which("cl")
    cmd=[cl,"/nologo","/EHsc","/std:c++20","/I"+str(root),"board.cpp"] if cl else ["g++","-std=c++20","-I"+str(root),"board.cpp","-o","board"]
    subprocess.run(cmd,cwd=tmp,check=True)
    subprocess.run([str(Path(tmp,"board.exe" if cl else "board"))],cwd=tmp,check=True)
