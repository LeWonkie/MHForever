"""Regression harness for Skadi92/MHForever hub-research e6b77ef. Pass the checkout root."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

host = (Path(sys.argv[1]) / "games/mhfu/host/main.cpp").read_text(encoding="utf-8")
def extract(start, end):
    pos = host.index(start)
    return host[pos:host.index(end, pos)]
def departure(stage):
    start = host.index("case FigurantStage::" + stage + ":")
    pos = host.index("Context call = ctx;", start)
    return host[pos:host.index("hub_log(", pos)]

code = r"""
#include <array>
#include <vector>
#include <map>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
namespace hall {struct Mac{};struct Gift{};struct Card{};}
""" + extract("enum class FigurantStage", "// Figurants beyond") + r"""
struct Context { unsigned gpr[32]{}; };
namespace psprecomp {
struct GuestMemory {
    std::map<unsigned,unsigned> values;
    unsigned load32(unsigned a) { return values[a]; }
    void store32(unsigned a,unsigned v) {values[a]=v;}
};
}
constexpr unsigned slots=0x100c, kFigurantSlot=5, bay=slots+20, queue=0x2000;
constexpr unsigned player=0x3000;
namespace region {
constexpr unsigned leave=1, drop=2;
constexpr auto mh_lobby_player_leave=&leave, mh_player_delete=&drop;
}
std::vector<Figurant> g_figurants;
std::array<bool,19> g_pool_used{};
int g_bay_owner=-1;
bool g_hall_hub=true;
#define hub_log(...) ((void)0)
struct Runtime {
    psprecomp::GuestMemory m;
    int deletions=0;
    bool deferred=false;
    auto& memory() {return m;}
    void call(Context& c,unsigned fn) {
        if (fn==region::leave && deferred) return;
        const unsigned addr=slots+c.gpr[5]*4;
        if (m.load32(addr)!=player) std::abort();
        ++deletions;
        m.store32(addr,0);
    }
};
""" + extract("void on_players_deleting(", "// The figurant's name label") + r"""
void simulate(Runtime& rt,Context& ctx,Figurant& f) {
    if (f.stage==FigurantStage::Loading) {
""" + departure("Loading") + r"""
    } else {
        rt.m.store32(bay,f.player);
""" + departure("Live") + r"""
    }
}
int main() {
    int errors=0;
    Context ctx;
    ctx.gpr[4]=slots-12;
    for (auto stage:{FigurantStage::Live,FigurantStage::Loading}) {
        for(int mode=0;mode<4;++mode) {
            Runtime rt;
            rt.deferred=mode!=0;
            g_figurants.emplace_back();
            auto& f=g_figurants.back();
            f.player=player;
            f.stage=stage;
            if(stage==FigurantStage::Loading) rt.m.store32(bay,player);
            if(mode!=3) simulate(rt,ctx,f);
            if(mode==2) { // lobby processes the delayed leave before teardown
                Context pending;
                pending.gpr[5]=5;
                rt.call(pending,region::drop);
            }
            on_players_deleting(rt,ctx);
            on_players_deleting(rt,ctx); // repeated cleanup
            // The game's own slot pass follows the host hook.
            for(unsigned i=0;i<6;++i) {
                if(rt.m.load32(slots+4*i)) {
                    Context native;
                    native.gpr[5]=i;
                    rt.call(native,region::drop);
                }
            }
            const bool ok=rt.deletions==1 && g_figurants.empty() && g_bay_owner==-1;
            std::printf("%s %s %s deletions=%d\n",ok?"PASS":"FAIL",
                        stage==FigurantStage::Live?"Live":"Loading",
                        std::array{"immediate","pending","processed","no-leave"}[mode],rt.deletions);
            errors+=!ok;
        }
    }
    return errors?1:0;
}
"""
with tempfile.TemporaryDirectory() as tmp:
    Path(tmp,"probe.cpp").write_text("#include <cstdlib>\n"+code,encoding="utf-8")
    cl = shutil.which("cl")
    cmd = [cl,"/nologo","/EHsc","/std:c++20","probe.cpp"] if cl else [
        "g++","-std=c++20","-fsanitize=address,undefined","-no-pie","probe.cpp","-o","probe"]
    subprocess.run(cmd,cwd=tmp,check=True)
    subprocess.run([str(Path(tmp,"probe.exe" if cl else "probe"))],cwd=tmp,check=True)
