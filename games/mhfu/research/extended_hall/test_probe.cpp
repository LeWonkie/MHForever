#include "model_pool.hpp"
#include "slot_trace.hpp"

#include <cstdlib>
#include <limits>
#include <map>

namespace {
using namespace hall_lab;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "failure at %d\n", __LINE__); std::abort(); } } while (false)

struct Memory {
    std::map<Word, Word> data;
    bool contains(Word p, Word n) const { return p >= 0x08800000 && p <= 0x0a000000 - n; }
    Word load32(Word p) const { return data.at(p); }
    std::uint8_t load8(Word p) const { return static_cast<std::uint8_t>(data.at(p)); }
};
struct Runtime {
    struct Program { const char *name; } program{"eu_ovl_lobby_task"};
    Memory mem;
    std::uint64_t clock{};
    const Memory &memory() const { return mem; }
    const Program *active_overlay_at(Word pc) const { CHECK(pc == 0x09a5f240); return &program; }
    auto now_us() const { return clock; }
};

void trace_test() {
    Runtime rt;
    constexpr Word sys = 0x089cc438, manager = 0x09a4f0c4, table = 0x0880200c;
    auto &data = rt.mem.data;
    constexpr Word obj = 0x090b3400, global = 0x08a62c5c;
    data[global] = 0;
    CHECK(!read_models(rt.mem));
    data[global] = 0xfffffffc;
    CHECK(!read_models(rt.mem));
    data[global] = obj+1;
    CHECK(!read_models(rt.mem));
    data[global] = obj;
    data[obj+0x80234] = 0x6a000;
    for (Word i = 0; i < 48; ++i) {
        data[obj+0x80258+4*i] = 0;
        data[obj+0x803d8+i] = 0;
    }
    Observer model_changes;
    Slots snapshot{};
    for (Word i = 0; i < 48; ++i) {
        data[obj+0x80258+4*i] = 1;
        data[obj+0x803d8+i] = i%4+1;
        snapshot.models = read_models(rt.mem);
        CHECK(snapshot.models && snapshot.models->reserved == 0x6a000);
        const auto &m = *snapshot.models;
        CHECK(m.referenced[i/8] == (1u << (i%8)));
        CHECK(m.pending[i/8] == (m.referenced[i/8] & 0x33));
        CHECK(m.ready[i/8] == (m.referenced[i/8] & 0x44));
        CHECK(m.other[i/8] == (m.referenced[i/8] & 0x88));
        CHECK(model_changes.update(Area::Lobby,snapshot));
        CHECK(!model_changes.update(Area::Lobby,snapshot));
        data[obj+0x80258+4*i] = 0;
        data[obj+0x803d8+i] = 0;
    }
    data[sys] = 0x08801000;
    data[manager] = table - 12;
    data[0x08801028] = 0;
    for (Word i = 0; i < 6; ++i) data[0x08801030 + 140*i] = 0;
    for (Word i = 0; i < 12; ++i) data[table + i*4] = 0;
    Observer observer;
    unsigned polls = 0;
    std::function<void()> poll = [&] { ++polls; };
    attach_trace(poll, rt, sys, manager, 0x09a5f200);
    auto tick = [&](Area area = Area::Lobby) {
        rt.clock += 16000;
        const auto before = data;
        poll();
        CHECK(before == data);
        const auto frame = read_slots(rt.mem, sys, manager);
        CHECK(frame);
        return observer.update(area, *frame);
    };
    for (Word i = 0; i < 4; ++i) {
        data[table + i*4] = 0x08810000 + 0x10000*i;
        data[data[table + i*4] + 0x1e4] = i;
        const auto c = tick();
        CHECK(c && c->occupied == (2u << i) - 1 && c->appeared == (i ? 1u << i : 0));
        CHECK(!tick());
    }
    data[table + 12] = 0;
    CHECK(tick()->cleared == 8);
    data[table + 16] = data[table];
    CHECK(tick()->aliases == 17);
    CHECK(read_slots(rt.mem, sys, manager)->id_mismatch == 16);
    data[0x088701e4] = 4;
    data[table + 16] = 0x08870000;
    CHECK(tick()->replaced == 16);
    rt.program.name = "eu_ovl_game_task";
    CHECK(tick(Area::Quest)->baseline);
    rt.program.name = "eu_ovl_lobby_task";
    CHECK(tick()->baseline);
    CHECK(polls == 13);
    for (Word mask = 0; mask < 64; ++mask) {
        for (Word i = 0; i < 6; ++i)
            data[0x08801030 + 140*i] = (mask & (1u << i)) ? 1 : 0;
        const auto change = tick();
        CHECK(bool(change) == (mask != 0));
        CHECK(read_slots(rt.mem, sys, manager)->presence == mask);
        CHECK(!tick());
    }
    data[sys] = 0x09fffd14; // final byte just outside guest RAM
    CHECK(!read_slots(rt.mem, sys, manager));
    data[sys] = 0x08801000;
    data[table + 24 + 5*4] = 2;
    CHECK(tick() && read_slots(rt.mem, sys, manager)->loading == 32);
    data[table + 20] = 0x09fffffc;
    CHECK(tick() && read_slots(rt.mem, sys, manager)->unreadable == 32);
    data[manager] = 0xfffffffcu;
    CHECK(!read_slots(rt.mem, sys, manager));
    rt.clock += 16000;
    poll();
}

