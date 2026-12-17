"""Exercise the actual motion hook against PSPRecomp RAM without launching the game."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

psp = Path(sys.argv[1] if len(sys.argv) > 1 else ".").resolve() / "third_party/psprecomp"
host = Path("games/mhfu/host/main.cpp").read_text(encoding="utf-8")


def section(start, end):
    pos = host.index(start)
    return host[pos:host.index(end, pos)]


code = r"""
#include "psprecomp/guest_memory.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdio>
namespace psprecomp {
std::int32_t runtime_thread_uid() noexcept { return 0; }
const char *runtime_thread_name() noexcept { return "test"; }
std::uint32_t runtime_dispatch_pc() noexcept { return 0; }
}
namespace hall {
using Mac = std::array<std::uint8_t, 6>;
struct Gift {};
struct Card {};
}
namespace region {
unsigned moved=1;
auto mh_lobby_remote_moved=&moved;
}
struct Context { unsigned gpr[32]{}; };
struct Runtime {
    psprecomp::GuestMemory ram;
    unsigned calls=0;
    auto &memory() { return ram; }
    void call(Context &ctx, unsigned id) {
        assert(id==1 && ctx.gpr[4] && ctx.gpr[5]);
        ++calls;
    }
};
""" + section("constexpr std::uint8_t kMessageAppearance", "// Figurants beyond") + section("bool valid_figurant_update(", "void on_hub_message(") + r"""
unsigned figurant_entry(const Figurant &f) { return 0x08800000 + 256*f.index; }
""" + section("void store_float(", "// Slot 5's model memory") + section("void show_figurant(", "// Each frame (PlayerManager::draw)") + r"""
int main() {
    std::array<std::uint8_t,8+kAppearancePayload> packet{};
    packet[5]=1;
    for (unsigned length=0; length<=packet.size(); ++length) {
        const auto bytes=std::span(packet).first(length);
        packet[4]=kMessageAppearance;
        assert(valid_figurant_update(bytes)==(length==packet.size()));
        packet[4]=kMessagePosition;
        assert(valid_figurant_update(bytes)==(length>=24));
    }
    packet[5]=2;
    assert(!valid_figurant_update(packet));
    puts("PASS appearance bounds, legacy and current positions, unknown version");
    Runtime rt;
    Context ctx;
    std::array<Figurant,19> group{};
    auto &m=rt.memory();
    for (unsigned i=0; i<group.size(); ++i) {
        auto &f=group[i];
        f.index=i;
        f.player=0x08900000+i*0x2000;
        f.x=100.25f+i;
        f.y=-2;
        f.z=-13.5f;
        f.heading=0xFEDC;
        f.action_group=3;
        f.action_sub=8;
        f.run_flag=1;
        f.fresh_position=true;
        const auto msg=figurant_entry(f)+0xD0;
        for (unsigned b=0;b<34;++b) m.store8(msg-1+b,0xCC);
        m.store32(f.player+4,7);
        show_figurant(rt,ctx,f);
        assert(f.placed && !f.fresh_position && m.load32(f.player+4)==3);
        assert(m.load8(f.player+0x230)==255 && load_float(m,f.player+0x214)==f.y);
        assert(m.load8(msg-1)==0xCC && m.load8(msg+32)==0xCC);
        std::array<unsigned char,32> expected{},actual{};
        std::memcpy(expected.data()+12,&f.x,4);
        std::memcpy(expected.data()+16,&f.z,4);
        expected[20]=0xDC;
        expected[21]=0xFE;
        expected[23]=3;
        expected[24]=8;
        expected[25]=1;
        m.copy_out(msg,actual);
        assert(actual==expected);
        store_float(m,f.player+0x200,2000);
        show_figurant(rt,ctx,f);
        assert(load_float(m,f.player+0x200)==f.x);
    }
    assert(rt.calls==19);
    constexpr unsigned frames=40000;
    for (unsigned n:{4,7,19}) {
        std::array<double,7> times{};
        for (auto &time:times) {
            rt.calls=0;
            const auto start=std::chrono::steady_clock::now();
            for (unsigned frame=0;frame<frames;++frame) {
                for (unsigned i=0;i<n;++i) {
                    group[i].fresh_position=frame%4==0;
                    show_figurant(rt,ctx,group[i]);
                }
            }
            time=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count()/frames;
            assert(rt.calls==n*frames/4);
        }
        std::sort(times.begin(),times.end());
        std::printf("PASS %u remote hunters, median %.1f ns/frame, %u callbacks\n",n,times[3],rt.calls);
    }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    Path(tmp, "motion.cpp").write_text(code, encoding="utf-8")
    files = ["motion.cpp", str(psp / "src/guest_memory.cpp")]
    if shutil.which("cl"):
        cmd = ["cl", "/nologo", "/O2", "/EHsc", "/std:c++20", "/I"+str(psp / "include"), *files]
    else:
        cmd = ["g++", "-O2", "-std=c++20", "-I"+str(psp / "include"), *files, "-o", "motion"]
    subprocess.run(cmd, cwd=tmp, check=True)
    subprocess.run([str(Path(tmp, "motion.exe" if sys.platform=="win32" else "motion"))], cwd=tmp, check=True)
