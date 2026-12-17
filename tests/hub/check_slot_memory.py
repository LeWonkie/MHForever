"""Compile the MHForever host mapping routines with a bounded RAM double. Python 3.11+, GCC."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

host = (Path(sys.argv[1]) / "games/mhfu/host/main.cpp").read_text(encoding="utf-8")
names = ["kObjMapEntries","kObjResourceAddresses","kObjResourceSizes","kObjResourceStates",
         "kObjResourceFiles","kModelPieces","kStagingSlot","kStagingBlockSize","kFigurantSlot",
         "kPlayerFixVramSize","kMaxFigurants"]
def function(name):
    start=host.index(name+"(psprecomp::GuestMemory &m")
    return host[host.rindex("\n",0,start)+1:host.index("\n}",start)+2]

code = r"""
#include <cstdint>
#include <cstring>
#include <array>
#include <cstdio>
#include <vector>
#include <cassert>
namespace region { constexpr unsigned ptr=16; constexpr auto mh_obj_manager=&ptr; }
namespace psprecomp {
struct GuestMemory {
    std::vector<std::uint8_t> data = std::vector<std::uint8_t>(12*1024*1024);
    bool contains(unsigned a,unsigned n) const {return a<=data.size() && n<=data.size()-a;}
    unsigned load8(unsigned a) {return data.at(a);}
    unsigned load32(unsigned a) {
        assert(contains(a,4));
        unsigned v;
        std::memcpy(&v,data.data()+a,4);
        return v;
    }
    void store8(unsigned a,unsigned v) {data.at(a)=v;}
    void store16(unsigned a,unsigned v) {assert(contains(a,2)); std::memcpy(data.data()+a,&v,2);}
    void store32(unsigned a,unsigned v) {assert(contains(a,4)); std::memcpy(data.data()+a,&v,4);}
};
}
std::array<bool, 20> g_pool_used{};
int g_bay_owner=-1;
unsigned g_figurant_models=0x100000,g_figurant_vram=0x600000,g_extra_fix_vram=0xa00000,g_bay_vram=0;
""" + "\n".join(next(line for line in host.splitlines() if " "+n+" =" in line and "constexpr" in line)
               for n in names) + "\n" + function("map_slot_memory") + "\n" + function("point_bay") + r"""
int main() {
    psprecomp::GuestMemory m;
    constexpr unsigned obj=0x1000, source=obj+kObjMapEntries;
    m.store32(region::ptr,obj);
    constexpr unsigned sizes[]={0x8000,0x2800,0x4800,0x7800,0x5800,0x5800,0x5800,0x2000};
    for(unsigned i=0;i<8;i++){
        m.store8(source+i*8,1);
        m.store32(source+i*8+4,sizes[i]);
    }
    auto verify=[&](unsigned index) {
        bool ok=point_bay(m,index);
        assert(ok);
        unsigned cursor=g_figurant_models+index*kStagingBlockSize;
        for(unsigned i=0;i<8;i++){
            const unsigned entry=40+i;
            assert(m.load32(obj+kObjResourceAddresses+entry*4)==cursor);
            assert(m.load32(obj+kObjResourceSizes+entry*4)==sizes[i]);
            assert(m.load8(obj+kObjResourceStates+entry)==0);
            assert((m.load32(obj+kObjResourceFiles+entry*2)&65535)==65535);
            cursor+=sizes[i];
        }
        assert(cursor==g_figurant_models+index*kStagingBlockSize+0x29000);
        assert(g_bay_vram==g_figurant_vram+index*kPlayerFixVramSize);
    };
    g_pool_used.fill(true);
    verify(0);
    m.store32(g_figurant_models,0xabc);
    m.store8(obj+kObjResourceStates+47,3);
    m.store16(obj+kObjResourceFiles+94,7);
    verify(kMaxFigurants-1);
    assert(m.load32(g_figurant_models)==0xabc);
    auto reject=[&](unsigned index) {
        auto before=m.data;
        unsigned vram=g_bay_vram;
        if(point_bay(m,index) || before!=m.data || g_bay_vram!=vram){
            std::puts("FAIL invalid mapping accepted or changed state");
            std::exit(1);
        }
    };
    g_pool_used[1]=false;
    reject(1);
    g_pool_used[1]=true;
    g_bay_owner=0;
    reject(1);
    g_bay_owner=-1;
    verify(1);
    m.store8(source+56,0);
    reject(1);
    m.store8(source+56,1);
    for(unsigned size:{0u,0x9001u,0xffffffffu}){
        m.store32(source+60,size);
        reject(1);
    }
    m.store32(source+60,0x9000);
    assert(point_bay(m,1));
    reject(kMaxFigurants);
    g_figurant_vram=0xffff0000;
    reject(0);
    std::printf("PASS slot 5 reuse, exact fit, atomic rejection, capacity %u\n",kMaxFigurants);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    Path(tmp,"probe.cpp").write_text("#include <cstdlib>\n"+code,encoding="utf-8")
    cl = shutil.which("cl")
    cmd = [cl,"/nologo","/EHsc","/std:c++20","probe.cpp"] if cl else [
        "g++","-std=c++20","-fsanitize=address,undefined","-no-pie","probe.cpp","-o","probe"]
    subprocess.run(cmd,cwd=tmp,check=True)
    subprocess.run([str(Path(tmp,"probe.exe" if cl else "probe"))],cwd=tmp,check=True)