Member player(Word i) { return {{2,0,0,0,0,static_cast<std::uint8_t>(i)}, 100+i, i}; }
void resources(const Draw &camera, Word count) {
    Scene scene(17,count);
    std::array<Member,4> native{player(1),player(2),player(3),player(4)};
    auto update = [&](Member m, Word sequence, Word revision) {
        const Sample s{17,m.incarnation,sequence,{{1000000+sequence*100,1000000,1000000},0,1,revision}};
        CHECK(scene.receive(m.mac,m.link_id,encode(s)));
    };
    for (Word i = 1; i <= count; ++i) {
        CHECK(scene.admit(player(i),true));
        update(player(i),1,1);
    }
    ModelPool pool;
    pool.sync(scene,native,true);
    CHECK(pool.size() == count-4 && pool.allocated_bytes() == 0);
    std::array<std::vector<std::uint8_t>,7> storage;
    Parts parts;
    auto fill = [&](Word id) {
        for (std::size_t p = 0; p < parts.size(); ++p) {
            storage[p].assign(ModelPool::capacity(p)+1,static_cast<std::uint8_t>(id*8+p));
            parts[p] = Bytes(storage[p]).first(ModelPool::capacity(p));
        }
    };
    fill(1);
    CHECK(!pool.stage({17,player(1),1},parts));
    for (Word i = 5; i <= count; ++i) {
        fill(i);
        CHECK(pool.stage({17,player(i),1},parts));
    }
    CHECK(pool.allocated_bytes() == (count-4)*0x1a800u);
    if (count == 4) return;
    fill(0);
    const ModelKey original{17,player(5),1};
    for (std::size_t p = 0; p < parts.size(); ++p) {
        auto bad = parts;
        bad[p] = storage[p];
        CHECK(!pool.stage(original,bad));
        bad[p] = {};
        CHECK(!pool.stage(original,bad));
    }
    auto verify = [&](const Draw &ref, Word expected, Word sequence) {
        Word seen = 0;
        pool.visit(ref,[&](ModelKey key,const Rig &rig,const Parts &views) {
            const Word id = key.owner.incarnation;
            CHECK(id >= 5 && id <= count && !(seen & (1u << id)));
            seen |= 1u << id;
            if (id == 5) CHECK(std::abs(rig[0][0]-(240.f+sequence*4.8f)) < .01f);
            for (std::size_t p = 0; p < views.size(); ++p) {
                CHECK(views[p].size() == ModelPool::capacity(p));
                CHECK(std::all_of(views[p].begin(),views[p].end(),
                                  [&](auto b) { return b == id*8+p; }));
            }
        });
        CHECK(seen == expected);
    };
    const Word all = (2u << count)-32;
    verify(camera,all,1);
    auto invalid = camera;
    invalid.clear = true;
    verify(invalid,0,1);
    update(player(5),2,1);
    pool.sync(scene,native,true);
    verify(camera,all,2);
    update(player(5),3,2);
    pool.sync(scene,native,true);
    verify(camera,all-32,3);
    fill(5);
    CHECK(!pool.stage(original,parts));
    CHECK(!pool.stage({18,player(5),2},parts));
    CHECK(pool.stage({17,player(5),2},parts));
    verify(camera,all,3);
    native[3] = player(5);
    pool.sync(scene,native,true);
    CHECK(!pool.stage({17,player(5),2},parts));
    verify(camera,all-32,3);
    native[3] = player(4);
    pool.sync(scene,native,true);
    CHECK(pool.stage({17,player(5),2},parts));
    pool.sync(scene,native,false);
    CHECK(!pool.size() && !pool.allocated_bytes());
    pool.sync(scene,native,true);
    CHECK(pool.size() == count-4 && !pool.allocated_bytes());
    CHECK(pool.stage({17,player(5),2},parts));
    scene.reconcile(native[0],{},false);
    pool.sync(scene,native,true);
    CHECK(!pool.size() && !pool.allocated_bytes());
}

