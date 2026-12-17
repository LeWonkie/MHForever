"""Compile the EU HUD and roster against bounded guest RAM, without game assets."""
from pathlib import Path
import tempfile, subprocess, shutil
root = Path("games/mhfu/host").resolve()
s = (root / "main.cpp").read_text(encoding="utf-8")
def section(a,b):
    start=s.index(a)
    return s[start:s.index(b,start)]
code=r"""
#include "hall_roster.hpp"
#include <cassert>
#include <cstdlib>
void hub_log(const char*,...){}
#include <cstdio>
#include <span>
#include <vector>
#include <string>
struct Context { unsigned gpr[32]{}; };
namespace region {
unsigned local=32, table=64, font=80, print=90, row=91;
unsigned *mh_pad_pressed=nullptr;
auto mh_member_list_row=&row;
auto mh_hall_local_mac=&local,mh_peer_table_ptr=&table,mh_font_ptr=&font,mh_font_print_at=&print;
}
struct Runtime {
    std::array<unsigned char,32768> ram{};
    unsigned mac_reads=0;
    unsigned now=100, printed=0, peer_table=256;
    std::vector<unsigned> rows;
    unsigned load16(unsigned p){return p==2048+0x30?400:p==2048+0x34?12:16;}
    void store8(unsigned p,unsigned v){ram.at(p)=v;}
    void store32(unsigned p,unsigned v){assert(p==64);peer_table=v;}
    Runtime &memory(){return *this;}
    unsigned now_us(){return now;}
    bool contains(unsigned p,unsigned n){return p<=ram.size() && n<=ram.size()-p;}
    unsigned load32(unsigned p){if(p==4096+0x528)return 0;assert(p==64 || p==80);return p==64?peer_table:1;}
    unsigned char load8(unsigned p){return ram.at(p);}
    void copy_out(unsigned p,std::span<unsigned char> d){
        if(p==32) ++mac_reads;
        assert(contains(p,d.size()));std::copy_n(ram.begin()+p,d.size(),d.begin());
    }
    void copy_in(unsigned p,std::span<const unsigned char> d){
        if(p==32) ++mac_reads;
        assert(contains(p,d.size()));std::copy(d.begin(),d.end(),ram.begin()+p);
    }
    void call(Context &c,unsigned id){
        if(id==91){assert(peer_table==20000 && !ram.at(peer_table+0xEE3));rows.push_back(ram.at(peer_table+0x57C+5));return;}
        assert(id==90 && c.gpr[4]==1 && c.gpr[5]==352 && c.gpr[6]==16);
        printed=c.gpr[7];
    }
    std::string text(unsigned p){return reinterpret_cast<const char*>(ram.data()+p);}
};
namespace psprecomp {using GuestMemory=Runtime;}
bool g_hall_hub=true,g_quest_hosting=false,g_quest_departing=false;
bool hub_in_lobby(Runtime&){return true;}
constexpr unsigned kMaxFigurants=19, kQuestHeardFor=6000000;
std::array<bool,19> g_pool_used{};
enum class FigurantStage {Live,Loading,Leaving};
struct Figurant {hall::Mac mac;unsigned index,player;FigurantStage stage;unsigned char quest_type=0,quest_be=0,quest_bf=0;};
std::vector<Figurant> g_figurants;
unsigned figurant_entry(const Figurant &f){return 8192+256*f.index;}
""" + section("struct HallQuest {","std::vector<std::uint8_t> g_quest_posted") + section("constexpr std::uint32_t kPeerCount =", "using Gift = hall::Gift;") + section("void player_info_begin(", "// The label loop") + r"""
int main(){
    Runtime rt;
    Context ctx;
    g_hall_hud=16384;
    g_member_table=20000;
    ctx.gpr[19]=4096;
    ctx.gpr[29]=2048;
    auto mac=[](unsigned n){return hall::Mac{2,0,0,0,0,static_cast<unsigned char>(n)};};
    const auto self=256+kPeerEntries, peer=self+kPeerEntrySize;
    rt.copy_in(32,mac(0)); rt.copy_in(self,mac(0));rt.copy_in(peer,mac(1));
    rt.ram[256+kPeerCount]=1;
    auto population=[&](unsigned n){
        rt.printed=0;
        on_members_done(rt,ctx);
        assert(rt.printed==g_hall_hud && rt.text(rt.printed)==std::to_string(n)+"/20");
    };
    population(1);
    for(unsigned i=0;i<19;++i){
        g_figurants.push_back({mac(i+1),i,100+i,FigurantStage::Live});
        rt.copy_in(figurant_entry(g_figurants.back()),mac(i+1));
        g_pool_used[i]=true;
        population(i+2);
    }
    rt.ram[256+kPeerCount]=2;
    population(20); // native peer 1 also still has an extra model
    auto check_rows=[&](unsigned natives){
        rt.ram[256+kPeerCount]=natives;
        rt.rows.clear();
        ctx.gpr[6]=ctx.gpr[18]=natives;
        ctx.gpr[19]=4096;ctx.gpr[29]=2048;
        on_member_rows(rt,ctx);
        on_members_done(rt,ctx);
        assert(rt.peer_table==256);
        if(ctx.gpr[6]!=20 || rt.rows.size()!=20-natives) return false;
        for(unsigned i=0;i<rt.rows.size();++i)
            if(rt.rows[i]!=i+natives)return false;
        return true;
    };
    rt.copy_in(peer+kPeerEntrySize,mac(2));
    rt.copy_in(peer+2*kPeerEntrySize,mac(3));
    for(auto count:{1,2,3,4,3,2,1,2}){
        if(!check_rows(count)){
            std::printf("FAIL native=%d frame=%u extras=%zu, counter 20/20\n",count,ctx.gpr[6],rt.rows.size());return 1;
        }
    }
    puts("PASS native handover and reverse, frame and drawn rows agree at 20");
    rt.mac_reads=0;
    assert(check_rows(2));
    std::printf("Roster reads per frame and draw: %u\n",rt.mac_reads);
    assert(rt.mac_reads==2);
    g_member_table=0;
    ctx.gpr[6]=2;
    rt.rows.clear();
    on_member_rows(rt,ctx);
    on_members_done(rt,ctx);
    assert(ctx.gpr[6]==2 && rt.rows.empty() && rt.peer_table==256);
    g_member_table=20000;
    ctx.gpr[4]=4096;
    g_peer_shadow=26000;
    rt.ram[256+kPeerCount]=0;
    on_player_info_update(rt,ctx);
    assert(rt.peer_table==256 && !g_peer_table_saved);
    rt.ram[256+kPeerCount]=2;
    on_player_info_draw(rt,ctx);
    assert(rt.peer_table==g_peer_shadow && g_peer_table_saved==256);
    assert(rt.ram[g_peer_shadow+kPeerCount]==4);
    on_player_info_end(rt,ctx);
    assert(rt.peer_table==256 && !g_peer_table_saved);
    on_player_info_update(rt,ctx);
    rt.peer_table=0; // native teardown while the menu is open
    on_player_info_end(rt,ctx);
    assert(!rt.peer_table && !g_peer_table_saved);
    rt.peer_table=256;
    g_peer_shadow=32760;
    on_player_info_draw(rt,ctx);
    assert(rt.peer_table==256 && !g_peer_table_saved);
    puts("PASS empty roster, menu restore, teardown and truncated shadow");
    rt.peer_table=32760;
    rt.rows.clear();
    rt.printed=0;
    on_members_done(rt,ctx);
    assert(rt.rows.empty() && !rt.printed && rt.peer_table==32760);
    rt.peer_table=256;
    g_figurants.back().stage=FigurantStage::Leaving;
    population(19);
    g_figurants.back().stage=FigurantStage::Loading;
    population(19);
    g_figurants.back().stage=FigurantStage::Live;
    population(20);
    const unsigned extra=figurant_entry(g_figurants.back());
    for(unsigned entry:{self,peer,extra}) rt.ram[entry+8]='H';
    const auto original=rt.ram;
    auto label=[&](unsigned player,unsigned entry,bool marked){
        ctx.gpr[17]=player;ctx.gpr[19]=entry+8;
        on_label_name_ready(rt,ctx);
        if(marked) assert(rt.text(ctx.gpr[19])=="* H");
        else assert(ctx.gpr[19]==entry+8);
        return ctx.gpr[19];
    };
    g_hall_quests={{mac(1),100,true},{mac(19),100,true}};
    g_quest_hosting=true;
    const auto a=label(1,self,true),b=label(2,peer,true),c=label(118,extra,true);
    assert(a!=b && b!=c && a!=c);
    assert(std::equal(original.begin(),original.begin()+g_hall_hud,rt.ram.begin()));
    assert(std::equal(original.begin()+g_hall_hud+kHallHudBytes,original.end(),rt.ram.begin()+g_hall_hud+kHallHudBytes));
    g_quest_departing=true;
    label(1,self,false);
    g_hall_quests.front().listed=false;
    label(2,peer,false);
    rt.now+=kQuestHeardFor;
    label(118,extra,true);
    ++rt.now;
    label(118,extra,false);
    rt.now=100;
    g_pool_used[18]=false;
    label(118,extra,false);
    g_pool_used[18]=true;
    std::fill_n(rt.ram.begin()+extra+8,18,'X');
    label(118,extra,false);
    rt.ram[extra+25]=0;
    ctx.gpr[19]=4096;
    g_hall_hub=false;
    rt.printed=0;
    on_members_done(rt,ctx);
    assert(!rt.printed);
    label(118,extra,false);
    g_hall_hub=true;
    g_hall_hud=32767;
    label(118,extra,false);
    ctx.gpr[19]=4096;
    on_members_done(rt,ctx);
    assert(!rt.printed);
    puts("PASS population 1..20, duplicate MAC, transitions, host labels, expiry, bounds and classic mode");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    Path(tmp,"hud.cpp").write_text(code,encoding="utf-8")
    cl=shutil.which("cl")
    cmd=[cl,"/nologo","/EHsc","/std:c++20","/I"+str(root),"hud.cpp"] if cl else ["g++","-std=c++20","-I"+str(root),"hud.cpp","-o","hud"]
    subprocess.run(cmd,cwd=tmp,check=True)
    subprocess.run([str(Path(tmp,"hud.exe" if cl else "hud"))],cwd=tmp,check=True)