void preview(bool svg) {
    Scene scene(17, 5);
    const std::array<Member, 4> native{player(1), player(2), player(3), player(4)};
    const Member extra = player(5);
    Draw ref{};
    ref.world = {1,0,0, 0,1,0, 0,0,1, 0,-.9f,-5};
    ref.view = {1,0,0, 0,1,0, 0,0,1, 0,0,0};
    ref.projection = {1,0,0,0, 0,1.76f,0,0, 0,0,-1.02f,-1, 0,0,-.2f,0};
    ref.viewport = {240,-136,32767,2048,2048,32768,1808,1912};
    for (Word count : {4u,5u,8u,12u,16u,20u}) resources(ref,count);
    for (Word i = 1; i <= 5; ++i) {
        auto m = player(i);
        CHECK(scene.admit(m, true));
        CHECK(!fifth(scene, native, extra, ref, true));
        Sample s{17,i,1,{{997000 + i*1000,1000000,1000000},0,0,0}};
        CHECK(scene.receive(m.mac, m.link_id, encode(s)));
    }
    auto rig = fifth(scene, native, extra, ref, true);
    CHECK(rig && std::abs((*rig)[0][0] - 336.f) < .01f);
    CHECK(!fifth(scene, native, extra, ref, false));
    CHECK(!fifth(scene, native, native[0], ref, true));
    auto bad = ref;
    bad.world[11] = 5;
    CHECK(!fifth(scene, native, extra, bad, true));
    bad = ref;
    bad.view[0] = std::numeric_limits<float>::quiet_NaN();
    CHECK(!fifth(scene, native, extra, bad, true));
    Sample next{17,5,2,{{1002500,1000000,1000000},3000,1,1}};
    CHECK(scene.receive(extra.mac, extra.link_id, encode(next)));
    const auto moved = fifth(scene, native, extra, ref, true);
    CHECK(moved && (*moved)[0][0] > (*rig)[0][0] && (*moved)[4][2] != (*rig)[4][2]);
    if (svg) {
        std::puts("<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 480 272'>"
                  "<rect width='480' height='272' fill='#112334'/>"
                  "<text x='24' y='35' fill='white'>EU hall lab / synthetic projection</text>");
        constexpr int parent[] = {0,0,1,1,3,1,5,2,7,2,9};
        for (const auto &actor : scene.actors()) {
            const bool fifth_actor = actor.member == extra;
            const auto body = fifth_actor ? moved : project(actor.last->pose, ref);
            CHECK(body);
            const auto &b = *body;
            const char *color = fifth_actor ? "#ffbc55" : "#6acbd0";
            for (int i = 1; i <= 10; ++i)
                std::printf("<path d='M%.2f %.2f L%.2f %.2f' stroke='%s' stroke-width='5' stroke-linecap='round'/>",
                            b[parent[i]][0], b[parent[i]][1], b[i][0], b[i][1], color);
            std::printf("<circle cx='%.2f' cy='%.2f' r='8' fill='%s'/>", b[0][0], b[0][1], color);
        }
        std::puts("</svg>");
    }
    scene.reconcile(native[0], {}, false);
    CHECK(!fifth(scene, native, extra, ref, true));
}
} // namespace

int main(int argc, char **argv) {
    trace_test();
    preview(argc == 2 && std::string_view(argv[1]) == "--svg");
}
