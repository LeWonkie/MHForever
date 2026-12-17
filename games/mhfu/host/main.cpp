// Freedom Unite host: runs the recompiled game against the player's own ISO (docs/06-mhfu-module.md).
//
// usage: mhfu --iso <image.iso> --exe <decrypted executable> [--trace] [--memstick <dir>]
//             [--window] [--auto-dialogs] [--dump-frames <dir> [--dump-every N] [--dump-from S]] [--seconds S] [--quiet-overlays]
//             [--input "<seconds>:<button>,..."] [--name <text>] [--software] [--scale N] [--fullscreen]
//             [--texture-filter auto|linear|nearest] [--smaa] [--texture-pack <folder> [--pack-mipmaps] [--anisotropy 1|2|4|8|16]] [--fps 30..180] [--hud-size 50-100] [--widescreen] [--true-weapon-values] [--fast-supply-box] [--hall-change-equipment] [--hall-felyne-meal]
//             [--sharpness-gauge] [--extract-wiki <file>]
//             [--smithy-browse [--smithy-layout]]
//             [--analog-camera [--analog-camera-turn-speed 50-200] [--analog-camera-tilt-speed 50-200]]
//             [--mouse-camera [--mouse-camera-speed 25-300]]
//             [--gathering-indicators] [--auto-gathering-tools] [--hold-to-gather]
//             [--horn-songs [--horn-songs-place next-to-sheet|top-middle|under-names|bottom-left|custom:X,Y]]
//             [--projected-shadows [--no-whole-map-shadows] [--shadow-quality 0-2] [--shadow-darkness 0-100]]
//             [--music-volume 0-100] [--sfx-volume 0-100] [--font <font file>]
//             [--language en|fr|de|es|it|jp] [--skip-intro]
//             [--keymap "south=KeyK,east=KeyL,..."] [--padmap "south=south,left_shoulder=left_shoulder+left_trigger,..."]
//             [--controls-file <path>]
//             [--adhoc-server host[:port]] [--adhoc-nick <name>] [--adhoc-mac AA:BB:CC:DD:EE:FF] [--adhoc-room CODE]
// The executable supplies the initial data sections. The launcher's installer prepares it from the player's own disc image
// (launcher/native/install/); developer builds can also point --exe at a file that matches region.toml's dev_executable.

#include "gathering.hpp"
#include "gathering_game_art.hpp"
#include "data_bin.hpp"
#include "wiki_extract.hpp"
#include "texture_images.hpp"
#include "texture_pack.hpp"
#include "mhf/psp/abi.hpp"
#include "mhf/psp/frame_dump.hpp"
#include "mhf/psp/generated.hpp"
#include "mhf/psp/host.hpp"
#include "mhf/psp/runtime.hpp"
#include "iso9660.hpp"
#include "param_sfo.hpp"

#include "hall_roster.hpp"
#include "hall_card.hpp"
#include "hall_gift.hpp"
#include "hall_extended.hpp"
#include "hall_board.hpp"
#include "host/keymap.hpp"
#include "host/padmap.hpp"

#if !__has_include("mhfu_region_data.hpp")
#error "mhfu_region_data.hpp is missing from MHF_MHFU_GENERATED: re-run games/mhfu/tools/prepare.py"
#endif
#include "mhfu_region_data.hpp" // generated from this release's regions/<disc>/symbols.toml [data]

#include <cstdarg>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>

#if defined(MHF_HAS_FRONTEND)
#include "horn_songs.hpp"
#include "sharpness.hpp"
#include "psp_frontend.hpp"
#include "shadow_textures.hpp"
#endif
#include <cstdlib>
#include <cstring>
#include <exception>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

// The PSP's system languages, by the value sceUtilityGetSystemParamInt(8) reports for each.
constexpr std::pair<std::string_view, int> kLanguages[] = {
    {"jp", 0}, {"en", 1}, {"fr", 2}, {"es", 3}, {"de", 4}, {"it", 5},
};

// Where the boot's language screen waits: the region map's data entry (`mh_language_screen_stage` in its
// symbols.toml), generated into mhfu_region_data.hpp. Never a number here — the same address means something else in
// another build, so pressing at it there could answer the wrong screen. A release whose map does not name it (the
// Japanese one, single-language and with no such screen) only gets the language preselected, with no press at all.
constexpr std::optional<std::uint32_t> kLanguageScreenStageAddress =
    mhf::psp::generated::mhfu_region_data::mh_language_screen_stage;
constexpr std::uint32_t kLanguageScreenStageValue = 7u;

namespace mhf::psp::generated {
std::span<const Program *const> mhfu_programs();
}

namespace {

using mhf::psp::Context;
using mhf::psp::Runtime;
namespace region = mhf::psp::generated::mhfu_region_data;
mhf::mhfu::Gathering g_gathering;
void on_gathering_update(Runtime &rt, Context &ctx) { g_gathering.update(rt, ctx); }
void on_pad_updated(Runtime &rt, Context &) { g_gathering.pad_updated(rt); }

bool g_log_overlays = true;

// The "0" the element value formats print after the value, for every language a release can load; each release maps
// its own languages. The chosen language's menu text is loaded at run time, each language at its own place, so only
// that language's entries hold the formats.
constexpr std::optional<std::uint32_t> kElementValueFormatZeros[] = {
    region::mh_element_value_format_zero_en, region::mh_dual_element_value_zero_en,
    region::mh_element_value_format_zero_fr, region::mh_dual_element_value_zero_fr,
    region::mh_element_value_format_zero_de, region::mh_dual_element_value_zero_de,
    region::mh_element_value_format_zero_es, region::mh_dual_element_value_zero_es,
    region::mh_element_value_format_zero_it, region::mh_dual_element_value_zero_it,
    region::mh_element_value_format_zero_ja, region::mh_dual_element_value_zero_ja,
};

// --true-weapon-values needs the multipliers and the formats of at least one language; a release without them does not
// offer it.
// The FUComplete program (MHF_MHFU_PROGRAM_NAME mhfu-fuc): its own options replace true weapon values, and it rewrites
// the camera function the analog camera's call patches are in (they do not run there).
#if defined(MHF_MHFU_FUC) && MHF_MHFU_FUC
constexpr bool kFucomplete = true;
#else
constexpr bool kFucomplete = false;
#endif

constexpr bool kTrueWeaponValuesMapped =
    region::mh_attack_display_multipliers &&
    std::ranges::any_of(kElementValueFormatZeros,
                        [](const std::optional<std::uint32_t> &zero) { return zero.has_value(); });

// True when the byte at `zero` is the "0" that ends a "%<digit>d0" format: the loaded language's text is there, not
// another language's (and not one this function already cut short). The "0" must be the format's last character, so
// cutting it never drops more text.
bool is_value_format_zero(const psprecomp::GuestMemory &memory, std::uint32_t zero) {
    const std::uint8_t width = memory.load8(zero - 2u);
    return memory.load8(zero - 3u) == '%' && width >= '0' && width <= '9' && memory.load8(zero - 1u) == 'd' &&
           memory.load8(zero) == '0' && memory.load8(zero + 1u) == 0;
}

// Menus show a weapon's attack multiplied by its class's display multiplier / 100, and print a "0" after element
// values; damage uses the stored values. Writing 100 into every multiplier and ending the format text before that "0"
// shows the stored values. Done on every host poll: the game loads the format text after start-up and again when the
// player changes the language.
// The in-game menu turns it on and off while playing: off puts the game's multipliers back (read when the executable
// is loaded) and the "0" this cut, when the format text it cut is still there.
constexpr std::uint32_t kWeaponClasses = 11;
std::atomic<bool> g_true_weapon_values{false};
std::array<std::uint32_t, kWeaponClasses> g_display_multipliers{}; // the game's own, from the executable
bool g_true_values_shown = false;                                   // the multipliers hold 100 now

void read_display_multipliers([[maybe_unused]] Runtime &rt) {
    if constexpr (kTrueWeaponValuesMapped) {
        for (std::uint32_t i = 0; i < kWeaponClasses; ++i) {
            g_display_multipliers[i] = rt.memory().load32(*region::mh_attack_display_multipliers + i * 4u);
        }
    }
}

// True when the format at `zero` is one this cut short: "%<digit>d" then the end of the text where the "0" was.
bool is_cut_value_format(const psprecomp::GuestMemory &memory, std::uint32_t zero) {
    const std::uint8_t width = memory.load8(zero - 2u);
    return memory.load8(zero - 3u) == '%' && width >= '0' && width <= '9' && memory.load8(zero - 1u) == 'd' &&
           memory.load8(zero) == 0 && memory.load8(zero + 1u) == 0;
}

void show_true_weapon_values([[maybe_unused]] Runtime &rt) {
    if constexpr (kTrueWeaponValuesMapped) {
        const bool on = g_true_weapon_values.load();
        if (!on && !g_true_values_shown) return;
        for (std::uint32_t i = 0; i < kWeaponClasses; ++i) {
            rt.memory().store32(*region::mh_attack_display_multipliers + i * 4u, on ? 100u : g_display_multipliers[i]);
        }
        for (const auto &zero : kElementValueFormatZeros) {
            if (!zero) continue;
            if (on && is_value_format_zero(rt.memory(), *zero)) rt.memory().store8(*zero, std::uint8_t{0});
            if (!on && is_cut_value_format(rt.memory(), *zero)) rt.memory().store8(*zero, std::uint8_t{'0'});
        }
        g_true_values_shown = on;
    }
}

// Scripted input for unattended runs: "12.5:cross,15:start" presses each button for 150 ms at that time;
// "20:sup/3" holds the analog stick up (sup, sdown, sleft, sright) or a button for 3 seconds.
struct ScriptedPress {
    double at_seconds;
    std::uint32_t buttons;
    double duration = 0.15;
    int stick_x = 0, stick_y = 0;
};

std::vector<ScriptedPress> parse_input_script(const std::string &text) {
    static const std::pair<const char *, std::uint32_t> names[] = {
        {"cross", mhf::psp::buttons::kCross}, {"circle", mhf::psp::buttons::kCircle},
        {"square", mhf::psp::buttons::kSquare}, {"triangle", mhf::psp::buttons::kTriangle},
        {"start", mhf::psp::buttons::kStart}, {"select", mhf::psp::buttons::kSelect},
        {"up", mhf::psp::buttons::kUp}, {"down", mhf::psp::buttons::kDown},
        {"left", mhf::psp::buttons::kLeft}, {"right", mhf::psp::buttons::kRight},
        {"l", mhf::psp::buttons::kLTrigger}, {"r", mhf::psp::buttons::kRTrigger},
    };
    std::vector<ScriptedPress> out;
    std::size_t start = 0;
    while (start < text.size()) {
        const auto comma = text.find(',', start);
        const std::string item = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        const auto colon = item.find(':');
        if (colon != std::string::npos) {
            std::string name = item.substr(colon + 1);
            double duration = 0.15;
            if (const auto slash = name.find('/'); slash != std::string::npos) {
                duration = std::stod(name.substr(slash + 1));
                name.resize(slash);
            }
            const double at = std::stod(item.substr(0, colon));
            for (const auto &[n, bit] : names) {
                if (name == n) out.push_back({at, bit, duration});
            }
            if (name == "sup") out.push_back({at, 0, duration, 0, -127});
            if (name == "sdown") out.push_back({at, 0, duration, 0, 127});
            if (name == "sleft") out.push_back({at, 0, duration, -127, 0});
            if (name == "sright") out.push_back({at, 0, duration, 127, 0});
        }
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return out;
}

// --skip-intro. The demo_task overlay runs the start-up screens one after another (the memory stick check, the violence
// notice, the company and audio logos, the opening movie, the title screen): each, when it ends, names the next screen
// by a record {0, -1, screen, 0} in the overlay's data. The region map names two of those words: the screen that follows
// the memory stick check, and the title screen as the game's own shortcut to it names it. Copying the second into the
// first sends the boot from the memory stick check straight to the title screen. The title's own wait still plays the
// logos and the movie when left alone, as the original does.
constexpr bool kSkipIntroMapped = region::mh_intro_first_scene.has_value() && region::mh_intro_title_scene.has_value();
bool g_skip_intro = false;

// A next-screen record of `overlay` around the screen word at `address`.
bool scene_record_at(psprecomp::GuestMemory &memory, const mhf::psp::Program &overlay, std::uint32_t address) {
    const std::uint32_t screen = memory.load32(address);
    return memory.load32(address - 8) == 0u && memory.load32(address - 4) == 0xFFFFFFFFu && memory.load32(address + 4) == 0u &&
           screen >= overlay.code_start && screen < overlay.code_end;
}

// The skipped screens are also where the game loads its sounds: the violence notice (Europe and North America) or the
// company logo (Japan) loads the sound effects, one set a frame, and the company logo the sound banks, one a frame, each
// by a step function of demo_sub.ovl that the screen calls every frame until it reports done. Without them the title
// screen and the menus are silent. So while the title screen runs, the host takes the same steps for it, in the same
// order; it is done within about a second. Once per start: later visits to the title (after quitting a game) come by
// the game's own shortcut, with the sounds already in.
constexpr bool kIntroSoundsMapped = kSkipIntroMapped && region::mh_intro_sound_sets.has_value() &&
                                    region::mh_intro_sound_banks.has_value() && region::mh_intro_sub.has_value();
bool g_intro_sounds_done = false;

void on_intro_title_screen([[maybe_unused]] Runtime &rt, [[maybe_unused]] Context &ctx) {
    if constexpr (kIntroSoundsMapped) {
        if (!g_skip_intro || g_intro_sounds_done) return;
        const mhf::psp::Program *sub = rt.active_overlay_at(*region::mh_intro_sound_banks);
        if (sub == nullptr || !std::string_view(sub->name).ends_with("_ovl_demo_sub")) return;
        const std::uint32_t object = rt.memory().load32(*region::mh_intro_sub);
        if (object == 0 || !rt.memory().contains(object)) return;
        constexpr std::uint8_t kSetsLoaded = 0x02, kBanksLoaded = 0x04; // the flags the two steps set when done
        const std::uint8_t flags = rt.memory().load8(object);
        if ((flags & kBanksLoaded) != 0) {
            g_intro_sounds_done = true;
            return;
        }
        Context call = ctx;
        call.gpr[4] = object;
        rt.call(call, (flags & kSetsLoaded) != 0 ? *region::mh_intro_sound_banks : *region::mh_intro_sound_sets);
    }
}

// When demo_task has just been loaded: points the screen after the memory stick check at the title screen. Nothing is
// written unless both words hold such records of that overlay, so a release whose data differs keeps its intro.
void skip_intro(Runtime &rt) {
    if constexpr (kSkipIntroMapped) {
        const std::uint32_t first = *region::mh_intro_first_scene, title = *region::mh_intro_title_scene;
        const mhf::psp::Program *overlay = rt.active_overlay_at(first);
        if (overlay == nullptr || !std::string_view(overlay->name).ends_with("_ovl_demo_task")) return;
        psprecomp::GuestMemory &memory = rt.memory();
        if (!scene_record_at(memory, *overlay, first) || !scene_record_at(memory, *overlay, title)) {
            std::fprintf(stderr, "[mhfu] --skip-intro: the start-up screens are not where the region map says, ignored\n");
            return;
        }
        memory.store32(first, memory.load32(title));
    }
}

// Hook on mh_overlay_prepare(image, size): the overlay image (header included) is already in guest memory and its
// static initializers are about to run, so its recompiled code must become the active one for its region now.
void on_overlay_prepare(Runtime &rt, Context &ctx) {
    const std::uint32_t image = ctx.gpr[4];
    const auto overlay_id = static_cast<std::int32_t>(rt.memory().load32(image + 4));
    const bool ok = rt.activate_overlay(overlay_id);
    if (g_log_overlays || !ok) {
        std::fprintf(stderr, "[mhfu] overlay %d %s at %08X\n", overlay_id, ok ? "activated" : "UNKNOWN", image);
    }
    if (ok && g_skip_intro) skip_intro(rt);
}

// --fast-supply-box. Taking an item out of the supply box sets a cooldown in the Player to 30 frames, and the box ignores
// every button until mh_supply_box_update has counted it down to 0. The offset is the same in the three releases.
constexpr std::uint32_t kPlayerSupplyBoxCooldown = 0x55E; // u8, frames
constexpr std::uint8_t kFastSupplyBoxFrames = 2;          // what is left of it: the box takes the next button 2 frames later

// Hook on mh_supply_box_update(?, Player*), before the game counts the cooldown down.
std::atomic<bool> g_fast_supply_box{false}; // the in-game menu turns it on and off while playing

// --hall-change-equipment. The hall's Small Item Box refuses Change Equipment (mh_hall_box_change_equipment_gate), and
// the swap the home chest runs loads the new pieces into model slot 1, then trades them with the player's (slot 0). In
// an online hall slot 1 is another hunter, whose model the swap would overwrite (the game crashed). The region map's
// patches make the swap use slot 4, which the lobby gives no memory: on_lobby_model_memory_set gives it a block of its
// own, the size of slot 0's, each time lobby_task has set the model memory up (village and hall alike).
constexpr const char *kHallEquipmentPatches[] = {
    "mh_hall_box_change_equipment_gate", "mh_equip_swap_unload_slot_a",    "mh_equip_swap_unload_slot_b",
    "mh_equip_swap_model_slot",          "mh_equip_swap_release_weapon_a", "mh_equip_swap_release_weapon_b",
    "mh_equip_swap_weapon_slot",         "mh_equip_swap_copy_source",      "mh_equip_swap_release_slot",
};
constexpr bool kHallEquipmentMapped = region::mh_obj_manager.has_value();
// ObjManager's model memory tables, 6 slots of 8 pieces (index slot * 8 + piece).
constexpr std::uint32_t kObjMapEntries = 0x800A8;         // {u8 load; u32 size}[48], load 1 = fixed memory
constexpr std::uint32_t kObjResourceAddresses = 0x80258;  // u32[48]
constexpr std::uint32_t kObjResourceSizes = 0x80318;      // u32[48]
constexpr std::uint32_t kObjResourceStates = 0x803D8;     // u8[48], 3 = loaded
constexpr std::uint32_t kObjResourceFiles = 0x80408;      // u16[48], FFFF = none
constexpr std::uint32_t kModelPieces = 8;
constexpr std::uint32_t kStagingSlot = 4;                 // the patches' slot: free in the village and the hall
constexpr std::uint32_t kStagingBlockSize = 0x30000;      // slot 0 takes 0x29000 in the hall
std::uint32_t g_staging_block = 0;
// Hub research (MHF_HALL_CLONE_TEST=1): a copy of the first remote hunter, put in player slot 5 to see whether the hall
// shows a hunter beyond its 4 slots. Slot 5 gets model memory of its own, as slot 4 does.
// MHF_HALL_CLONE_TEST=4 uses slot 4, the staging slot (its model memory is set up already); 5 gets a block of its own.
std::uint32_t clone_slot() {
    static const std::uint32_t slot = [] {
        const char *v = std::getenv("MHF_HALL_CLONE_TEST");
        return v != nullptr && v[0] == '5' ? 5u : 4u;
    }();
    return slot;
}
std::uint32_t g_clone_block = 0;
constexpr std::uint32_t kFigurantSlot = 5;
bool g_hall_hub = false;          // --hall-hub: players beyond the game's 3 others are shown as figurants
bool g_departure_lab = false;
bool g_hub_set_up = false; // the hub was set up at start: g_hall_hub then follows the hall joined (Runtime::adhoc_hub_on)
std::uint32_t g_figurant_entry = 0; // a peer entry (0xC8 bytes) the figurant's arrival reads, in the user partition
// Each player slot also has 0x1A800 bytes of VRAM (ObjManager::getPlayerFixVram: base + slot * 0x1A800), which the lobby
// sets up for slots 0-3 only: slot 4's would be the hall's other models, whose display lists then break. Slots 4 and 5
// get theirs in main memory instead, which the GE draws from as well.
constexpr std::uint32_t kPlayerFixVramSize = 0x1A800;
std::uint32_t g_extra_fix_vram = 0; // slots 4 and 5, kPlayerFixVramSize each
bool clone_test() {
    static const bool on = std::getenv("MHF_HALL_CLONE_TEST") != nullptr;
    return on;
}

// The hall's box menu takes its texts from its own list, whose Change Equipment text is drawn greyed; it gets the
// village's, white like the other entries.
void show_hall_change_equipment(psprecomp::GuestMemory &m) {
    if constexpr (region::mh_box_menu_texts_village.has_value() && region::mh_box_menu_texts_hall.has_value()) {
        constexpr std::uint32_t kChangeEquipmentEntry = 3 * 2;
        const std::uint32_t village = *region::mh_box_menu_texts_village + kChangeEquipmentEntry;
        const std::uint32_t hall = *region::mh_box_menu_texts_hall + kChangeEquipmentEntry;
        if (!m.contains(village, 2) || !m.contains(hall, 2)) return;
        const std::uint16_t text = m.load16(village);
        if (m.load16(hall) != text) m.store16(hall, text);
    }
}

// Validate the full layout before changing any ObjManager table.
bool map_slot_memory(psprecomp::GuestMemory &m, std::uint32_t objects, std::uint32_t slot, std::uint32_t block) {
    constexpr std::uint32_t extent = kObjResourceFiles + 2 * 6 * kModelPieces;
    if (objects == 0 || slot < kStagingSlot || slot > kFigurantSlot || block == 0 ||
        !m.contains(objects, extent) || !m.contains(block, kStagingBlockSize)) return false;

    std::array<std::uint32_t, kModelPieces> sizes{};
    std::uint32_t remaining = kStagingBlockSize;
    for (std::uint32_t piece = 0; piece < kModelPieces; ++piece) {
        const auto source = objects + kObjMapEntries + piece * 8;
        if (m.load8(source) != 1) return false;
        const auto size = m.load32(source + 4);
        if (size == 0 || size > remaining) return false;
        // The block and all previous allocations are multiples of 64.
        static_assert(kStagingBlockSize % 64 == 0);
        remaining -= (size + 63u) & ~63u;
        sizes[piece] = size;
    }

    std::uint32_t at = block;
    for (std::uint32_t piece = 0; piece < kModelPieces; ++piece) {
        const auto size = sizes[piece];
        const std::uint32_t entry = slot * kModelPieces + piece;
        m.store8(objects + kObjMapEntries + entry * 8, 1);
        m.store32(objects + kObjMapEntries + entry * 8 + 4, size);
        m.store32(objects + kObjResourceAddresses + entry * 4, at);
        m.store32(objects + kObjResourceSizes + entry * 4, size);
        m.store8(objects + kObjResourceStates + entry, 0);
        m.store16(objects + kObjResourceFiles + entry * 2, 0xFFFF);
        at += (size + 63u) & ~63u;
    }
    return true;
}

void on_lobby_model_memory_set(Runtime &rt, Context &) {
    if constexpr (kHallEquipmentMapped) {
        psprecomp::GuestMemory &m = rt.memory();
        const auto objects = m.load32(*region::mh_obj_manager);
        if (!map_slot_memory(m, objects, kStagingSlot, g_staging_block)) return;
        show_hall_change_equipment(m);
        if (g_clone_block) map_slot_memory(m, objects, kFigurantSlot, g_clone_block);
    }
}

// Before getPlayerFixVram returns v1 + v0 (in the jr's delay slot): a1 is slot * 0x1A800, v1 the lobby's VRAM base + a1.
void hub_log(const char *format, ...);
std::string mac_text(const std::array<std::uint8_t, 6> &mac);

// The remote hunter the clone copies: MHF_HALL_CLONE_SOURCE, slot 1 by default.
std::uint32_t clone_source_slot() {
    static const std::uint32_t slot = [] {
        const char *v = std::getenv("MHF_HALL_CLONE_SOURCE");
        return v != nullptr && *v >= '1' && *v <= '3' ? static_cast<std::uint32_t>(*v - '0') : 1u;
    }();
    return slot;
}

// The cockpit's name label finds a hunter's name from its slot's MAC (4 lobby slots): the clone takes its source's.
void on_label_peer_index(Runtime &, Context &ctx) {
    if (clone_test() && ctx.gpr[5] == clone_slot()) ctx.gpr[5] = clone_source_slot();
    if (g_hall_hub && ctx.gpr[5] == kFigurantSlot) ctx.gpr[5] = 1;
}


// --hall-hub. The game has 3 other players' slots; the runtime shows it only the 3 others of its group of 4 (by seniority)
// (Runtime::set_adhoc_visible_peers) and the others are hidden from it. Each game program sends its own appearance (the
// payload of the 0xCE block the game sends once, on arrival: 'A') and position ('P') as its own messages; a hidden
// player's are shown as a figurant: a hunter in player slot 5 (4 is the equipment staging slot) that arrives with that
// appearance, is moved by the lobby like a remote hunter from the target set here, and leaves after 5 s of silence.
constexpr std::uint8_t kMessageAppearance = 'A', kMessagePosition = 'P';
constexpr std::size_t kAppearancePayload = 0xCE - 0x18; // after the game's 24-byte header: name at +0x02, block at +0x16
enum class FigurantStage { Heard, Loading, Live, Leaving };
struct CardTarget { hall::Mac mac{}; hall::Card card{}; };
std::array<CardTarget, 3> g_card_out{};
std::uint32_t g_card_scratch = 0;
struct Figurant {
    struct {
        hall::Gift offer, sent, accept, waiting, delivery, reply;
        std::uint32_t received = 0;
        std::uint64_t retry = 0;
    } exchange;
    hall::Card card{};
    bool card_reply = false;
    std::array<std::uint8_t, 6> mac{};
    std::uint32_t index = 0;   // its blocks in the figurant pool (model memory, fixed VRAM part, peer entry)
    FigurantStage stage = FigurantStage::Heard;
    std::uint32_t player = 0;  // its Player, once loaded (out of the game's player slots)
    std::uint32_t settled = 0; // frames slot 5 has held it after its arrival was queued
    std::vector<std::uint8_t> appearance; // kAppearancePayload bytes
    float x = 0, y = 0, z = 0;
    std::uint16_t heading = 0;
    bool have_position = false, fresh_position = false, queued = false, placed = false;
    std::uint64_t last_heard_us = 0;
    std::uint32_t positions_heard = 0;
    std::uint8_t action_group = 0, action_sub = 0, run_flag = 0;
    std::uint8_t quest_type = 0, quest_be = 0, quest_bf = 1; // its own list row: +0xB3, +0xBE, +0xBF (on_member_list_row)
};
// Figurants beyond the game's player slots: each is loaded through slot 5 (the "bay") with its own model memory and
// fixed VRAM part, then taken out of the slot; the game still updates and draws it, as both go over its object list.
constexpr std::uint32_t kMaxFigurants = 19; // from Dexter: display the other hunters in a hall of 20
constexpr std::uint32_t kFigurantEntrySize = 0x100; // a peer entry (0xC8) and the position message replayed (+0xD0)
std::vector<Figurant> g_figurants;
std::array<bool, kMaxFigurants> g_pool_used{};
std::uint32_t g_figurant_models = 0, g_figurant_vram = 0; // kMaxFigurants blocks each
std::int32_t g_bay_owner = -1;                             // the pool index slot 5's memory is pointed at
std::vector<std::uint8_t> g_own_appearance;
std::uint32_t figurant_entry(const Figurant &f) { return g_figurant_entry + f.index * kFigurantEntrySize; }

// MHFX Q advertises each host. MHFX B relays the board's list and detail
// queries. Only an explicit signup makes the host give a native quest seat.
constexpr std::uint8_t kMessageQuest = 'Q';
constexpr std::uint64_t kQuestHeardFor = 6'000'000;
struct HallQuest {
    std::array<std::uint8_t, 6> host{};
    std::uint64_t last_heard_us = 0;
    bool listed = true;
};
std::vector<HallQuest> g_hall_quests;     // of other players, heard lately
std::vector<std::uint8_t> g_quest_posted; // this player's game's 66/06, while it hosts
constexpr std::uint64_t kSeatWaitFor = 10'000'000;
std::uint64_t g_board_seen_us = 0; // when the board's guide ("Check Quest Board") was last drawn
bool g_board_open = false;         // Square at the board opens the menu
// Resume after a host, not a row number: earlier announcements may expire between openings.
std::optional<hall::Mac> g_board_after, g_board_last_shown;
bool g_board_guide = false;
constexpr std::uint32_t kBoardHintBytes = 16;
std::uint32_t g_board_hint = 0; // dedicated guest string, never borrowed from a hunter or the meal guide
std::uint64_t g_quest_last_announced = 0;
std::vector<hall::Mac> g_board_hosts;
struct BoardPacket {
    hall::Mac source;
    std::uint64_t time;
    std::vector<std::uint8_t> bytes;
    std::uint16_t ticket = 0;
};
std::vector<BoardPacket> g_board_pending;

// Only the extended 'B' envelope uses bytes 6..7. Zero is a legacy peer.
// Keep list and detail requests independent, even when they share a MAC.
struct BoardQuery {
    hall::Mac peer;
    bool details;
    std::uint16_t ticket;
};
std::vector<BoardQuery> g_board_queries, g_board_delivered;
std::uint16_t g_board_serial = 0;

auto board_query(std::vector<BoardQuery> &queries, const hall::Mac &peer, bool details) {
    return std::find_if(queries.begin(), queries.end(), [&](const BoardQuery &q) {
        return q.peer == peer && q.details == details;
    });
}

void board_delivered(const BoardPacket &packet) {
    const auto &d = packet.bytes;
    if (d[7] != 1 && !(d[7] == 5 && d[5] == 1)) return;
    // A queued retry must not relabel an answer to a request still being processed.
    auto it = board_query(g_board_delivered, packet.source, d[7] == 5);
    if (it != g_board_delivered.end()) g_board_delivered.erase(it);
    // At most a list and a detail request for each of the 19 other hunters.
    if (g_board_delivered.size() >= 2 * 19) g_board_delivered.erase(g_board_delivered.begin());
    g_board_delivered.push_back({packet.source, d[7] == 5, packet.ticket});
}

std::vector<hall::Mac> board_hosts(std::uint64_t now) {
    std::vector<hall::Mac> hosts;
    for (const auto &q : g_hall_quests)
        if (q.listed && now - q.last_heard_us <= kQuestHeardFor) hosts.push_back(q.host);
    std::sort(hosts.begin(), hosts.end());
    return hosts;
}

auto board_start(const std::vector<hall::Mac> &hosts) {
    if (hosts.size() <= hall::Board::rows || !g_board_after) return hosts.begin();
    const auto first = std::upper_bound(hosts.begin(), hosts.end(), *g_board_after);
    return first == hosts.end() ? hosts.begin() : first;
}

// Show the actual interval selected by Triangle. A withdrawal can shift it off a page boundary.
std::uint32_t board_hint(Runtime &rt, std::uint32_t fallback) {
    if (!g_hall_hub || !g_board_hint || !rt.memory().contains(g_board_hint, kBoardHintBytes)) return fallback;
    const auto now = rt.now_us();
    std::size_t count = 0, before = 0;
    for (const auto &q : g_hall_quests) {
        if (!q.listed || now - q.last_heard_us > kQuestHeardFor) continue;
        ++count;
        if (g_board_after && q.host <= *g_board_after) ++before;
    }
    if (count <= hall::Board::rows || count > 19) return fallback;
    if (before == count) before = 0;
    const auto last = std::min(before + hall::Board::rows, count);
    char text[kBoardHintBytes]{};
    const int length = last == before + 1
        ? std::snprintf(text, sizeof(text), "%zu/%zu", last, count)
        : std::snprintf(text, sizeof(text), "%zu-%zu/%zu", before + 1, last, count);
    if (length <= 0 || static_cast<std::size_t>(length) >= sizeof(text)) return fallback;
    rt.memory().copy_in(g_board_hint, std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t *>(text), static_cast<std::size_t>(length) + 1));
    return g_board_hint;
}

void next_board_page(std::uint64_t now) {
    const auto hosts = board_hosts(now);
    if (g_board_last_shown) {
        g_board_after = g_board_last_shown;
        g_board_last_shown.reset();
    } else {
        // Triangle can be pressed multiple times before Square.
        const auto first = board_start(hosts);
        if (hosts.end() - first > static_cast<std::ptrdiff_t>(hall::Board::rows))
            g_board_after = first[hall::Board::rows - 1];
        else g_board_after.reset();
    }
    if (board_start(hosts) == hosts.begin()) g_board_after.reset();
}

void set_board_open(Runtime &rt, bool open) {
    if (!open) g_board_pending.clear();
    g_board_queries.clear();
    g_board_hosts.clear();
    if (open) {
        const auto hosts = board_hosts(rt.now_us());
        const auto first = board_start(hosts);
        if (first == hosts.begin()) g_board_after.reset();
        const auto count = std::min<std::size_t>(hall::Board::rows, hosts.end() - first);
        g_board_hosts.assign(first, first + count);
        g_board_last_shown.reset();
        if (!g_board_hosts.empty()) g_board_last_shown = g_board_hosts.back();
    }
    g_board_open = open;
    hub_log("[hub] quest board %s: %zu host(s) on page\n", open ? "opened" : "closed", g_board_hosts.size());
}
bool g_quest_hosting = false, g_quest_in_party = false;
bool g_quest_has_target = false;
// During the native departure handshake the visitor's lobby row enters state 5
// before its last acknowledgements reach the host.
bool g_quest_departing = false;
std::array<std::uint8_t, 6> g_quest_target{};
std::uint64_t g_quest_target_since_us = 0;
bool g_quest_join_pending = false;

// Departure research: track a seated hunter's readiness from MHFX P, even
// when that hunter's native data is currently available. 67/04 records which
// seats the game actually included in the departure.
struct DepartureMember {
    hall::Mac mac{};
    std::uint64_t heard = 0;
    bool ready = false;
};
std::vector<DepartureMember> g_departure_members;
constexpr std::uint64_t kReadinessFreshFor = 2'000'000;
std::optional<std::uint64_t> g_departure_committed_at;


void observe_departure_member(Runtime &rt, const hall::Mac &source, std::uint8_t row_state) {
    const auto seats = rt.adhoc_hub_owned_seats();
    std::erase_if(g_departure_members, [&](const DepartureMember &m) {
        return std::find(seats.begin(), seats.end(), m.mac) == seats.end();
    });
    if (std::find(seats.begin(), seats.end(), source) == seats.end()) return;
    auto it = std::find_if(g_departure_members.begin(), g_departure_members.end(),
                           [&](const DepartureMember &m) { return m.mac == source; });
    const auto now = rt.now_us();
    if (row_state != 3 && row_state != 4) {
        if (it != g_departure_members.end()) g_departure_members.erase(it);
        return;
    }
    const bool ready = row_state == 4;
    if (it == g_departure_members.end()) {
        g_departure_members.push_back({source, now, ready});
    } else {
        if (it->ready == ready && now - it->heard < kReadinessFreshFor) {
            it->heard = now;
            return;
        }
        *it = {source, now, ready};
    }
    hub_log("[departure] %s reported %s\n", mac_text(source).c_str(), ready ? "ready" : "not ready");
}

void log_departure_member(Runtime &rt, const hall::Mac &target) {
    const auto it = std::find_if(g_departure_members.begin(), g_departure_members.end(),
                                 [&](const DepartureMember &m) { return m.mac == target; });
    const char *status = "unknown";
    const auto when = g_departure_committed_at.value_or(rt.now_us());
    if (it != g_departure_members.end() && when - it->heard < kReadinessFreshFor)
        status = it->ready ? "ready" : "not ready";
    hub_log("[departure] native start to %s, MHFX readiness: %s\n", mac_text(target).c_str(), status);
}

// This player's own row in the peer table (the entry with its MAC, as the game's own quest code finds it), or 0.
std::uint32_t own_row(psprecomp::GuestMemory &m) {
    if (!region::mh_hall_local_mac) return 0;
    const std::uint32_t table = m.load32(*region::mh_peer_table_ptr);
    if (!table || !m.contains(table, 0xEE4) || !m.contains(*region::mh_hall_local_mac, 6)) return 0;
    std::array<std::uint8_t, 6> self{};
    m.copy_out(*region::mh_hall_local_mac, self);
    const std::int8_t count = static_cast<std::int8_t>(m.load8(table + 0xEE3));
    for (std::int32_t i = 0; i < count && i < 4; ++i) {
        const std::uint32_t entry = table + 0x57C + 0xC8u * static_cast<std::uint32_t>(i);
        bool same = true;
        for (std::uint32_t b = 0; b < 6 && same; ++b) same = m.load8(entry + b) == self[b];
        if (same) return entry;
    }
    return 0;
}
std::array<float, 3> g_board_opened_at{}; // where this player stood when it opened the board

void quest_state_changed(Runtime &rt) {
    const std::uint8_t flags = (g_quest_hosting ? Runtime::kAdhocHubHosting : 0) | (g_quest_in_party ? Runtime::kAdhocHubInParty : 0);
    rt.set_adhoc_hub_quest(flags, g_quest_has_target ? &g_quest_target : nullptr);
}
void quest_forget(Runtime &rt) {
    g_quest_join_pending = false;
    g_quest_target = {};
    g_quest_target_since_us = 0;
    g_board_guide = false;
    g_departure_members.clear();
    g_departure_committed_at.reset();
    g_quest_departing = false;
    g_quest_hosting = g_quest_in_party = g_quest_has_target = false;
    g_quest_posted.clear();
    g_hall_quests.clear();
    g_board_delivered.clear();
    g_board_after.reset();
    g_board_last_shown.reset();
    if (g_board_open) set_board_open(rt, false);
    g_board_seen_us = 0;
    quest_state_changed(rt);
}

bool hub_in_lobby(Runtime &rt);
// Native join callback. The result word at +0x10 contains the task status.
void on_board_join_result(Runtime &rt, Context &ctx) {
    auto &m = rt.memory();
    if (!g_hall_hub || !g_quest_join_pending || !m.contains(ctx.gpr[4], 20)) return;
    const auto status = m.load8(ctx.gpr[4] + 0xC);
    const auto error = m.load16(ctx.gpr[4] + 0x10);
    g_quest_join_pending = false;
    hub_log("[board] native join result %u, code %04X\n", status, error);
    if (!status || !g_quest_has_target) return;
    g_quest_in_party = g_quest_has_target = false;
    quest_state_changed(rt);
}

bool board_host(Runtime &rt, const hall::Mac &mac) {
    const auto now = rt.now_us();
    return std::find(g_board_hosts.begin(), g_board_hosts.end(), mac) != g_board_hosts.end() &&
           std::any_of(g_hall_quests.begin(), g_hall_quests.end(), [&](const HallQuest &q) { return q.host == mac && q.listed && now - q.last_heard_us <= kQuestHeardFor; });
}
std::vector<std::uint8_t> hub_message(std::uint8_t type, std::size_t size);
void announce_quest(Runtime &rt, bool available) {
    auto message = hub_message(kMessageQuest, available ? g_quest_posted.size() : 0);
    if (available) std::copy(g_quest_posted.begin(), g_quest_posted.end(), message.begin() + 8);
    else message[6] = 1; // explicit withdrawal, so a recently closed quest leaves the board immediately
    g_quest_last_announced = rt.now_us();
    rt.send_adhoc_message(std::move(message));
}

bool board_incoming(Runtime &rt, const hall::Mac &source, std::span<const std::uint8_t> d) {
    if (!region::mh_hall_local_mac || !rt.adhoc_peer_hidden(source)) return false;
    hall::Mac local{};
    rt.memory().copy_out(*region::mh_hall_local_mac, local);
    using M = hall::Board::Message;
    switch (hall::Board::classify(d, source, local)) {
    case M::list: case M::details: return g_quest_hosting && !g_quest_departing;
    case M::listing: case M::party: return g_board_open && board_host(rt, source);
    default: return false;
    }
}

// Only the board's detail and sign-up calls may resolve an advertised
// host outside the four native entries. Never change the peer table.
void on_board_host(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || !ctx.gpr[2] || !g_board_open || !hub_in_lobby(rt)) return;
    auto &m = rt.memory();
    const auto caller = m.load32(ctx.gpr[29] + 0xC);
    if (caller != 0x088B3EC4 && caller != 0x088B3B2C && caller != 0x088B3D7C) return;
    hall::Mac host{};
    m.copy_out(ctx.gpr[18], host);
    if (!board_host(rt, host) || !rt.adhoc_peer_hidden(host)) return;
    ctx.gpr[2] = 0;
    hub_log("[board] resolved %s at %08X\n", mac_text(host).c_str(), caller);
}

void send_board(Runtime &rt, const hall::Mac &to, std::span<const std::uint8_t> d) {
    auto message = hub_message('B', d.size());
    const bool details = d[7] == 5;
    std::uint16_t ticket = 0;
    if (d[7] == 1 || (details && d[5] == 1)) {
        if (!g_board_open || !board_host(rt, to)) return;
        auto it = board_query(g_board_queries, to, details);
        if (it == g_board_queries.end()) {
            if (++g_board_serial == 0) ++g_board_serial;
            g_board_queries.push_back({to, details, g_board_serial});
            ticket = g_board_serial;
        } else ticket = it->ticket;
    } else {
        const auto it = board_query(g_board_delivered, to, details);
        if (it != g_board_delivered.end()) ticket = it->ticket;
    }
    message[6] = static_cast<std::uint8_t>(ticket >> 8);
    message[7] = static_cast<std::uint8_t>(ticket);
    std::copy(d.begin(), d.end(), message.begin() + 8);
    rt.send_adhoc_message_to(to, std::move(message));
}

// Receive only a validated board message on an idle lobby poll. The native
// address, port and payload length checks at 088AFDA0 still run afterwards.
void on_board_poll(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || ctx.gpr[2] || g_board_pending.empty() || !hub_in_lobby(rt)) return;
    auto &m = rt.memory();
    while (!g_board_pending.empty()) {
        auto packet = std::move(g_board_pending.front());
        g_board_pending.erase(g_board_pending.begin());
        if (rt.now_us() - packet.time > 1000000 || !board_incoming(rt, packet.source, packet.bytes)) continue;
        const auto size = static_cast<std::uint32_t>(packet.bytes.size() - 4);
        if (!m.contains(ctx.gpr[17], size)) return;
        m.copy_in(ctx.gpr[29] + 0x2C, packet.source);
        m.store16(ctx.gpr[29] + 0x3E, static_cast<std::uint16_t>(ctx.gpr[19]));
        m.copy_in(ctx.gpr[17], std::span(packet.bytes).subspan(4));
        board_delivered(packet);
        ctx.gpr[2] = size;
        hub_log("[board] delivered 66/%02X from %s\n", packet.bytes[7], mac_text(packet.source).c_str());
        break;
    }
}

void on_game_datagram_sent(Runtime &rt, const std::array<std::uint8_t, 6> &destination, std::span<const std::uint8_t> datagram) {
    if (g_hall_hub && datagram.size() >= 24) {
        const std::uint8_t family = datagram[6], sub = datagram[7], version = datagram[5];
        if (family == 0x66 && hub_in_lobby(rt)) {
            if (sub == 1) {
                // A native query can run before the next draw observes Square.
                const bool near_board = g_board_seen_us && rt.now_us() - g_board_seen_us < 500'000;
                if (!g_board_open && !g_quest_hosting && near_board) set_board_open(rt, true);
                if (g_board_open) {
                    for (const auto &host : g_board_hosts)
                        if (board_host(rt, host) && rt.adhoc_peer_hidden(host)) send_board(rt, host, datagram);
                }
            } else if (sub == 2 || sub == 5) {
                hall::Mac peer{};
                std::copy_n(datagram.begin() + 14, 6, peer.begin());
                if (rt.adhoc_peer_hidden(peer)) send_board(rt, peer, datagram);
            }
        }
        if (family == 0x67 && version == 16) {
            if (g_departure_lab && g_quest_hosting && sub == 4 && datagram.size() == 412) {
                hall::Mac target{};
                std::copy_n(datagram.begin() + 14, target.size(), target.begin());
                log_departure_member(rt, target);
            }
            if (g_quest_hosting && sub == 6 && datagram.size() == 25) {
                const bool departing = datagram[24] == 2; // native host commits or rolls back departure
                if (g_quest_departing != departing) announce_quest(rt, !departing);
                g_quest_departing = departing;
                if (!g_quest_departing) g_departure_committed_at.reset();
                else if (g_departure_lab && !g_departure_committed_at) g_departure_committed_at = rt.now_us();
            } else if (g_quest_in_party && !g_quest_hosting && sub == 3 && datagram.size() == 24 &&
                       std::equal(g_quest_target.begin(), g_quest_target.end(), datagram.begin() + 14)) {
                if (!g_quest_departing) hub_log("[hub] keeping quest seats through the departure handshake\n");
                // Native departure for this host supersedes the earlier board join task.
                g_quest_join_pending = false;
                g_quest_departing = true;
            }
        }
        if (family == 0x66 && sub == 0x06) { // the quest is posted
            // Posting supersedes a pending guest request, including its late native callback.
            g_quest_join_pending = g_quest_in_party = g_quest_has_target = false;
            g_quest_target = {};
            g_quest_target_since_us = 0;
            g_departure_members.clear();
            g_departure_committed_at.reset();
            g_quest_departing = false;
            g_quest_hosting = true;
            g_quest_posted.assign(datagram.begin(), datagram.end());
            announce_quest(rt, true);
            quest_state_changed(rt);
            hub_log("[hub] quest posted\n");
        } else if (family == 0x65 && sub == 0x07) { // a contract cancelled
            if (g_quest_hosting) announce_quest(rt, false);
            g_quest_join_pending = false;
            g_departure_members.clear();
            g_departure_committed_at.reset();
            g_quest_departing = false;
            g_quest_hosting = g_quest_in_party = g_quest_has_target = false;
            g_quest_posted.clear();
            quest_state_changed(rt);
            hub_log("[hub] quest cancelled\n");
        } else if (family == 0x66 && sub == 0x03 && version == 1) { // asked to join a quest: its host's
            // The game sends it to all; its header says whom to (bytes 14..19, as in its replies).
            std::array<std::uint8_t, 6> host = destination;
            if (std::all_of(host.begin(), host.end(), [](std::uint8_t b) { return b == 0xFF; })) {
                std::copy(datagram.begin() + 14, datagram.begin() + 20, host.begin());
            }
            if (!g_quest_has_target || g_quest_target != host) {
                g_quest_in_party = g_quest_has_target = true;
                g_quest_target = host;
                g_quest_join_pending = true;
                g_quest_target_since_us = rt.now_us();
                quest_state_changed(rt);
                hub_log("[hub] requested a place in the quest of %s\n", mac_text(host).c_str());
            }
        }
    }
    // Research (MHF_HUB_TRACE): each game message but the transport's (family 0x60), with its code and first bytes.
    static const bool trace = std::getenv("MHF_HUB_TRACE") != nullptr;
    if (trace && datagram.size() >= 24 && datagram[6] != 0x60) {
        std::string head;
        char hex[4];
        for (std::size_t i = 0; i < datagram.size() && i < 0x60; ++i) {
            std::snprintf(hex, sizeof hex, "%02X", datagram[i]);
            head += hex;
            if (i % 4 == 3) head += ' ';
        }
        hub_log("[hub-trace] sent %zu bytes, code %02X/%02X v%u: %s\n", datagram.size(), datagram[6], datagram[7],
                datagram[5], head.c_str());
    }
    if (datagram.size() == 0xCE && datagram[6] == 0x62 && datagram[7] == 0x01) {
        g_own_appearance.assign(datagram.begin() + 0x18, datagram.end());
    }
}

std::vector<std::uint8_t> hub_message(std::uint8_t type, std::size_t size) {
    std::vector<std::uint8_t> message(8 + size, 0);
    std::copy(Runtime::kAdhocMessageMagic.begin(), Runtime::kAdhocMessageMagic.end(), message.begin());
    message[4] = type;
    message[5] = 1;
    return message;
}

// The figurants live in the hall (lobby_task). Once another overlay is where it was (a quest: game_task), their Players
// and the lobby's queue are gone with it: the figurants are forgotten, and nothing of theirs is touched any more (the
// hooks below run in the executable, in quests too; seen on socom.cc: 4 of 5 games crashed as the quest started).
bool hub_in_lobby(Runtime &rt) {
    // The queue pointer is outside the overlay's code range.
    const mhf::psp::Program *overlay = rt.active_overlay_at(*region::mh_lobby_player_arrive);
    const bool in_lobby = overlay != nullptr && std::string_view(overlay->name).ends_with("_ovl_lobby_task");
    // The quest state lasts through the quest: the party's players keep seeing each other there (its datagrams, the
    // game's broadcasts). It is forgotten once back in the hall. (Forgotten as the hall was left, the party saw nobody
    // in the quest, and a host whose guests left the hall first took in the next player asking for its quest.)
    static bool left_hall = false;
    if (!in_lobby) {
        left_hall = true;
        g_board_pending.clear();
        g_hall_quests.clear();
        if (g_board_open) set_board_open(rt, false);
    } else if (left_hall) {
        left_hall = false;
        // Even a spectator can retain a board cursor or a pending native callback.
        quest_forget(rt);
        hub_log("[hub] back in the hall: quest state forgotten\n");
    }
    if (!in_lobby && !g_figurants.empty()) {
        hub_log("[hub] the hall is gone: %zu figurant(s) forgotten\n", g_figurants.size());
        g_figurants.clear();
        g_card_out = {};
        g_pool_used.fill(false);
        g_bay_owner = -1;
    }
    return in_lobby;
}

// Validate before allocating a slot or refreshing a hunter's last-heard time.
bool valid_figurant_update(std::span<const std::uint8_t> message) {
    if (message.size() < 8 || message[5] != 1) return false;
    if (message[4] == kMessageAppearance) return message.size() >= 8 + kAppearancePayload;
    // The original position packet has 16 payload bytes. Action and quest fields are optional.
    return message[4] == kMessagePosition && message.size() >= 8 + 16;
}

void on_hub_message(Runtime &rt, const std::array<std::uint8_t, 6> &source, std::span<const std::uint8_t> message) {
    if (!hub_in_lobby(rt)) return; // in a quest: figurants are only for the hall
    if (message.size() >= 8 && message[4] == kMessageQuest) {
        if (message[5] != 1) return;
        if (message.size() == 8 && message[6] == 1) {
            // Keep the host heartbeat used by an enrolled guest until it expires.
            for (auto &q : g_hall_quests) if (q.host == source) q.listed = false;
            std::erase_if(g_board_queries, [&](const BoardQuery &q) { return q.peer == source; });
            // A new listing can reuse this MAC before the queue drains. Preserve inbound requests.
            std::erase_if(g_board_pending, [&](const BoardPacket &p) {
                if (p.source != source || p.bytes.size() < 8) return false;
                return p.bytes[7] == 2 || (p.bytes[7] == 5 && p.bytes[5] == 2);
            });
            return;
        }
        auto q = std::find_if(g_hall_quests.begin(), g_hall_quests.end(), [&](const HallQuest &h) { return h.host == source; });
        if (q == g_hall_quests.end()) {
            g_hall_quests.push_back({source, 0});
            q = std::prev(g_hall_quests.end());
            hub_log("[hub] quest heard from %s\n", mac_text(source).c_str());
        }
        q->last_heard_us = rt.now_us();
        q->listed = true;
        return;
    }
    if (!valid_figurant_update(message)) return;
    if (g_departure_lab && g_quest_hosting && !g_departure_committed_at && message[4] == kMessagePosition &&
        message.size() >= 32) {
        observe_departure_member(rt, source, message[30]);
    }
    if (!rt.adhoc_peer_hidden(source)) return; // a player the game shows: the game has its own data
    auto it = std::find_if(g_figurants.begin(), g_figurants.end(), [&](const Figurant &f) { return f.mac == source; });
    if (it == g_figurants.end()) {
        static const std::size_t limit = [] { // research: MHF_HUB_MAX figurants at most
            const char *v = std::getenv("MHF_HUB_MAX");
            return v != nullptr ? static_cast<std::size_t>(std::atoi(v)) : kMaxFigurants;
        }();
        if (g_figurants.size() >= limit) return;
        const auto free = std::find(g_pool_used.begin(), g_pool_used.end(), false);
        if (free == g_pool_used.end() || g_figurant_entry == 0 || g_figurant_models == 0) return; // the pool is full
        *free = true;
        Figurant f;
        f.mac = source;
        f.index = static_cast<std::uint32_t>(free - g_pool_used.begin());
        g_figurants.push_back(std::move(f));
        it = g_figurants.end() - 1;
        hub_log("[hub] figurant %s heard (pool %u)\n", mac_text(source).c_str(), it->index);
    }
    Figurant &f = *it;
    f.last_heard_us = rt.now_us();
    if (message[4] == kMessageAppearance) {
        f.appearance.assign(message.begin() + 8, message.begin() + 8 + kAppearancePayload);
    } else if (message[4] == kMessagePosition) {
        std::memcpy(&f.x, message.data() + 8, 4);
        std::memcpy(&f.y, message.data() + 12, 4);
        std::memcpy(&f.z, message.data() + 16, 4);
        std::memcpy(&f.heading, message.data() + 20, 2);
        if (message.size() >= 8 + 20) {
            f.action_group = message[24];
            f.action_sub = message[25];
            f.run_flag = message[26];
        }
        if (message.size() >= 8 + 24) { // its list row's quest (older copies send 20 bytes: no quest shown)
            if (f.quest_type != message[28] || f.quest_be != message[29] || f.quest_bf != message[30]) {
                hub_log("[hub] figurant %s row: quest state %02X, host %02X, type %02X\n", mac_text(f.mac).c_str(), message[30],
                        message[29], message[28]);
            }
            f.quest_type = message[28];
            f.quest_be = message[29];
            f.quest_bf = message[30];
        }
        f.have_position = f.fresh_position = true;
        ++f.positions_heard;
    }
}

void store_float(psprecomp::GuestMemory &m, std::uint32_t at, float v) {
    std::uint32_t w;
    std::memcpy(&w, &v, 4);
    m.store32(at, w);
}

float load_float(psprecomp::GuestMemory &m, std::uint32_t at) {
    const std::uint32_t w = m.load32(at);
    float v;
    std::memcpy(&v, &w, 4);
    return v;
}

// Slot 5's model memory (the ObjManager tables' 8 entries, sized as slot 0's) and fixed VRAM part, pointed at a
// figurant's own blocks; the tables' states are reset so its files are loaded again into them.
std::uint32_t g_bay_vram = 0;
bool point_bay(psprecomp::GuestMemory &m, std::uint32_t index) {
    if (index >= kMaxFigurants || !g_pool_used[index] || g_bay_owner >= 0) return false;
    if (!g_figurant_models || !g_figurant_vram || !g_extra_fix_vram) return false;
    if (!m.contains(g_figurant_models, kMaxFigurants * kStagingBlockSize) ||
        !m.contains(g_figurant_vram, kMaxFigurants * kPlayerFixVramSize)) return false;
    const auto objects = m.load32(*region::mh_obj_manager);
    const auto block = g_figurant_models + index * kStagingBlockSize;
    if (!map_slot_memory(m, objects, kFigurantSlot, block)) return false;
    g_bay_vram = g_figurant_vram + index * kPlayerFixVramSize;
    return true;
}

// A figurant each frame: shown at full fade (the lobby fades in slots 1-3 only), put at its position once (it is
// created outside the room), and moved by replaying the game's own hall position message.
void show_figurant(Runtime &rt, Context &ctx, Figurant &f) {
    psprecomp::GuestMemory &m = rt.memory();
    const std::uint32_t player = f.player;
    const auto flags = m.load32(player + 4);
    if (flags & 4u) m.store32(player + 4, flags & ~4u);
    m.store8(player + 0x230, std::uint8_t{0xFF});
    const float px = load_float(m, player + 0x200), pz = load_float(m, player + 0x208);
    if (!f.placed || (px - f.x) * (px - f.x) + (pz - f.z) * (pz - f.z) > 800.0f * 800.0f) {
        for (const std::uint32_t field : {0x200u, 0x210u}) {
            store_float(m, player + field, f.x);
            store_float(m, player + field + 4, f.y);
            store_float(m, player + field + 8, f.z);
        }
        f.placed = true;
    }
    if (f.fresh_position) {
        // The handler sets the target and heading, the velocity to get there (0x088D64E0) and the action; the lobby's
        // remote move (0x09AAE308) then walks the hunter and animates it.
        const std::uint32_t message = figurant_entry(f) + 0xD0;
        std::array<std::uint8_t, 0x20> payload{};
        std::memcpy(payload.data() + 0x0C, &f.x, 4);
        std::memcpy(payload.data() + 0x10, &f.z, 4);
        payload[0x14] = static_cast<std::uint8_t>(f.heading);
        payload[0x15] = static_cast<std::uint8_t>(f.heading >> 8);
        payload[0x17] = f.action_group;
        payload[0x18] = f.action_sub;
        payload[0x19] = f.run_flag;
        m.copy_in(message, payload);
        Context call = ctx;
        call.gpr[4] = player;
        call.gpr[5] = message;
        rt.call(call, *region::mh_lobby_remote_moved);
        f.fresh_position = false;
    }
}


// Each frame (PlayerManager::draw) while the lobby exists.
void hub_frame(Runtime &rt, Context &ctx) {
    if (!hub_in_lobby(rt)) return;
    psprecomp::GuestMemory &m = rt.memory();
    const std::uint32_t queue = m.load32(*region::mh_lobby_player_queue_ptr);
    const std::uint32_t manager = m.load32(*region::mh_player_manager);
    const std::uint32_t game = m.load32(*region::mh_game_sys_ptr);
    if (queue == 0 || manager == 0 || game == 0 || !m.contains(manager + 12, 24)) return;
    static std::uint32_t frame = 0;
    ++frame;
    static const bool trace = std::getenv("MHF_HUB_TRACE") != nullptr;
    // This player, for the hidden others.
    const auto local_slot = frame % 4 == 0 && m.contains(game, 0x29) ? m.load8(game + 0x28) : 6;
    const auto self = local_slot < 6 ? m.load32(manager + 12 + local_slot * 4u) : 0u;
    if (self != 0 && m.contains(self, 0x10FC)) {
        std::vector<std::uint8_t> p = hub_message(kMessagePosition, 24);
        m.copy_out(self + 0x40, std::span(p).subspan(8, 12)); // the local hunter moves at +0x40
        const std::uint16_t heading = static_cast<std::uint16_t>(m.load32(self + 0x1F4));
        std::memcpy(p.data() + 20, &heading, 2);
        p[24] = m.load8(self + 0x298); // the lobby action (group, sub) and the flag a hall position message carries
        p[25] = m.load8(self + 0x299);
        p[26] = static_cast<std::uint8_t>(m.load32(self + 0x10F8) & 1);
        // Its own list row: the quest it posted or joined, as the others' lists show it.
        if (const std::uint32_t row = own_row(m); row != 0) {
            p[28] = m.load8(row + 0xB3); // the quest's type: the icon's colour
            p[29] = m.load8(row + 0xBE); // the host marker
            p[30] = m.load8(row + 0xBF); // 3 or 4: a quest
        }
        static std::uint32_t last_sent = 0xFFFFFFFF;
        const std::uint32_t sent = p[28] << 16 | p[29] << 8 | p[30];
        if (sent != last_sent) {
            last_sent = sent;
            hub_log("[hub] own row: quest state %02X, host %02X, type %02X\n", p[30], p[29], p[28]);
        }
        // Research (MHF_HUB_TRACE): the rows of the players this game sees, as the game itself fills them.
        if (trace && frame % 60 == 0) {
            static std::string last_rows;
            std::string rows;
            if (const std::uint32_t table = m.load32(*region::mh_peer_table_ptr); table && m.contains(table, 0xEE4)) {
                const std::int8_t count = static_cast<std::int8_t>(m.load8(table + 0xEE3));
                for (std::int32_t i = 0; i < count && i < 4; ++i) {
                    const std::uint32_t e = table + 0x57C + 0xC8u * static_cast<std::uint32_t>(i);
                    char buf[64];
                    std::snprintf(buf, sizeof buf, " [%d: %02X:%02X state %02X host %02X type %02X]", i, m.load8(e + 4), m.load8(e + 5),
                                  m.load8(e + 0xBF), m.load8(e + 0xBE), m.load8(e + 0xB3));
                    rows += buf;
                }
            }
            if (rows != last_rows) {
                last_rows = rows;
                hub_log("[hub-trace] game's rows:%s\n", rows.c_str());
            }
        }
        // Back in the hall without a quest (left, cancelled or played): out of its party too.
        static bool had_quest = false;
        const bool has_quest = p[30] == 3 || p[30] == 4;
        if (had_quest && !has_quest && !g_quest_departing && (g_quest_hosting || g_quest_in_party)) {
            g_quest_hosting = g_quest_in_party = g_quest_has_target = false;
            g_quest_posted.clear();
            quest_state_changed(rt);
            hub_log("[hub] no quest any more: out of the party\n");
        }
        had_quest = has_quest;
        // Walked away from the board: the hosts it peeked at go back to figurants.
        float here[3];
        std::memcpy(here, p.data() + 8, 12);
        if (g_board_open) {
            const float dx = here[0] - g_board_opened_at[0], dz = here[2] - g_board_opened_at[2];
            if (dx * dx + dz * dz > 60.0f * 60.0f) set_board_open(rt, false);
        } else {
            std::copy(here, here + 3, g_board_opened_at.begin());
        }
        rt.send_adhoc_message(std::move(p));
    }
    if (!g_own_appearance.empty() && frame % 60 == 0) {
        std::vector<std::uint8_t> a = hub_message(kMessageAppearance, kAppearancePayload);
        std::copy(g_own_appearance.begin(), g_own_appearance.end(), a.begin() + 8);
        rt.send_adhoc_message(std::move(a));
    }
    const std::uint64_t now = rt.now_us();
    if (g_quest_hosting && !g_quest_departing && now - g_quest_last_announced >= 750'000) announce_quest(rt, true);
    std::erase_if(g_hall_quests, [&](const HallQuest &q) { return now - q.last_heard_us > kQuestHeardFor; });
    // A departing host withdraws the listing but remains a member during the handshake.
    if (g_quest_has_target && g_quest_departing && !rt.adhoc_peer_present(g_quest_target)) {
        g_quest_departing = g_quest_join_pending = g_quest_has_target = g_quest_in_party = false;
        quest_state_changed(rt);
        hub_log("[hub] departure host disconnected\n");
    }
    if (g_quest_has_target && !g_quest_departing) { // its host no longer says its quest: it is over
        const bool heard = std::any_of(g_hall_quests.begin(), g_hall_quests.end(), [](const HallQuest &q) { return q.host == g_quest_target; });
        if (!heard && now - g_quest_target_since_us > kQuestHeardFor) {
            g_quest_join_pending = g_quest_has_target = g_quest_in_party = false;
            quest_state_changed(rt);
            hub_log("[hub] the quest joined is no longer said: left it\n");
        }
    }
    // Square at the board opens it: up to 3 hosts are seen one way until it is closed (its guide drawn again).
    constexpr std::uint32_t kSquare = 0x8000;
    if (!g_board_open && !g_quest_hosting && g_board_seen_us != 0 && now - g_board_seen_us < 300'000 && region::mh_pad_pressed &&
        (m.load32(*region::mh_pad_pressed) & kSquare) != 0) {
        set_board_open(rt, true);
    } else if (g_board_open && now - g_board_seen_us > 300'000'000) {
        set_board_open(rt, false);
    }
    // Asked to join a quest and given no seat (its host's party is full): the request is given up.
    if (!g_quest_departing && g_quest_in_party && g_quest_has_target && rt.adhoc_peer_hidden(g_quest_target) &&
        now - g_quest_target_since_us > kSeatWaitFor) {
        g_quest_join_pending = g_quest_in_party = g_quest_has_target = false;
        quest_state_changed(rt);
        hub_log("[hub] no seat in the quest of %s: request given up\n", mac_text(g_quest_target).c_str());
    }
    rt.pump_adhoc_messages();
    // Incoming packets may have refreshed last_heard_us during the pump.
    const auto received_at = rt.now_us();
    const std::uint32_t slots = manager + 12;
    const std::uint32_t bay_player = m.load32(slots + kFigurantSlot * 4);
    const std::uint32_t queue_kind = m.load32(queue);
    for (auto it = g_figurants.begin(); it != g_figurants.end();) {
        Figurant &f = *it;
        const bool silent = received_at > f.last_heard_us && received_at - f.last_heard_us > 5'000'000u;
        const bool gone = silent || !rt.adhoc_peer_hidden(f.mac); // gone, or now one the game shows itself
        switch (f.stage) {
        case FigurantStage::Heard:
            if (gone) break;
            // One at a time through the bay: its memory is pointed at this figurant's, then its arrival is queued.
            if (g_bay_owner >= 0 || bay_player != 0 || f.appearance.size() < kAppearancePayload || !f.have_position) break;
            if (!point_bay(m, f.index)) break;
            {
                const std::uint32_t entry = figurant_entry(f);
                std::array<std::uint8_t, 0xC8> data{};
                std::copy(f.mac.begin(), f.mac.end(), data.begin());
                std::copy_n(f.appearance.begin() + 0x02, 0x12, data.begin() + 0x08);
                std::copy_n(f.appearance.begin() + 0x16, 0x9F, data.begin() + 0x20);
                m.copy_in(entry, data);
                Context call = ctx;
                call.gpr[4] = queue;
                call.gpr[5] = kFigurantSlot;
                call.gpr[6] = entry + 0x20;
                rt.call(call, *region::mh_lobby_player_arrive);
            }
            g_bay_owner = static_cast<std::int32_t>(f.index);
            f.stage = FigurantStage::Loading;
            f.settled = 0;
            hub_log("[hub] figurant %s arrives through slot %u (pool %u)\n", mac_text(f.mac).c_str(), kFigurantSlot, f.index);
            break;
        case FigurantStage::Loading:
            if (gone && bay_player != 0) {
                Context call = ctx;
                call.gpr[4] = queue;
                call.gpr[5] = kFigurantSlot;
                // Slot 5 owns this Player. The native leave can delete it synchronously.
                f.player = 0;
                rt.call(call, *region::mh_lobby_player_leave);
                f.stage = FigurantStage::Leaving;
                hub_log("[hub] figurant %s leaves while loading\n", mac_text(f.mac).c_str());
                break;
            }
            // Loaded once slot 5 holds its Player and the lobby's queue is idle for a while: then out of the slot.
            if (bay_player != 0 && m.contains(bay_player, 0x6A0)) {
                f.player = bay_player;
                show_figurant(rt, ctx, f);
                // Its model files all loaded into its memory (ObjManager resource states 3, or no file) and the queue idle.
                const std::uint32_t objects = m.load32(*region::mh_obj_manager);
                bool loaded = objects != 0;
                std::string states;
                for (std::uint32_t piece = 0; loaded && piece < kModelPieces; ++piece) {
                    const std::uint32_t entry = kFigurantSlot * kModelPieces + piece;
                    const std::uint16_t file = m.load16(objects + kObjResourceFiles + entry * 2);
                    const std::uint8_t state = m.load8(objects + kObjResourceStates + entry);
                    states += std::to_string(state);
                    if (file != 0xFFFF && state != 3) loaded = false;
                }
                f.settled = queue_kind == 0 && loaded ? f.settled + 1 : 0;
                if (frame % 30 == 0)
                    hub_log("[hub] figurant %s loading: queue kind %u step %u, slot 5 states %s\n", mac_text(f.mac).c_str(),
                            queue_kind, m.load32(queue + 0x420), states.c_str());
                if (f.settled >= 30) {
                    m.store32(slots + kFigurantSlot * 4, 0);
                    g_bay_owner = -1;
                    f.stage = FigurantStage::Live;
                    hub_log("[hub] figurant %s live (Player 0x%08X), slot %u free again\n", mac_text(f.mac).c_str(), f.player,
                            kFigurantSlot);
                }
            }
            break;
        case FigurantStage::Live:
            if (trace && frame % 300 == 0)
                hub_log("[hub] figurant %s: at (%.0f, %.0f) target (%.0f, %.0f), flags %X, fade %02X, pl_id %u, in slot 5: %s\n",
                        mac_text(f.mac).c_str(), load_float(m, f.player + 0x200), load_float(m, f.player + 0x208), f.x, f.z,
                        m.load32(f.player + 4), m.load8(f.player + 0x230), m.load16(f.player + 0x1E6),
                        bay_player == f.player ? "yes" : "no");
            if (gone) {
                // Back into slot 5, with the bay pointed at its memory, for the lobby to take it away as usual.
                if (g_bay_owner >= 0 || bay_player != 0 || !point_bay(m, f.index)) break;
                m.store32(slots + kFigurantSlot * 4, f.player);
                Context call = ctx;
                call.gpr[4] = queue;
                call.gpr[5] = kFigurantSlot;
                // Slot 5 owns this Player. The native leave can delete it synchronously.
                f.player = 0;
                rt.call(call, *region::mh_lobby_player_leave);
                g_bay_owner = static_cast<std::int32_t>(f.index);
                f.stage = FigurantStage::Leaving;
                hub_log("[hub] figurant %s leaves (%s)\n", mac_text(f.mac).c_str(), silent ? "silent" : "now shown by the game");
                break;
            }
            show_figurant(rt, ctx, f);
            break;
        case FigurantStage::Leaving:
            if (bay_player != 0) break;
            g_bay_owner = -1;
            g_pool_used[f.index] = false;
            hub_log("[hub] figurant %s gone\n", mac_text(f.mac).c_str());
            it = g_figurants.erase(it);
            continue;
        }
        if (f.stage == FigurantStage::Heard && gone) {
            g_pool_used[f.index] = false;
            it = g_figurants.erase(it);
            continue;
        }
        ++it;
    }
}

// PlayerManager::player_mk and yure_move go over the 6 player slots only: figurants out of the slots get the same calls
// (Player::player_modify, which places and poses the model, and the hair's move) right after.
void on_players_modified(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || g_figurants.empty() || !hub_in_lobby(rt)) return;
    psprecomp::GuestMemory &m = rt.memory();
    for (const Figurant &f : g_figurants) {
        if (f.stage != FigurantStage::Live || f.player == 0 || (m.load32(f.player + 4) & 1) == 0) continue;
        Context call = ctx;
        call.gpr[4] = f.player;
        rt.call(call, *region::mh_player_modify);
    }
}
void on_players_hair_moved(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || g_figurants.empty() || !hub_in_lobby(rt)) return;
    psprecomp::GuestMemory &m = rt.memory();
    for (const Figurant &f : g_figurants) {
        if (f.stage != FigurantStage::Live || f.player == 0) continue;
        const std::uint32_t flags = m.load32(f.player + 4);
        if ((flags & 3) != 3 || (m.load32(f.player + 0x410) & 0x200) == 0) continue;
        Context call = ctx;
        call.gpr[4] = f.player;
        rt.call(call, *region::mh_player_move_hair);
    }
}

// Leaving the hall, the game deletes the Players of its 6 slots only: a figurant out of the slots would stay in the
// object list while the next scene is set up. Each is put in an empty slot and deleted by the game first.
void on_players_deleting(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || g_figurants.empty()) return;
    psprecomp::GuestMemory &m = rt.memory();
    const std::uint32_t manager = ctx.gpr[4];
    const std::uint32_t slots = manager + 12;
    for (const Figurant &f : g_figurants) {
        // Only Live figurants have been detached from the native slots.
        // A missing Leaving player may already have been freed by the lobby.
        if (f.stage != FigurantStage::Live || f.player == 0) continue;
        bool in_slot = false;
        for (std::uint32_t i = 0; i < 6; ++i) in_slot = in_slot || m.load32(slots + i * 4) == f.player;
        if (in_slot) continue; // the game deletes it itself
        std::uint32_t free_slot = 6;
        for (std::uint32_t i = 6; i-- > 0;) if (m.load32(slots + i * 4) == 0) { free_slot = i; break; }
        if (free_slot == 6) { hub_log("[hub] no free slot to delete figurant %s\n", mac_text(f.mac).c_str()); continue; }
        m.store32(slots + free_slot * 4, f.player);
        Context call = ctx;
        call.gpr[4] = manager;
        call.gpr[5] = free_slot;
        rt.call(call, *region::mh_player_delete);
        hub_log("[hub] figurant %s deleted with the hall's players\n", mac_text(f.mac).c_str());
    }
    g_figurants.clear();
    g_card_out = {};
    g_pool_used.fill(false);
    g_bay_owner = -1;
}

constexpr std::uint32_t kPeerCount = 0xEE3, kPeerEntries = 0x57C, kPeerEntrySize = 0xC8, kPeerEquipment = 0x40;
// Player Info reads a private table only during the native update and draw calls.
// Keep the network's real peers unchanged, even when the party already fills all three rows.
constexpr std::uint32_t kPeerTableCopy = 0x12D6; // Includes LobbyNet state at +0x12D5 checked by Receive before sending.
std::uint32_t g_peer_shadow = 0, g_peer_table_saved = 0;
std::size_t g_player_info_page = 0;
std::uint32_t g_member_table = 0;

// The figurant's name label: the cockpit looks the name up in the game's peer table, where a figurant is not; the
// lookup is given slot 1 (so the label is drawn) and the name and weapon type are then the figurant's own entry's.
void mark_hall_host(Runtime &rt, Context &ctx, const Figurant *extra);
void draw_hall_population(Runtime &rt, Context &ctx, std::int32_t x, std::int32_t y, unsigned population);
void on_label_name_ready(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || !hub_in_lobby(rt)) return;
    const std::uint32_t player = ctx.gpr[17];
    const auto it = std::find_if(g_figurants.begin(), g_figurants.end(), [&](const Figurant &f) { return f.player == player; });
    if (player == 0) return;
    if (it == g_figurants.end()) {
        mark_hall_host(rt, ctx, nullptr);
        return;
    }
    const std::uint32_t entry = figurant_entry(*it);
    ctx.gpr[19] = entry + 0x08;
    ctx.gpr[23] = rt.memory().load8(entry + 0x88);
    if (it->stage == FigurantStage::Live) mark_hall_host(rt, ctx, &*it);
}

// The cockpit's member list (top right) has a row per peer of the game's table: the figurants get one each too. Its
// frame is sized for the extra rows, and each is drawn by the game's own row function, its peer table pointed for the
// call at a table whose entry 0 is the figurant's entry.
struct MemberRows {
    std::array<const Figurant *, kMaxFigurants> extras{};
    std::uint32_t count = 0;
};
hall::Roster hall_roster(psprecomp::GuestMemory &m, std::uint32_t &self, MemberRows *rows = nullptr);

void on_member_rows(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || !g_member_table || g_peer_table_saved || g_figurants.empty() ||
        !hub_in_lobby(rt) || !rt.memory().contains(g_member_table, kPeerTableCopy)) return;
    std::uint32_t self = 0;
    MemberRows rows;
    hall_roster(rt.memory(), self, &rows);
    ctx.gpr[6] += rows.count;
}
void on_members_done(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || !hub_in_lobby(rt)) return;
    psprecomp::GuestMemory &m = rt.memory();
    const std::uint32_t cockpit = ctx.gpr[19];
    if (g_peer_table_saved || !cockpit || !m.contains(cockpit, 0x52C) || (m.load32(cockpit + 0x528) & 0x2000) != 0) return; // the list is not drawn in that mode
    const std::uint32_t table = m.load32(*region::mh_peer_table_ptr);
    if (table == 0) return;
    const std::uint32_t sp = ctx.gpr[29];
    if (!sp || !m.contains(sp, 0x36)) return;
    const std::int32_t x = static_cast<std::int16_t>(m.load16(sp + 0x30));
    const std::int32_t y = static_cast<std::int16_t>(m.load16(sp + 0x32));
    std::uint32_t self = 0;
    MemberRows rows;
    const auto roster = hall_roster(m, self, &rows);
    if (!self) return;
    draw_hall_population(rt, ctx, x, y, static_cast<unsigned>(roster.count + 1));
    if (!rows.count || !g_member_table || !m.contains(g_member_table, kPeerTableCopy)) return;
    const std::uint32_t height = m.load16(sp + 0x34);
    std::uint32_t row = ctx.gpr[18];
    // A figurant's row shows its quest as its own game's list does: the row drawer shows an icon when the row's +0xBF is
    // 3 or 4, of the colour of the quest type at the row's own +0xB3 (+0xBE picks the icon's variant). Each player sends
    // the three bytes of its own row with its position.
    // Research (MHF_HUB_TRACE): the first entry's state, as it changes.
    static const bool trace = std::getenv("MHF_HUB_TRACE") != nullptr;
    if (trace) {
        static std::uint16_t last_state = 0xFFFF;
        const std::uint16_t first_state = static_cast<std::uint16_t>(m.load8(table + 0x57C + 0xBE) << 8 | m.load8(table + 0x57C + 0xBF));
        if (first_state != last_state) {
            last_state = first_state;
            hub_log("[hub-trace] first member row state +0xBE %02X, +0xBF %02X, type +0xB3 %02X\n", first_state >> 8, first_state & 0xFF, m.load8(table + 0x57C + 0xB3));
        }
    }
    // A table based at figurant_entry - kPeerEntries would put the count
    // inside another hunter's data or beyond the end of the entry pool.
    m.store8(g_member_table + kPeerCount, 0);
    for (std::uint32_t i = 0; i < rows.count; ++i) {
        const auto &f = *rows.extras[i];
        std::array<std::uint8_t, kPeerEntrySize> row_data;
        m.copy_out(figurant_entry(f), row_data);
        row_data[0xB3] = f.quest_type;
        row_data[0xBE] = f.quest_be;
        row_data[0xBF] = f.quest_bf == 3 || f.quest_bf == 4 ? f.quest_bf : 1;
        m.copy_in(g_member_table + kPeerEntries, row_data);
        m.store32(*region::mh_peer_table_ptr, g_member_table);
        Context call = ctx;
        call.gpr[4] = cockpit;
        call.gpr[5] = static_cast<std::uint32_t>(x);
        call.gpr[6] = static_cast<std::uint32_t>(static_cast<std::int32_t>(y + height * row));
        call.gpr[7] = 0;
        call.gpr[8] = 0;
        rt.call(call, *region::mh_member_list_row);
        m.store32(*region::mh_peer_table_ptr, table);
        ++row;
    }
}

hall::Roster hall_roster(psprecomp::GuestMemory &m, std::uint32_t &self, MemberRows *rows) {
    if (rows) rows->count = 0;
    self = 0;
    if (!region::mh_hall_local_mac || !m.contains(*region::mh_hall_local_mac, 6)) return {};
    const auto table = m.load32(*region::mh_peer_table_ptr);
    if (!table || !m.contains(table, kPeerTableCopy)) return {};
    const auto count = m.load8(table + kPeerCount);
    if (!count || count > 4) return {};
    const auto read_mac = [&](std::uint32_t address) {
        hall::Mac mac{};
        m.copy_out(address, mac);
        return mac;
    };
    const auto local = read_mac(*region::mh_hall_local_mac);
    hall::Roster roster;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto entry = table + kPeerEntries + i * kPeerEntrySize;
        const auto mac = read_mac(entry);
        if (mac == local) self = entry;
        else roster.add(mac, entry);
    }
    if (!self) return {};
    for (const Figurant &f : g_figurants) {
        if (f.stage != FigurantStage::Live || f.mac == local) continue;
        // Only draw the winner of each MAC, including during native handover.
        const auto before = roster.count;
        roster.add(f.mac, figurant_entry(f));
        if (rows && roster.count > before) rows->extras[rows->count++] = &f;
    }
    return roster;
}

// Separate guest storage for the counter and each label. Never edit a peer entry.
constexpr std::uint32_t kHudNameBytes = 20, kHudCounterBytes = 8;
constexpr std::uint32_t kHallHudBytes = kHudCounterBytes + (4 + kMaxFigurants) * kHudNameBytes;
std::uint32_t g_hall_hud = 0;

void mark_hall_host(Runtime &rt, Context &ctx, const Figurant *extra) {
    auto &m = rt.memory();
    if (!g_hall_hub || !g_hall_hud || g_peer_table_saved || !region::mh_hall_local_mac ||
        !m.contains(g_hall_hud, kHallHudBytes) || !m.contains(*region::mh_hall_local_mac, 6)) return;
    const auto name = ctx.gpr[19];
    hall::Mac mac{}, local{};
    std::uint32_t slot = 0;
    if (extra) {
        if (extra->index >= kMaxFigurants || !g_pool_used[extra->index] ||
            extra->stage != FigurantStage::Live || name != figurant_entry(*extra) + 8) return;
        slot = 4 + extra->index;
        mac = extra->mac;
    } else {
        const auto table = m.load32(*region::mh_peer_table_ptr);
        if (!table || !m.contains(table, kPeerTableCopy)) return;
        const auto count = m.load8(table + kPeerCount);
        if (count > 4) return;
        for (; slot < count; ++slot)
            if (name == table + kPeerEntries + slot * kPeerEntrySize + 8) break;
        if (slot == count) return;
        m.copy_out(name - 8, mac);
    }
    m.copy_out(*region::mh_hall_local_mac, local);
    const auto now = rt.now_us();
    const bool hosting = mac == local ? g_quest_hosting && !g_quest_departing :
        std::any_of(g_hall_quests.begin(), g_hall_quests.end(), [&](const HallQuest &q) {
            return q.host == mac && q.listed && now - q.last_heard_us <= kQuestHeardFor;
        });
    if (!hosting || !m.contains(name, 18)) return;
    std::array<std::uint8_t, kHudNameBytes> label{'*', ' '};
    for (std::uint32_t i = 0; i < 18; ++i) {
        label[i + 2] = m.load8(name + i);
        if (label[i + 2] != 0) continue;
        if (!i) return;
        const auto address = g_hall_hud + kHudCounterBytes + slot * kHudNameBytes;
        m.copy_in(address, label);
        ctx.gpr[19] = address;
        return;
    }
}

void draw_hall_population(Runtime &rt, Context &ctx, std::int32_t x, std::int32_t y, unsigned population) {
    auto &m = rt.memory();
    if (!g_hall_hub || !g_hall_hud || g_peer_table_saved || !region::mh_hall_local_mac ||
        !region::mh_font_ptr || !region::mh_font_print_at || !m.contains(g_hall_hud, kHallHudBytes) ||
        !m.contains(*region::mh_hall_local_mac, 6) || x < 48 || x > 480 || y < 0 || y > 256) return;
    const auto font = m.load32(*region::mh_font_ptr);
    if (!font) return;
    char text[kHudCounterBytes]{};
    std::snprintf(text, sizeof(text), "%u/20", population);
    m.copy_in(g_hall_hud, std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t *>(text), sizeof(text)));
    Context call = ctx;
    call.gpr[4] = font;
    call.gpr[5] = static_cast<std::uint32_t>(x - 48);
    call.gpr[6] = static_cast<std::uint32_t>(y);
    call.gpr[7] = g_hall_hud; // numeric literal, no format arguments
    rt.call(call, *region::mh_font_print_at);
}
using Gift = hall::Gift;
static constexpr std::uint32_t kOfferMac = 0xAD, kOfferItem = 0xB4, kOfferCat = 0x9C;
static constexpr std::uint8_t kOffer = 1, kAccept = 2, kReceipt = 3, kWithdraw = 4;

Figurant *gift_peer(const hall::Mac &mac) {
    for (auto &f : g_figurants) {
        if (f.stage == FigurantStage::Live && f.mac == mac) return &f;
    }
    return nullptr;
}

void send_gift(Runtime &rt, const hall::Mac &to, std::uint8_t phase, const Gift &gift) {
    const auto length = Gift::length(gift.kind);
    auto msg = hub_message('T', 4 + length);
    msg[6] = phase;
    msg[7] = gift.kind;
    std::memcpy(msg.data() + 8, &gift.id, 4);
    std::copy_n(gift.data.begin(), length, msg.begin() + Gift::header);
    rt.send_adhoc_message_to(to, std::move(msg));
}

void gift_message(Runtime &rt, const hall::Mac &source, std::span<const std::uint8_t> msg) {
    if (msg.size() < Gift::header || msg[5] != 1 || msg.size() != Gift::header + Gift::length(msg[7]) ||
        !hub_in_lobby(rt) || !rt.adhoc_peer_hidden(source)) return;
    auto *f = gift_peer(source);
    if (!f) return;
    auto &s = f->exchange;
    Gift g;
    g.kind = msg[7];
    std::memcpy(&g.id, msg.data() + 8, 4);
    std::copy(msg.begin() + Gift::header, msg.end(), g.data.begin());
    g.time = rt.now_us();
    if (!g.valid()) return;
    if (msg[6] == kOffer && g.request()) {
        if (g.id == s.received || (s.offer.fresh(g.time) && static_cast<std::int32_t>(g.id - s.offer.id) < 0)) return;
        if (s.offer.id != g.id) hub_log("[gift] offer %u from %s type %u\n", g.id, mac_text(source).c_str(), g.kind);
        s.offer = g;
    } else if (msg[6] == kWithdraw && g.matches(s.offer)) {
        s.received = g.id; // also ignore a late duplicate of this withdrawn offer
        s.offer = {};
    } else if (msg[6] == kAccept && g.request()) {
        if (s.reply.fresh(g.time) && s.reply.answers(g)) {
            send_gift(rt, source, kReceipt, s.reply);
        } else if (s.sent.fresh(g.time) && g.matches(s.sent)) {
            s.accept = g;
        }
    } else if (msg[6] == kReceipt && s.waiting.fresh(g.time) && g.answers(s.waiting)) {
        s.delivery = g;
    }
}

// Draw and select the same three hunters. Keep the native Give menu's extra cancel row.
std::size_t g_give_page = 0, g_receive_page = 0;
void on_give_list(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || g_figurants.empty() || !hub_in_lobby(rt) || !region::mh_pad_pressed) return;
    const auto buttons = rt.memory().load32(*region::mh_pad_pressed);
    const int direction = int((buttons & 0x200) != 0) - int((buttons & 0x100) != 0);
    if (!direction || ctx.gpr[18] != 0) return;
    std::uint32_t self = 0;
    const auto roster = hall_roster(rt.memory(), self);
    g_give_page = roster.page(g_give_page, direction, nullptr);
    rt.memory().store8(ctx.gpr[16] + 0x587, 0);
    hub_log("[gift] Give page %zu\n", g_give_page + 1);
}
void on_give_peer(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || g_figurants.empty() || g_peer_table_saved || !hub_in_lobby(rt)) return;
    auto &m = rt.memory();
    const auto caller = m.load32(ctx.gpr[29] + 0x1C);
    switch (caller) {
    case 0x08829D10: case 0x0882A8C8: // names and eligibility
    case 0x0881D570: case 0x0881D618: // item
    case 0x0883CE88: case 0x0883CF50: // comrade
        break;
    default: return;
    }
    std::uint32_t self = 0;
    const auto roster = hall_roster(m, self);
    g_give_page = roster.page(g_give_page, 0, nullptr);
    const auto index = g_give_page * hall::Roster::rows + ctx.gpr[18];
    ctx.gpr[2] = index < roster.count ? roster.hunters[index].entry : 0;
    if (ctx.gpr[2] && gift_peer(roster.hunters[index].mac) && !m.load8(ctx.gpr[2] + 0xBF)) {
        // The extra entry has no network state. 0882A8B8 treats a zero state as an empty row.
        m.store8(ctx.gpr[2] + 0xBF, 1);
    }
}

// Only the Receive menu borrows the table. The actual game still has exactly its quest peers.
void receive_menu(Runtime &rt, Context &ctx, bool update) {
    if (!g_hall_hub || !g_peer_shadow || g_peer_table_saved || g_figurants.empty() || !hub_in_lobby(rt)) return;
    auto &m = rt.memory();
    const auto table = m.load32(*region::mh_peer_table_ptr);
    const auto cockpit = ctx.gpr[4];
    std::uint32_t self = 0;
    const auto roster = hall_roster(m, self);
    if (!self || !cockpit || !roster.count || !m.contains(cockpit, 0x580) ||
        !m.contains(g_peer_shadow, kPeerTableCopy)) return;
    const auto buttons = update && !m.load8(cockpit + 0x57E) && region::mh_pad_pressed ? m.load32(*region::mh_pad_pressed) : 0u;
    const int direction = int((buttons & 0x200) != 0) - int((buttons & 0x100) != 0);
    g_receive_page = roster.page(g_receive_page, direction, nullptr);
    const auto first = g_receive_page * hall::Roster::rows;
    const auto rows = std::min(hall::Roster::rows, roster.count - first);
    if (direction) m.store8(cockpit + 0x57F, 0);
    std::array<std::uint8_t, kPeerTableCopy> copy{};
    m.copy_out(table, copy);
    auto entries = std::span(copy).subspan(kPeerEntries);
    m.copy_out(self, entries.first(kPeerEntrySize));
    for (std::size_t i = 0; i < rows; ++i) {
        const auto &h = roster.hunters[first + i];
        auto row = entries.subspan((i + 1) * kPeerEntrySize, kPeerEntrySize);
        m.copy_out(h.entry, row);
        auto *f = gift_peer(h.mac);
        if (!f || h.entry != figurant_entry(*f)) continue;
        const auto &offer = f->exchange.offer;
        std::fill_n(row.begin() + kOfferMac, 6, 0);
        std::fill_n(row.begin() + kOfferItem, 4, 0);
        if (!offer.fresh(rt.now_us())) continue;
        m.copy_out(*region::mh_hall_local_mac, row.subspan(kOfferMac, 6));
        std::copy_n(offer.data.begin(), Gift::length(offer.kind), row.begin() + (offer.kind == Gift::item ? kOfferItem : kOfferCat));
    }
    copy[kPeerCount] = static_cast<std::uint8_t>(rows + 1);
    m.copy_in(g_peer_shadow, copy);
    g_peer_table_saved = table;
    m.store32(*region::mh_peer_table_ptr, g_peer_shadow);
}
void on_receive_input(Runtime &rt, Context &ctx) { receive_menu(rt, ctx, true); }
void on_receive_draw(Runtime &rt, Context &ctx) { receive_menu(rt, ctx, false); }

// Capture only native accepts and receipts. A receipt must belong to the offer we are
// processing, and an accept must match the data that the player just confirmed.
struct GiftDispatch {
    hall::Mac source{};
    Gift gift{};
};
const GiftDispatch *g_dispatch = nullptr;
void on_gift_send(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || !ctx.gpr[17] || !hub_in_lobby(rt)) return;
    auto &m = rt.memory();
    Gift g;
    g.kind = static_cast<std::uint8_t>(ctx.gpr[22]);
    const auto size = Gift::length(g.kind);
    if (!size) return;
    hall::Mac target{};
    m.copy_out(ctx.gpr[17], target);
    auto *f = gift_peer(target);
    if (!f || !rt.adhoc_peer_hidden(target)) return;
    auto &s = f->exchange;
    g.time = rt.now_us();
    m.copy_out(ctx.gpr[20] + 12, std::span(g.data).first(size));
    if (g.request()) {
        g.id = s.offer.id;
        if (!s.offer.fresh(g.time) || !g.matches(s.offer)) return;
        s.waiting = g;
        s.retry = g.time;
        send_gift(rt, target, kAccept, g);
    } else {
        if (!g_dispatch || g_dispatch->source != target) return;
        g.id = g_dispatch->gift.id;
        if (!g.answers(g_dispatch->gift)) return;
        s.reply = g;
        send_gift(rt, target, kReceipt, g);
    }
    hub_log("[gift] sent type %u to %s, id %u\n", g.kind, mac_text(target).c_str(), g.id);
}
void on_gift_name(Runtime &, Context &ctx) {
    if (!ctx.gpr[2] && g_dispatch && g_dispatch->gift.kind == Gift::cat) {
        if (auto *f = gift_peer(g_dispatch->source)) ctx.gpr[2] = figurant_entry(*f);
    }
}
// Native Give cancels every frame if the recipient leaves. A live figurant
// is still here even though its MAC is absent from the quest peer table.
void on_gift_present(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || ctx.gpr[4] || g_figurants.empty()) return;
    hall::Mac target{};
    rt.memory().copy_out(ctx.gpr[16] + 0x5CE, target);
    if (gift_peer(target) && rt.adhoc_peer_hidden(target)) ctx.gpr[4] = 1;
}
void on_gift_read(Runtime &rt, Context &ctx) {
    if (!g_dispatch) return;
    const auto &g = g_dispatch->gift;
    auto &m = rt.memory();
    const auto from = ctx.gpr[29] + 0xE8;
    const auto body = from + 0x20;
    m.copy_in(from, g_dispatch->source);
    m.store32(body, g.kind);
    hall::Mac self{};
    m.copy_out(*region::mh_hall_local_mac, self);
    m.copy_in(body + 4, self);
    m.copy_in(body + 12, std::span(g.data).first(Gift::length(g.kind)));
}

void dispatch_gift(Runtime &rt, Context &ctx, const hall::Mac &source, const Gift &g) {
    if (g_dispatch || !region::mh_hall_gift_dispatch || !g_card_scratch) return;
    auto &m = rt.memory();
    const auto scratch = g_card_scratch + hall::Card::size + 8;
    const auto table = m.load32(*region::mh_peer_table_ptr);
    if (!table || !m.contains(table, kPeerTableCopy)) return;
    // 0889B1A4 receives a copy of the message context. Its third word is LobbyNet.
    for (unsigned i = 0; i < 20; i += 4) m.store32(scratch + i, i == 8 ? table : 0);
    const GiftDispatch call_data{source, g};
    Context call = ctx;
    call.gpr[4] = scratch;
    g_dispatch = &call_data;
    rt.call(call, *region::mh_hall_gift_dispatch);
    g_dispatch = nullptr;
    hub_log("[gift] dispatched type %u from %s, id %u\n", g.kind, mac_text(source).c_str(), g.id);
}

void gift_frame(Runtime &rt, Context &ctx) {
    if (g_peer_table_saved || !g_card_scratch || !region::mh_hall_local_mac) return;
    auto &m = rt.memory();
    std::uint32_t self = 0;
    (void)hall_roster(m, self);
    if (!self) return;
    const auto now = rt.now_us();
    hall::Mac recipient{};
    m.copy_out(self + kOfferMac, recipient);
    for (auto &f : g_figurants) {
        if (f.stage != FigurantStage::Live || !rt.adhoc_peer_hidden(f.mac)) continue;
        auto &s = f.exchange;
        if (recipient == f.mac) {
            Gift offer;
            offer.kind = m.load16(self + kOfferItem) ? Gift::item : Gift::cat;
            m.copy_out(self + (offer.kind == Gift::item ? kOfferItem : kOfferCat),
                       std::span(offer.data).first(Gift::length(offer.kind)));
            offer.id = s.sent.id;
            if (!offer.id || !offer.matches(s.sent)) {
                offer.id = static_cast<std::uint32_t>(now) | 1u;
                s.sent = offer;
                hub_log("[gift] offering type %u to %s, id %u\n", offer.kind, mac_text(f.mac).c_str(), offer.id);
            }
            if (!s.sent.time || now - s.sent.time > 300'000) {
                s.sent.time = now;
                send_gift(rt, f.mac, kOffer, s.sent);
            }
            if (s.accept.fresh(now) && s.accept.matches(s.sent)) {
                const auto request = s.accept;
                s.accept = {};
                dispatch_gift(rt, ctx, f.mac, request);
                s.sent = {};
            }
        } else {
            if (s.sent.id) send_gift(rt, f.mac, kWithdraw, s.sent);
            s.sent = s.accept = {};
        }
        if (s.waiting.fresh(now)) {
            if (s.delivery.answers(s.waiting)) {
                const auto response = s.delivery;
                s.received = response.id;
                s.offer = s.waiting = s.delivery = {};
                dispatch_gift(rt, ctx, f.mac, response);
            } else if (now - s.retry > 400'000) {
                s.retry = now;
                send_gift(rt, f.mac, kAccept, s.waiting);
            }
        }
    }
}

// Guild Card -> Give. Only the current page can be checked. Never replace a checked
// row when the roster changes. Its MAC stays attached until the player leaves the menu.
std::size_t g_card_page = 0;
void card_list(Runtime &rt, Context &ctx, bool open) {
    if (!g_hall_hub || !hub_in_lobby(rt)) return;
    auto &m = rt.memory();
    const auto menu = ctx.gpr[18];
    if (!menu || !m.contains(menu, 0x88)) return;
    if (open) {
        g_card_page = 0;
        g_card_out = {};
    }
    const auto pressed = region::mh_pad_pressed ? m.load32(*region::mh_pad_pressed) : 0u;
    const int direction = int((pressed & 0x200) != 0) - int((pressed & 0x100) != 0);
    if (!open && (!direction || m.load32(menu + 0x80) != 0)) return;
    std::uint32_t self = 0;
    const auto roster = hall_roster(m, self);
    if (roster.count == 0 || (open && g_figurants.empty())) return;
    g_card_page = roster.page(g_card_page, open ? 0 : direction, nullptr);
    m.store8(menu + 0x11, 0);
    for (std::size_t i = 0; i < hall::Roster::rows; ++i) {
        const auto row = menu + 0x2C + 0x1C * static_cast<std::uint32_t>(i);
        const auto index = g_card_page * hall::Roster::rows + i;
        if (index >= roster.count) {
            m.store16(row, 0);
            continue;
        }
        const auto &h = roster.hunters[index];
        std::array<std::uint8_t, 18> name{};
        m.copy_out(h.entry + 8, name);
        m.store16(row, m.load8(h.entry + 0xBF) == 5 ? 3 : 1);
        m.store16(row + 2, 0);
        m.copy_in(row + 4, name);
        m.copy_in(row + 0x16, h.mac);
    }
    hub_log("[hub] Guild Card page %zu, %zu hunters\n", g_card_page + 1, roster.count);
}
void on_card_open(Runtime &rt, Context &ctx) { card_list(rt, ctx, true); }
void on_card_input(Runtime &rt, Context &ctx) { card_list(rt, ctx, false); }

void card_send(Runtime &rt, CardTarget &t) {
    for (std::size_t i = 0; i < hall::Card::parts; ++i) {
        auto msg = hub_message('G', 4 + hall::Card::length(i));
        msg[6] = static_cast<std::uint8_t>(i);
        std::memcpy(msg.data() + 8, &t.card.id, 4);
        std::copy_n(t.card.bytes.data() + i * hall::Card::chunk, hall::Card::length(i), msg.data() + hall::Card::header);
        rt.send_adhoc_message_to(t.mac, std::move(msg));
    }
    t.card.last = rt.now_us();
}

void on_card_target(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || ctx.gpr[3] != 2 || ctx.gpr[20] >= g_card_out.size() || !hub_in_lobby(rt)) return;
    auto &m = rt.memory();
    hall::Mac target{};
    m.copy_out(ctx.gpr[19] + 0x16, target);
    if (!rt.adhoc_peer_hidden(target)) return; // the game's own transfer between native peers
    ctx.gpr[3] = 0; // skip only this iteration of the native send loop
    const auto game = m.load32(*region::mh_game_sys_ptr);
    if (!game || !m.contains(game + 0x67758, hall::Card::size)) return;
    auto &t = g_card_out[ctx.gpr[20]];
    t = {};
    t.mac = target;
    t.card.id = static_cast<std::uint32_t>(rt.now_us()) | 1u;
    m.copy_out(game + 0x67758, t.card.bytes);
    card_send(rt, t);
    hub_log("[hub] Guild Card to %s, transfer %u\n", mac_text(target).c_str(), t.card.id);
}
void on_card_wait(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || !hub_in_lobby(rt)) return;
    auto &m = rt.memory();
    for (std::size_t i = 0; i < g_card_out.size(); ++i) {
        auto &t = g_card_out[i];
        if (!t.card.id) continue;
        const auto row = ctx.gpr[18] + 0x2C + 0x1C * static_cast<std::uint32_t>(i);
        hall::Mac mac{};
        m.copy_out(row + 0x16, mac);
        if (mac != t.mac || m.load16(row) != 2) { t = {}; continue; }
        if (t.card.result) {
            hub_log("[hub] Guild Card receipt from %s, native result %u\n", mac_text(mac).c_str(), t.card.result);
            // 088FC724 records the result only for the selected recipient. Zero is a native refusal.
            if (t.card.result != 0xFF) m.store16(row + 2, t.card.result);
            t = {};
        } else if (rt.now_us() - t.card.last > 800'000 && rt.adhoc_peer_hidden(mac)) {
            card_send(rt, t);
        }
    }
}

void card_message(Runtime &rt, const hall::Mac &source, std::span<const std::uint8_t> msg) {
    if (msg.size() < hall::Card::header || msg[5] != 1 || !hub_in_lobby(rt)) return;
    std::uint32_t id = 0;
    std::memcpy(&id, msg.data() + 8, 4);
    if (msg[6] == hall::Card::parts) {
        if (msg.size() != hall::Card::header || (msg[7] > 3 && msg[7] != 0xFF)) return;
        for (auto &t : g_card_out) {
            if (id && t.mac == source && t.card.id == id) t.card.result = msg[7];
        }
        return;
    }
    for (Figurant &f : g_figurants) {
        if (f.mac != source || f.stage != FigurantStage::Live) continue;
        auto &c = f.card;
        if (c.take(id, msg[6], msg.subspan(hall::Card::header), rt.now_us()) && c.mask == hall::Card::complete)
            f.card_reply = true;
        break;
    }
}

// Deliver complete cards on the game thread, in order, through the same receiver as 64/04.
// Never let a datagram supply addresses or a copy length. Retry a lost receipt without importing twice.
void card_frame(Runtime &rt, Context &ctx) {
    if (!g_card_scratch || !region::mh_hall_card_ptr || !region::mh_hall_card_receive) return;
    auto &m = rt.memory();
    for (auto &f : g_figurants) {
        if (!f.card_reply || f.card.mask != hall::Card::complete || f.stage != FigurantStage::Live) continue;
        const auto object = m.load32(*region::mh_hall_card_ptr);
        if (!object || !m.contains(object, 0xA729) || m.load8(object) != 0) return;
        auto &c = f.card;
        if (!c.result) {
            m.copy_in(g_card_scratch, c.bytes);
            m.copy_in(g_card_scratch + hall::Card::size, f.mac);
            for (std::uint32_t i = 0; i < hall::Card::parts; ++i) {
                Context call = ctx;
                call.gpr[4] = object;
                call.gpr[5] = g_card_scratch + hall::Card::size;
                call.gpr[6] = g_card_scratch + 0x248; // GameSys + 0x679A0
                call.gpr[7] = g_card_scratch + i * 0x2E0;
                call.gpr[8] = i;
                call.gpr[9] = c.id;
                call.gpr[10] = call.gpr[11] = 0;
                rt.call(call, *region::mh_hall_card_receive);
                c.result = call.gpr[2] ? static_cast<std::uint8_t>(call.gpr[2]) : 0xFF;
                if (c.result == 0xFF || c.result == 3) break;
            }
            hub_log("[hub] Guild Card from %s, transfer %u, native result %u\n", mac_text(f.mac).c_str(), c.id, c.result);
        }
        auto reply = hub_message('G', 4);
        reply[6] = hall::Card::parts;
        reply[7] = c.result;
        std::memcpy(reply.data() + 8, &c.id, 4);
        rt.send_adhoc_message_to(f.mac, std::move(reply));
        f.card_reply = false;
    }
}

void player_info_begin(Runtime &rt, Context &ctx, bool update) {
    if (!g_hall_hub || !region::mh_hall_local_mac || !g_peer_shadow || g_peer_table_saved ||
        g_figurants.empty() || !hub_in_lobby(rt)) return;
    auto &m = rt.memory();
    const auto table = m.load32(*region::mh_peer_table_ptr);
    const auto cockpit = ctx.gpr[4];
    if (!table || !m.contains(table, kPeerTableCopy) || !cockpit || !m.contains(cockpit, 0x1178)) return;
    const auto count = m.load8(table + kPeerCount);
    std::uint32_t self = 0;
    const auto roster = hall_roster(m, self);
    if (!self || roster.count + 1 <= count || !m.contains(g_peer_shadow, kPeerTableCopy)) return;

    // 0883A8A4 stores the selected MAC at +0x1172. Follow it if another hunter leaves.
    const bool status = m.load8(cockpit + 0x57E) == 1;
    hall::Mac selected{};
    m.copy_out(cockpit + 0x1172, selected);
    const auto buttons = update && !status && region::mh_pad_pressed ? m.load32(*region::mh_pad_pressed) : 0u;
    const int direction = int((buttons & 0x200) != 0) - int((buttons & 0x100) != 0);
    g_player_info_page = roster.page(g_player_info_page, direction, status ? &selected : nullptr);
    const auto first = g_player_info_page * hall::Roster::rows;
    const auto rows = std::min(hall::Roster::rows, roster.count - first);
    if (update && !status && (direction || m.load8(cockpit + 0x57F) >= rows)) m.store8(cockpit + 0x57F, 0);
    if (direction) hub_log("[hub] Player Info page %zu, %zu rows, %zu other hunters\n", g_player_info_page + 1, rows, roster.count);

    std::array<std::uint8_t, kPeerTableCopy> copy{};
    m.copy_out(table, copy);
    auto entries = std::span(copy).subspan(kPeerEntries);
    m.copy_out(self, entries.first(kPeerEntrySize));
    for (std::size_t i = 0; i < rows; ++i) {
        m.copy_out(roster.hunters[first + i].entry, entries.subspan((i + 1) * kPeerEntrySize, kPeerEntrySize));
    }
    copy[kPeerCount] = static_cast<std::uint8_t>(rows + 1);
    m.copy_in(g_peer_shadow, copy);
    g_peer_table_saved = table;
    m.store32(*region::mh_peer_table_ptr, g_peer_shadow);
}
void on_player_info_update(Runtime &rt, Context &ctx) { player_info_begin(rt, ctx, true); }
void on_player_info_draw(Runtime &rt, Context &ctx) { player_info_begin(rt, ctx, false); }
void on_player_info_end(Runtime &rt, Context &) {
    if (g_peer_table_saved == 0) return;
    // A native disconnect may already have cleared or replaced the table.
    auto &m = rt.memory();
    if (m.load32(*region::mh_peer_table_ptr) == g_peer_shadow)
        m.store32(*region::mh_peer_table_ptr, g_peer_table_saved);
    g_peer_table_saved = 0;
}

// The label loop goes past the game's 6 player slots (mh_label_players_bound): index 6 on are the figurants out of the
// slots, whose Player the loop gets here instead of getPlayer's 0.
void on_label_player(Runtime &rt, Context &ctx) {
    if (!g_hall_hub || ctx.gpr[18] < 6 || g_figurants.empty() || !hub_in_lobby(rt)) return;
    std::uint32_t k = ctx.gpr[18] - 6;
    for (const Figurant &f : g_figurants) {
        if (f.stage != FigurantStage::Live) continue;
        if (k-- == 0) {
            ctx.gpr[2] = f.player;
            return;
        }
    }
}

// Clone test: the lobby fades in and shows only the hunters of slots 1-3 (SKIP_DRAW, drawFlags bit 4, stays set on others).
// Right before PlayerManager::draw queues the player list, the clone is shown at full fade.
void on_player_draw(Runtime &rt, Context &ctx) {
    if (g_hub_set_up) g_hall_hub = rt.adhoc_hub_on(); // the last hall joined, kept while it is left
    if (g_hall_hub) {
        hub_frame(rt, ctx);
        if (!g_figurants.empty()) { card_frame(rt, ctx); gift_frame(rt, ctx); }
    }
    if (!clone_test()) return;
    psprecomp::GuestMemory &m = rt.memory();
    const std::uint32_t manager = m.load32(*region::mh_player_manager);
    if (manager == 0 || !m.contains(manager + 12, 24)) return;
    const std::uint32_t clone = m.load32(manager + 12 + clone_slot() * 4);
    if (clone == 0 || !m.contains(clone, 0x240)) return;
    // A remote hunter's network state is the block at +0x650: target position (+0x650/+0x658), velocity (+0x660/+0x668),
    // a counter (+0x670) and a state (+0x684: 1 standing, 2 moving). The clone gets the source hunter's block, its target
    // 80 units aside (MHF_HALL_CLONE_SOURCE, slot 1 by default), and the game moves and animates it like a remote hunter.
    const std::uint32_t source_slot = clone_source_slot();
    const std::uint32_t source = m.load32(manager + 12 + source_slot * 4);
    if (source != 0 && m.contains(source, 0x6A0)) {
        for (std::uint32_t b = 0x650; b < 0x690; b += 4) m.store32(clone + b, m.load32(source + b));
        float x;
        const std::uint32_t xs = m.load32(source + 0x650);
        std::memcpy(&x, &xs, 4);
        x += 80.0f;
        std::uint32_t moved;
        std::memcpy(&moved, &x, 4);
        m.store32(clone + 0x650, moved);
        // Created outside the room, the clone never reaches its target: when it is far from it, put it there.
        float cx, cz, tz;
        const std::uint32_t cxs = m.load32(clone + 0x200), czs = m.load32(clone + 0x208), tzs = m.load32(clone + 0x658);
        std::memcpy(&cx, &cxs, 4);
        std::memcpy(&cz, &czs, 4);
        std::memcpy(&tz, &tzs, 4);
        if ((cx - x) * (cx - x) + (cz - tz) * (cz - tz) > 500.0f * 500.0f) {
            for (std::uint32_t field : {0x200u, 0x210u}) {
                m.store32(clone + field, moved);
                m.store32(clone + field + 4, m.load32(clone + 0x654));
                m.store32(clone + field + 8, tzs);
            }
            hub_log("[hub] clone put at its target (%.0f, %.0f)\n", x, tz);
        }
    }
    static std::uint32_t calls = 0;
    if (++calls % 300 == 1) {
        float v[8];
        const std::uint32_t at[8] = {source + 0x200, source + 0x204, source + 0x208, source + 0x220,
                                     clone + 0x200, clone + 0x204, clone + 0x208, clone + 0x220};
        for (int k = 0; k < 8; ++k) {
            const std::uint32_t w = source != 0 || k >= 4 ? m.load32(at[k]) : 0;
            std::memcpy(&v[k], &w, 4);
        }
        hub_log("[hub] draw hook %u: +0x280 %02X/%02X, +0x299 %02X/%02X, +0x288 %08X/%08X, +0x684 %X/%X\n", calls,
                m.load8(source + 0x280), m.load8(clone + 0x280), m.load8(source + 0x299), m.load8(clone + 0x299),
                m.load32(source + 0x288), m.load32(clone + 0x288), m.load16(source + 0x684), m.load16(clone + 0x684));
        hub_log("[hub] draw hook %u: clone flags %X; source position (%.0f,%.0f,%.0f) scale %.2f; clone (%.0f,%.0f,%.0f) scale %.2f\n",
                calls, m.load32(clone + 4), v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]);
    }
    m.store32(clone + 4, m.load32(clone + 4) & ~4u);
    m.store8(clone + 0x230, std::uint8_t{0xFF});
}

void on_player_fix_vram_end(Runtime &, Context &ctx) {
    const std::uint32_t slot_offset = ctx.gpr[5];
    if (g_extra_fix_vram == 0 || slot_offset < 4 * kPlayerFixVramSize) return;
    ctx.gpr[3] = g_extra_fix_vram + (slot_offset - 4 * kPlayerFixVramSize);
    if (g_hall_hub && g_bay_vram != 0 && slot_offset == kFigurantSlot * kPlayerFixVramSize) ctx.gpr[3] = g_bay_vram;
}

// The staging slot's memory comes from the user partition, before the game starts and takes what is free: the game's
// file loader leaves a buffer below 0x08800000 empty (the swap then found no weapon and crashed).
void reserve_staging_block(Runtime &rt) {
    const std::uint32_t free_before = rt.user_free();
    if (const auto block = rt.allocate_user_block("hall equipment staging slot", kStagingBlockSize)) g_staging_block = *block;
    std::fprintf(stderr, "[hall-equipment] staging slot memory at 0x%08X (user partition had 0x%X free)\n", g_staging_block,
                 free_before);
    if (const auto block = rt.allocate_user_block("player slots 4-5 fixed VRAM", 2 * kPlayerFixVramSize)) g_extra_fix_vram = *block;
    std::fprintf(stderr, "[hall-equipment] slots 4-5 VRAM part at 0x%08X\n", g_extra_fix_vram);
    if (g_hall_hub) {
        if (const auto block = rt.allocate_user_block("hall hub figurant entries", kMaxFigurants * kFigurantEntrySize)) {
            g_figurant_entry = *block;
        }
        if (const auto block = rt.allocate_user_block("hall hub figurant models", kMaxFigurants * kStagingBlockSize)) {
            g_figurant_models = *block;
        }
        if (const auto block = rt.allocate_user_block("hall hub figurant VRAM parts", kMaxFigurants * kPlayerFixVramSize)) {
            g_figurant_vram = *block;
        }
        if (const auto block = rt.allocate_user_block("hall hub card", hall::Card::size + 32)) g_card_scratch = *block;
        if (const auto block = rt.allocate_user_block("hall hub peer table copy", kPeerTableCopy)) g_peer_shadow = *block;
        g_member_table = 0;
        if (const auto block = rt.allocate_user_block("hall member row", kPeerTableCopy)) {
            g_member_table = *block;
            rt.memory().copy_in(g_member_table, std::array<std::uint8_t, kPeerTableCopy>{});
        }
        g_board_hint = 0;
        if (const auto block = rt.allocate_user_block("hall board range", kBoardHintBytes)) g_board_hint = *block;
        g_hall_hud = 0;
        if (const auto block = rt.allocate_user_block("hall population and hosts", kHallHudBytes)) g_hall_hud = *block;
        std::fprintf(stderr, "[hub] %u figurants: models 0x%08X, VRAM parts 0x%08X (0x%X free after)\n", kMaxFigurants,
                     g_figurant_models, g_figurant_vram, rt.user_free());
    }
    if (clone_test() && clone_slot() == 5) {
        if (const auto block = rt.allocate_user_block("hub research clone slot", kStagingBlockSize)) g_clone_block = *block;
        std::fprintf(stderr, "[hub] clone slot 5 memory at 0x%08X (0x%X free after)\n", g_clone_block, rt.user_free());
    }
}

// The others see a hunter's equipment only from the block the game sends when the hunter enters the hall. After a swap
// the game program sends its own message (Runtime::send_adhoc_message): the 6 equipment entries. Each receiving
// program writes them into that hunter's peer entry and, in the lobby, has the game queue the hunter's departure and
// arrival, which load the model again from the entry, as when someone leaves and comes back.
constexpr std::uint32_t kGameSysEquipment = 0x4C0;   // 6 entries of 12 bytes {u8 kind, u8 piece, u16 id, ...}
constexpr std::uint32_t kEquipmentEntries = 6, kEquipmentEntrySize = 12;
constexpr std::uint32_t kLobbySlotMacs = 0x50;       // lobby object: the MAC of each player slot, 8 bytes apart
constexpr std::uint8_t kMessageEquipment = 'E', kMessageVersion = 1;
constexpr std::size_t kEquipmentMessageSize = 8 + kEquipmentEntries * kEquipmentEntrySize;
constexpr bool kHallAppearanceMapped = region::mh_game_sys_ptr && region::mh_peer_table_ptr &&
                                       region::mh_lobby_player_queue_ptr && region::mh_lobby_player_leave &&
                                       region::mh_lobby_player_arrive;
std::vector<std::array<std::uint8_t, 6>> g_appearance_reloads; // hunters whose entry changed, for the lobby

std::string mac_text(const std::array<std::uint8_t, 6> &mac) {
    char text[18];
    std::snprintf(text, sizeof text, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return text;
}

void send_equipment_message(Runtime &rt) {
    if constexpr (kHallAppearanceMapped) {
        psprecomp::GuestMemory &m = rt.memory();
        const std::uint32_t game = m.load32(*region::mh_game_sys_ptr);
        if (game == 0 || !m.contains(game + kGameSysEquipment, kEquipmentEntries * kEquipmentEntrySize)) return;
        std::vector<std::uint8_t> message(kEquipmentMessageSize, 0);
        std::copy(Runtime::kAdhocMessageMagic.begin(), Runtime::kAdhocMessageMagic.end(), message.begin());
        message[4] = kMessageEquipment;
        message[5] = kMessageVersion;
        m.copy_out(game + kGameSysEquipment, std::span(message).subspan(8));
        rt.send_adhoc_message(std::move(message));
        std::fprintf(stderr, "[hall-equipment] equipment sent to the hall (weapon %04X)\n", m.load16(game + kGameSysEquipment + 2));
    }
}

// The peer entry of `mac`, or 0.
std::uint32_t find_peer(psprecomp::GuestMemory &m, const std::array<std::uint8_t, 6> &mac) {
    const std::uint32_t table = m.load32(*region::mh_peer_table_ptr);
    if (table == 0 || !m.contains(table, kPeerCount + 1)) return 0;
    const auto count = static_cast<std::int8_t>(m.load8(table + kPeerCount));
    for (int i = 0; i < count && i < 4; ++i) {
        const std::uint32_t entry = table + kPeerEntries + static_cast<std::uint32_t>(i) * kPeerEntrySize;
        bool same = true;
        for (std::uint32_t b = 0; b < 6 && same; ++b) same = m.load8(entry + b) == mac[b];
        if (same) return entry;
    }
    return 0;
}

void on_adhoc_message(Runtime &rt, const std::array<std::uint8_t, 6> &source, std::span<const std::uint8_t> message) {
    if constexpr (kHallAppearanceMapped) {
        if (g_hall_hub && message.size() >= 8 && message[4] == 'B') {
            const auto now = rt.now_us();
            std::erase_if(g_board_pending, [&](const BoardPacket &p) { return now - p.time > 1'000'000; });
            const auto payload = message.subspan(8);
            if (message[5] == 1 && hub_in_lobby(rt) && board_incoming(rt, source, payload)) {
                const auto ticket = static_cast<std::uint16_t>((message[6] << 8) | message[7]);
                if (payload[7] == 2 || (payload[7] == 5 && payload[5] == 2)) {
                    const auto it = board_query(g_board_queries, source, payload[7] == 5);
                    if (it == g_board_queries.end() || (ticket && it->ticket != ticket)) return;
                }
                // Coalesce only byte-identical retries still awaiting delivery. Do not extend their lifetime.
                const bool queued = std::any_of(g_board_pending.begin(), g_board_pending.end(), [&](const BoardPacket &p) {
                    return p.source == source && p.ticket == ticket && std::equal(p.bytes.begin(), p.bytes.end(), payload.begin(), payload.end());
                });
                if (queued || g_board_pending.size() >= 32) return;
                g_board_pending.push_back({source, now, {payload.begin(), payload.end()}, ticket});
                hub_log("[board] queued 66/%02X from %s\n", message[15], mac_text(source).c_str());
            }
            return;
        }
        if (g_hall_hub && message.size() >= 8 && message[4] == 'T') {
            gift_message(rt, source, message);
            return;
        }
        if (g_hall_hub && message.size() >= 8 && message[4] == 'G') {
            card_message(rt, source, message);
            return;
        }
        if (message.size() >= 8 && (message[4] == kMessageAppearance || message[4] == kMessagePosition || message[4] == kMessageQuest)) {
            if (g_hall_hub) on_hub_message(rt, source, message);
            return;
        }
        if (message.size() < kEquipmentMessageSize || message[4] != kMessageEquipment || message[5] != kMessageVersion) return;
        psprecomp::GuestMemory &m = rt.memory();
        const std::uint32_t entry = find_peer(m, source);
        if (entry == 0) {
            std::fprintf(stderr, "[hall-equipment] equipment from %s, not in the hall's peers\n", mac_text(source).c_str());
            return;
        }
        bool changed = false;
        for (std::uint32_t i = 0; i < kEquipmentEntries; ++i) { // matched by piece (byte 1), whatever the order
            const std::uint8_t *in = message.data() + 8 + i * kEquipmentEntrySize;
            for (std::uint32_t j = 0; j < kEquipmentEntries; ++j) {
                const std::uint32_t slot = entry + kPeerEquipment + j * kEquipmentEntrySize;
                if (m.load8(slot + 1) != in[1]) continue;
                for (std::uint32_t b = 0; b < kEquipmentEntrySize; ++b) {
                    if (m.load8(slot + b) != in[b]) { m.store8(slot + b, in[b]); changed = true; }
                }
                break;
            }
        }
        std::fprintf(stderr, "[hall-equipment] equipment from %s%s\n", mac_text(source).c_str(), changed ? ", reloading its model" : ", unchanged");
        if (changed && std::find(g_appearance_reloads.begin(), g_appearance_reloads.end(), source) == g_appearance_reloads.end()) {
            g_appearance_reloads.push_back(source);
        }
    }
}

// Each frame in the hall (a0 the lobby object): a hunter whose equipment changed leaves its slot and arrives again.
// The hub test's own log (hub-test.log next to the game), as two games on one PC share game.log.
void hub_log(const char *format, ...) {
    static std::FILE *file = std::fopen("hub-test.log", "a");
    char line[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    std::fputs(line, stderr);
    if (file != nullptr) {
        std::fputs(line, file);
        std::fflush(file);
    }
}

void hub_clone_test(Runtime &rt, Context &ctx) {
    static bool done = false;
    static std::uint32_t frames = 0;
    psprecomp::GuestMemory &m = rt.memory();
    const std::uint32_t manager = m.load32(*region::mh_player_manager);
    const std::uint32_t queue_now = m.load32(*region::mh_lobby_player_queue_ptr);
    const std::uint32_t table_now = m.load32(*region::mh_peer_table_ptr);
    static std::uint32_t calls = 0;
    if (++calls % 300 == 1) {
        hub_log("[hub] call %u: done %d, peers %d, waited %u, staging 0x%08X\n", calls, done ? 1 : 0,
                table_now == 0 ? -1 : static_cast<std::int8_t>(m.load8(table_now + kPeerCount)), frames, g_staging_block);
    }
    if (done) {
        ++frames;
        // The lobby's queue: 8 entries of 0x84 bytes {u32 kind, u32 slot, ...}, the head one in progress, its step at +0x420.
        if (queue_now != 0 && frames <= 900 && frames % 5 == 0) {
            static std::uint32_t last[3] = {~0u, ~0u, ~0u};
            const std::uint32_t now[3] = {m.load32(queue_now), m.load32(queue_now + 4), m.load32(queue_now + 0x420)};
            if (now[0] != last[0] || now[1] != last[1] || now[2] != last[2]) {
                hub_log("[hub] frame %u: queue head kind %u slot %u step %u\n", frames, now[0], now[1], now[2]);
                std::copy(now, now + 3, last);
            }
        }
        if (frames % 150 == 0 && m.contains(manager + 12, 24)) {
            std::string line = "[hub] players:";
            for (std::uint32_t k = 0; k < 6; ++k) {
                const std::uint32_t player = m.load32(manager + 12 + k * 4);
                char part[72];
                if (player != 0 && m.contains(player + 0x40, 12)) {
                    float x, y, z;
                    const std::uint32_t xs = m.load32(player + 0x40), ys = m.load32(player + 0x44), zs = m.load32(player + 0x48);
                    std::memcpy(&x, &xs, 4);
                    std::memcpy(&y, &ys, 4);
                    std::memcpy(&z, &zs, 4);
                    std::snprintf(part, sizeof part, " %u=%08X(%.0f,%.0f,%.0f)", k, player, x, y, z);
                } else {
                    std::snprintf(part, sizeof part, " %u=%08X", k, player);
                }
                line += part;
            }
            hub_log("%s peers %d\n", line.c_str(), table_now == 0 ? -1 : static_cast<std::int8_t>(m.load8(table_now + kPeerCount)));
            // MHF_HUB_DUMP: each tick, the Player objects of slots 1, 2 and the clone go to hub-dump-<tick>-<slot>.bin.
            if (std::getenv("MHF_HUB_DUMP") != nullptr) {
                for (std::uint32_t k : {1u, 2u, clone_slot()}) {
                    const std::uint32_t player = m.load32(manager + 12 + k * 4);
                    if (player == 0 || !m.contains(player, 0x11C0)) continue;
                    char name[48];
                    std::snprintf(name, sizeof name, "hub-dump-%04u-%u.bin", frames / 150, k);
                    if (std::FILE *f = std::fopen(name, "wb")) {
                        for (std::uint32_t b = 0; b < 0x11C0; ++b) std::fputc(m.load8(player + b), f);
                        std::fclose(f);
                    }
                }
            }
            // Draw state: drawFlags at +4 (1 active, 4 skip draw), objListId at +0x1C0, and the PLAYER list (ObjManager +0x80030, next at +0x1C4).
            std::string draw = "[hub] draw:";
            for (std::uint32_t k = 0; k < 6; ++k) {
                const std::uint32_t player = m.load32(manager + 12 + k * 4);
                if (player == 0 || !m.contains(player, 0x500)) continue;
                char part[64];
                std::snprintf(part, sizeof part, " %u flags %X fade %02X 4e9 %02X", k, m.load32(player + 4), m.load8(player + 0x230), m.load8(player + 0x4E9));
                draw += part;
            }
            draw += " | list 2:";
            const std::uint32_t objects = m.load32(*region::mh_obj_manager);
            std::uint32_t obj = objects != 0 && m.contains(objects + 0x80030, 4) ? m.load32(objects + 0x80030) : 0;
            for (int n = 0; obj != 0 && n < 12 && m.contains(obj + 0x1C4, 4); ++n, obj = m.load32(obj + 0x1C4)) {
                char part[16];
                std::snprintf(part, sizeof part, " %08X", obj);
                draw += part;
            }
            hub_log("%s\n", draw.c_str());
        }
        return;
    }
    const std::uint32_t table = m.load32(*region::mh_peer_table_ptr);
    const std::uint32_t queue = m.load32(*region::mh_lobby_player_queue_ptr);
    const bool memory_ready = clone_slot() == 4 ? g_staging_block != 0 : g_clone_block != 0;
    if (table == 0 || queue == 0 || !memory_ready || static_cast<std::int8_t>(m.load8(table + kPeerCount)) < 1) return;
    if (++frames < 300) return; // let the real hunter arrive first
    done = true;
    frames = 0;
    Context call = ctx;
    call.gpr[4] = queue;
    call.gpr[5] = clone_slot();
    call.gpr[6] = table + kPeerEntries + 0x20;
    rt.call(call, *region::mh_lobby_player_arrive);
    hub_log("[hub] clone of the first remote hunter queued in slot %u\n", clone_slot());
}

void on_lobby_peers_update(Runtime &rt, Context &ctx) {
    if constexpr (kHallAppearanceMapped) {
        if (clone_test()) hub_clone_test(rt, ctx);
        if (g_appearance_reloads.empty()) return;
        psprecomp::GuestMemory &m = rt.memory();
        const std::uint32_t lobby = ctx.gpr[4];
        const std::uint32_t queue = m.load32(*region::mh_lobby_player_queue_ptr);
        if (queue == 0 || !m.contains(lobby + kLobbySlotMacs, 4 * 8)) return;
        for (auto it = g_appearance_reloads.begin(); it != g_appearance_reloads.end();) {
            const std::uint32_t entry = find_peer(m, *it);
            int slot = 0;
            for (int k = 1; k < 4 && slot == 0 && entry != 0; ++k) {
                bool same = true;
                for (std::uint32_t b = 0; b < 6 && same; ++b) same = m.load8(lobby + kLobbySlotMacs + k * 8 + b) == (*it)[b];
                if (same) slot = k;
            }
            if (slot == 0) {
                std::fprintf(stderr, "[hall-equipment] %s has no player slot, no reload\n", mac_text(*it).c_str());
                it = g_appearance_reloads.erase(it);
                continue;
            }
            Context call = ctx;
            call.gpr[4] = queue;
            call.gpr[5] = static_cast<std::uint32_t>(slot);
            rt.call(call, *region::mh_lobby_player_leave);
            call = ctx;
            call.gpr[4] = queue;
            call.gpr[5] = static_cast<std::uint32_t>(slot);
            call.gpr[6] = entry + 0x20;
            rt.call(call, *region::mh_lobby_player_arrive);
            std::fprintf(stderr, "[hall-equipment] %s: slot %d leaves and arrives again\n", mac_text(*it).c_str(), slot);
            it = g_appearance_reloads.erase(it);
        }
    }
}

// The copy's mode (a3) is set in the call's delay slot from its source slot (a2), which mh_equip_swap_copy_source made
// 4: mode 1 is the home swap's, which trades only the pieces both slots hold.
void on_model_slots_copy(Runtime &rt, Context &ctx) {
    if (ctx.gpr[6] != kStagingSlot || ctx.gpr[7] != kStagingSlot) return;
    ctx.gpr[7] = 1;
    send_equipment_message(rt);
    if (std::getenv("MHF_HALL_EQUIPMENT_DEBUG") == nullptr) return;
    psprecomp::GuestMemory &m = rt.memory();
    const std::uint32_t objects = ctx.gpr[4];
    for (std::uint32_t piece = 0; piece < kModelPieces; ++piece) {
        const std::uint32_t entry = kStagingSlot * kModelPieces + piece;
        const std::uint32_t address = m.load32(objects + kObjResourceAddresses + entry * 4);
        std::fprintf(stderr, "[hall-equipment] copy: slot 4 piece %u file %04X state %u at 0x%08X first word %08X\n", piece,
                     m.load16(objects + kObjResourceFiles + entry * 2), m.load8(objects + kObjResourceStates + entry), address,
                     m.contains(address, 4) ? m.load32(address) : 0u);
    }
}

// --hall-felyne-meal. Seated at a hall table (the seat's idle step), Triangle, which the seat leaves unused, opens the
// Felyne Kitchen's own meal menu: the same meals for the chefs hired, the same price, paid in the menu. Ordering runs
// what the kitchen runs after its eating scene (the rolls, the eaten flag, the effects and skills with their messages
// in the log), without the scene, its music or its camera. game_sub.ovl, which holds the kitchen, is loaded in the hall.
constexpr bool kHallMealMapped = region::mh_kitchen_ptr && region::mh_meal_menu_open && region::mh_meal_menu_update &&
                                 region::mh_meal_mode_set && region::mh_meal_clear && region::mh_meal_ordered &&
                                 region::mh_meal_roll && region::mh_meal_roll_skills && region::mh_meal_apply &&
                                 region::mh_meal_set_eaten && region::mh_meal_eaten && region::mh_kitchen_chef_count;
constexpr std::uint32_t kPadTriangle = 0x1000;
struct HallMeal {
    std::uint32_t player = 0;  // the seated local hunter while the menu is open, else 0
    bool closed = false;       // the menu closed this frame: its last press is not the seat's
};
HallMeal g_hall_meal;

std::uint32_t meal_call(Runtime &rt, const Context &ctx, std::uint32_t function, std::uint32_t a0 = 0, std::uint32_t a1 = 0) {
    Context call = ctx;
    call.gpr[4] = a0;
    call.gpr[5] = a1;
    rt.call(call, function);
    return call.gpr[2];
}

// The action guide: seated, it shows "Square: Stand Up"; a second line below it, drawn the way the guide draws its
// second lines (the hall's door), shows "Triangle: Order Food" while the hunter can still eat.
constexpr bool kHallMealGuideMapped = region::mh_text_manager_ptr && region::mh_text_get && region::mh_guide_colon_text &&
                                      region::mh_guide_order_food_text && region::mh_font_ptr && region::mh_font_print_at && region::mh_font_text_width &&
                                      region::mh_guide_format && region::mh_guide_box && region::mh_guide_button;
constexpr std::uint32_t kGuideTriangleSprite = 0x34; // the hall door's Select Destination (Square 0x35, Circle 0x32)
constexpr std::uint32_t kGuideFrameColour = 0x801D3905;
constexpr std::uint32_t kGuideCockpitAlpha = 0x535;  // s8 in the cockpit
bool g_hall_meal_guide = false; // this frame's guide is the seat's Stand Up

void on_hall_guide_stand_up(Runtime &rt, Context &ctx) {
    if constexpr (kHallMealMapped && kHallMealGuideMapped) {
        constexpr std::uint32_t kPlayerSeatStep = 0x1D5; // 2: seated, idle
        g_hall_meal_guide = g_hall_meal.player == 0 && rt.memory().load8(ctx.gpr[19] + kPlayerSeatStep) == 2 &&
                            meal_call(rt, ctx, *region::mh_meal_eaten) == 0 &&
                            static_cast<std::int32_t>(meal_call(rt, ctx, *region::mh_kitchen_chef_count)) > 0;
    }
}

// Research (MHF_HUB_TRACE): each line the game hands its on-screen log functions, with the function, its caller and the
// text an argument points to (the hall's arrival and departure lines: which function, which text).
template <char Which> void on_log_line(Runtime &rt, Context &ctx) {
    static const bool trace = std::getenv("MHF_HUB_TRACE") != nullptr;
    if (!trace) return;
    psprecomp::GuestMemory &m = rt.memory();
    std::string line;
    for (int a = 4; a <= 7; ++a) {
        const std::uint32_t p = ctx.gpr[a];
        std::string text;
        for (std::uint32_t i = 0; i < 80 && m.contains(p + i, 1); ++i) {
            const std::uint8_t c = m.load8(p + i);
            if (c == 0) break;
            text += (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '.';
        }
        char b[32];
        std::snprintf(b, sizeof b, " a%d=%08X", a - 4, p);
        line += b;
        if (text.size() >= 3) line += " \"" + text + "\"";
    }
    hub_log("[hub-trace] log line (%c) from %08X:%s\n", Which, ctx.gpr[31], line.c_str());
}

// Research (MHF_HUB_TRACE): each text the game formats, with its caller (once per caller every 2 s): which line the
// hall's arrival and departure messages are made from, and where.
void on_format(Runtime &rt, Context &ctx) {
    static const bool trace = std::getenv("MHF_HUB_TRACE") != nullptr;
    if (!trace) return;
    static std::map<std::uint32_t, std::uint64_t> last;
    const std::uint64_t now = rt.now_us();
    auto &seen = last[ctx.gpr[31]];
    if (seen != 0 && now - seen < 2'000'000) return;
    seen = now;
    psprecomp::GuestMemory &m = rt.memory();
    const auto text = [&](std::uint32_t p) {
        std::string t;
        for (std::uint32_t i = 0; i < 80 && p != 0 && m.contains(p + i, 1); ++i) {
            const std::uint8_t c = m.load8(p + i);
            if (c == 0) break;
            t += (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '.';
        }
        return t;
    };
    hub_log("[hub-trace] format at %.1f s from %08X: \"%s\" a2 \"%s\" a3 \"%s\"\n", static_cast<double>(now) / 1e6, ctx.gpr[31],
            text(ctx.gpr[5]).c_str(), text(ctx.gpr[6]).c_str(), text(ctx.gpr[7]).c_str());
}

// Research (MHF_HUB_TRACE): the guide's text each time it changes, and which guide text id gives it.
void on_hall_guide_text(Runtime &rt, Context &ctx) {
    // The board's guide: this player stands at the board; drawn again after a gap, its menu was closed.
    g_board_guide = false;
    if (g_hall_hub && region::mh_guide_quest_board_text && region::mh_text_manager_ptr && region::mh_text_get) {
        psprecomp::GuestMemory &gm = rt.memory();
        const std::uint32_t texts = gm.load32(*region::mh_text_manager_ptr);
        if (texts != 0 && ctx.gpr[17] == meal_call(rt, ctx, *region::mh_text_get, texts, gm.load16(*region::mh_guide_quest_board_text))) {
            const std::uint64_t now = rt.now_us();
            if (g_board_open && now - g_board_seen_us > 500'000) set_board_open(rt, false);
            g_board_seen_us = now;
            const auto listed = static_cast<std::size_t>(std::count_if(g_hall_quests.begin(), g_hall_quests.end(),
                [&](const HallQuest &q) { return q.listed && now - q.last_heard_us <= kQuestHeardFor; }));
            if (!g_board_open && !g_quest_hosting && listed > hall::Board::rows) {
                g_board_guide = true;
                if (region::mh_pad_pressed && (gm.load32(*region::mh_pad_pressed) & 0x1000u)) {
                    next_board_page(now);
                    hub_log("[board] advanced quest page\n");
                }
            } else if (listed <= hall::Board::rows) {
                g_board_after.reset();
                g_board_last_shown.reset();
            }
        }
    }
    static const bool trace = std::getenv("MHF_HUB_TRACE") != nullptr;
    static std::uint32_t last = 0;
    if (!trace || ctx.gpr[17] == last) return;
    last = ctx.gpr[17];
    psprecomp::GuestMemory &m = rt.memory();
    std::string text;
    for (std::uint32_t i = 0; i < 40 && last != 0; ++i) {
        const std::uint8_t c = m.load8(last + i);
        if (c == 0) break;
        text += (c >= 0x20 && c < 0x7F) ? static_cast<char>(c) : '.';
    }
    std::string id = "?";
    const std::uint32_t texts = m.load32(*region::mh_text_manager_ptr);
    for (std::uint32_t a = 0x09B05200; a < 0x09B05300 && texts != 0; a += 2) {
        if (meal_call(rt, ctx, *region::mh_text_get, texts, m.load16(a)) == last) {
            char b[16];
            std::snprintf(b, sizeof b, "%08X", a);
            id = b;
            break;
        }
    }
    hub_log("[hub-trace] guide text %08X (id at %s): %s\n", last, id.c_str(), text.c_str());
}


void on_hall_guide_done(Runtime &rt, Context &ctx) {
    if constexpr (kHallMealMapped && kHallMealGuideMapped) {
        const bool meal = g_hall_meal_guide;
        if (!meal && !g_board_guide) return;
        g_hall_meal_guide = g_board_guide = false;
        const auto text_id = meal ? region::mh_guide_order_food_text : region::mh_guide_quest_board_text;
        if (!text_id) return;
        psprecomp::GuestMemory &m = rt.memory();
        const std::uint32_t texts = m.load32(*region::mh_text_manager_ptr);
        const std::uint32_t font = m.load32(*region::mh_font_ptr);
        const std::uint32_t cockpit = ctx.gpr[20];
        if (texts == 0 || font == 0 || cockpit == 0) return;
        const std::uint32_t colon = meal_call(rt, ctx, *region::mh_text_get, texts, m.load16(*region::mh_guide_colon_text));
        const auto native_text = meal_call(rt, ctx, *region::mh_text_get, texts, m.load16(*text_id));
        const std::uint32_t order = meal ? native_text : board_hint(rt, native_text);
        constexpr std::uint32_t kLineY = 0x20; // the first line's frame is at 0x10, 16 high
        Context call = ctx;
        call.gpr[4] = font;
        call.gpr[5] = 0x24;
        call.gpr[6] = kLineY + 2;
        call.gpr[7] = *region::mh_guide_format;
        call.gpr[8] = colon;
        call.gpr[9] = order;
        rt.call(call, *region::mh_font_print_at);
        call = ctx;
        call.gpr[4] = cockpit;
        call.gpr[5] = 0;
        call.gpr[6] = kLineY;
        const auto text_width = static_cast<std::int32_t>(meal_call(rt, ctx, *region::mh_font_text_width, font, order));
        const std::int32_t width = std::max(static_cast<std::int32_t>(static_cast<std::int16_t>(ctx.gpr[18])), (text_width + 4) * 7 + 0x24);
        call.gpr[7] = static_cast<std::uint32_t>(width);
        call.gpr[8] = 0x10;
        call.gpr[9] = kGuideFrameColour;
        call.gpr[10] = 0;
        rt.call(call, *region::mh_guide_box);
        call = ctx;
        call.gpr[4] = cockpit;
        call.gpr[5] = 0x10;
        call.gpr[6] = kLineY;
        call.gpr[7] = kGuideTriangleSprite;
        call.gpr[8] = static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(m.load8(cockpit + kGuideCockpitAlpha))));
        call.gpr[9] = 0x14;
        rt.call(call, *region::mh_guide_button);
    }
}

// Each frame a hunter sits at a table, before the seat reads the buttons: the open menu runs here.
void on_hall_seat_update(Runtime &rt, Context &ctx) {
    if constexpr (kHallMealMapped) {
        if (g_hall_meal.player == 0) return;
        if (ctx.gpr[17] != g_hall_meal.player) return; // another hunter's seat
        const std::uint32_t kitchen = rt.memory().load32(*region::mh_kitchen_ptr);
        if (kitchen == 0) {
            g_hall_meal = {};
            return;
        }
        const auto result = static_cast<std::int32_t>(meal_call(rt, ctx, *region::mh_meal_menu_update, kitchen));
        if (result == 0) return;
        if (result == 1) { // paid: what the kitchen runs around its eating scene
            meal_call(rt, ctx, *region::mh_meal_roll, kitchen);
            meal_call(rt, ctx, *region::mh_meal_ordered, kitchen);
            meal_call(rt, ctx, *region::mh_meal_roll_skills, kitchen);
            meal_call(rt, ctx, *region::mh_meal_set_eaten);
            meal_call(rt, ctx, *region::mh_meal_apply, kitchen);
            std::fprintf(stderr, "[hall-meal] ordered\n");
        }
        g_hall_meal = {};
        g_hall_meal.closed = true;
    }
}

// The local hunter seated, a0 its pressed buttons: Triangle opens the menu; while it is open the seat sees none.
void on_hall_seat_buttons(Runtime &rt, Context &ctx) {
    if constexpr (kHallMealMapped) {
        if (g_hall_meal.player != 0 || g_hall_meal.closed) {
            g_hall_meal.closed = false;
            ctx.gpr[4] = 0;
            return;
        }
        if ((ctx.gpr[4] & kPadTriangle) == 0) return;
        const std::uint32_t kitchen = rt.memory().load32(*region::mh_kitchen_ptr);
        if (kitchen == 0) return;
        if (meal_call(rt, ctx, *region::mh_meal_eaten) != 0) {
            std::fprintf(stderr, "[hall-meal] already eaten since the last quest\n");
            return;
        }
        if (static_cast<std::int32_t>(meal_call(rt, ctx, *region::mh_kitchen_chef_count)) <= 0) {
            std::fprintf(stderr, "[hall-meal] no chef hired\n");
            return;
        }
        meal_call(rt, ctx, *region::mh_meal_mode_set, kitchen, 1);
        meal_call(rt, ctx, *region::mh_meal_clear, kitchen);
        meal_call(rt, ctx, *region::mh_meal_menu_open, kitchen);
        g_hall_meal.player = ctx.gpr[17];
        ctx.gpr[4] = 0;
        std::fprintf(stderr, "[hall-meal] menu open\n");
    }
}
std::atomic<bool> g_sharpness_gauge{false}; // --sharpness-gauge; the in-game menu turns it on and off while playing

// The game's wait for its draw-done flag (region map mh_draw_wait): it reads the flag in a loop until an interrupt (a
// finished display list) sets it, which kept a core busy for as long as the drawing took and slowed busy scenes on
// machines with few cores, the projected shadows most. Hooked at its start: the host sleeps until an interrupt may be
// due, services it (the guest thread it wakes may set the flag) and looks again; the game's own loop then finds the
// flag set and returns.
constexpr bool kDrawWaitMapped = region::mh_draw_done.has_value();
void on_draw_wait([[maybe_unused]] Runtime &rt, Context &) {
    if constexpr (kDrawWaitMapped) {
        while (rt.memory().load8(*region::mh_draw_done) == 0) {
            mhf::psp::abi::wait_for_interrupt();
            mhf::psp::abi::service_interrupts(rt);
        }
    }
}

void on_supply_box_update(Runtime &rt, Context &ctx) {
    if (!g_fast_supply_box.load()) return;
    const std::uint32_t cooldown = ctx.gpr[5] + kPlayerSupplyBoxCooldown;
    if (rt.memory().contains(cooldown) && rt.memory().load8(cooldown) > kFastSupplyBoxFrames) {
        rt.memory().store8(cooldown, kFastSupplyBoxFrames);
    }
}

// --smithy-browse. The smithy's lists ignore the d-pad while the R panel (the materials) or the Info panel is open; the
// region map's [patches] take those tests away, so the cursor moves under the panel. The R panel reads the item under
// the cursor every frame, but the Info panel is built once, when the player opens it: after a move it is built again.
constexpr const char *kSmithyBrowsePatches[] = {
    "mh_smithy_create_requires_blocks_up_down",  "mh_smithy_create_requires_blocks_paging",
    "mh_smithy_create_info_blocks_up_down",      "mh_smithy_improve_requires_blocks_up_down",
    "mh_smithy_improve_info_blocks_up_down",     "mh_smithy_decoration_requires_blocks_up_down",
    "mh_smithy_decoration_requires_blocks_paging",
};
constexpr bool kSmithyBrowseMapped = region::mh_smithy_create_info_setup && region::mh_smithy_improve_info_setup;
constexpr std::uint32_t kSmithyListInfoLevel = 0x22; // u8 in the list: 0 the list alone, 1 Info, 2 its skill page
constexpr std::uint32_t kSmithyListCursor = 0x3C;    // s16 in the list: the highlighted row
constexpr std::uint32_t kSmithyListInfoPage = 0x36;  // s16 in the list: the Info page shown (left/right)
constexpr std::uint32_t kSmithyListInfoPages = 0x38; // u8 in the list: how many pages Info has, set when it is built

struct SmithyInfoState {
    std::uint32_t list = 0;
    std::int16_t cursor = 0;
};
SmithyInfoState g_smithy_create_info, g_smithy_improve_info;

// The hooked smithy functions start functions in other overlays too: only the village overlay's are the smithy's.
bool village_overlay_at(const Runtime &rt, std::uint32_t address) {
    const mhf::psp::Program *overlay = rt.active_overlay_at(address);
    return overlay != nullptr && std::string_view(overlay->name).ends_with("_ovl_lobby_task");
}

// When Info is open and the cursor has moved since the panel was built, build it again with the game's own function
// `setup`, on the page the player was reading (the game builds it on the first page).
void refresh_smithy_info(Runtime &rt, Context &ctx, std::uint32_t list, std::uint32_t setup, SmithyInfoState &seen) {
    psprecomp::GuestMemory &memory = rt.memory();
    const auto cursor = static_cast<std::int16_t>(memory.load16(list + kSmithyListCursor));
    if (memory.load8(list + kSmithyListInfoLevel) == 0 || list != seen.list) {
        seen = {list, cursor};
        return;
    }
    if (cursor == seen.cursor) return;
    seen.cursor = cursor;
    const std::uint16_t page = memory.load16(list + kSmithyListInfoPage);
    Context call = ctx;
    rt.call(call, setup);
    if (page < memory.load8(list + kSmithyListInfoPages)) memory.store16(list + kSmithyListInfoPage, page);
}

// --smithy-layout (needs --smithy-browse). While Info is open: Info in the left column, where the weapon model, its box,
// the question box and the help bar were (all moved off screen; the model is drawn into an empty rectangle); the list
// stays visible on the right (a patch), with the materials panel under it without its item header (both panels are
// drawn: on_smithy_panel_draw); left/right pages the list (a patch) and the left stick turns Info's pages. Everything
// is the game's own tables, changed when Info opens and put back when it closes.
constexpr const char *kSmithyLayoutPatches[] = {"mh_smithy_list_hidden_with_info",
                                                "mh_smithy_create_info_takes_left_right"};
constexpr bool kSmithyLayoutMapped = kSmithyBrowseMapped && region::mh_smithy_panel_layout &&
                                     region::mh_smithy_side_layout && region::mh_smithy_question_box &&
                                     region::mh_smithy_skill_info_hint && region::mh_smithy_model_scissor &&
                                     region::mh_smithy_panel_draw_entry && region::mh_pad_input;
constexpr std::uint32_t kSmithyListFlags = 0x4C;        // u32 in the list: 0x20 while the materials panel is open
constexpr std::uint32_t kSmithyMaterialsOpen = 0x20u;
bool g_smithy_layout = false;

struct SmithyLayoutWrite {
    std::uint32_t address;
    std::uint16_t value;
};

std::vector<SmithyLayoutWrite> smithy_layout_writes() {
    if constexpr (!kSmithyLayoutMapped) {
        return {};
    } else {
        constexpr std::uint16_t kOffScreen = 600; // x past the 480-pixel screen
        const std::uint32_t panel = *region::mh_smithy_panel_layout, side = *region::mh_smithy_side_layout;
        const std::uint32_t question = *region::mh_smithy_question_box, hint = *region::mh_smithy_skill_info_hint;
        const std::uint32_t model = *region::mh_smithy_model_scissor;
        const auto pair = [](std::uint32_t table, std::uint32_t entry) { return table + entry * 4u; };
        return {
            {pair(panel, 10), 0},              // Info: the left column
            {pair(panel, 11) + 2, 180},        // materials: under the list's last row...
            {pair(panel, 12) + 2, 76},         // ...down to the list's bottom frame
            {pair(panel, 13), kOffScreen},     // materials: no item icon...
            {pair(panel, 14), kOffScreen},     // ...nor name
            {pair(panel, 15) + 2, 6},          // the first material row at the top
            {pair(panel, 17), 0},              // the list is not darkened under the materials
            {pair(panel, 17) + 2, 0},
            {pair(side, 0), kOffScreen},       // the weapon model's box
            {pair(side, 2), kOffScreen},       // the text in it (the Japanese release shows the model on SELECT)
            {pair(side, 3), kOffScreen},       // the help bar (zoom, turn the model)
            {question, kOffScreen},            // the question box...
            {question + 0xCu, kOffScreen},     // ...and its text
            {hint, 460},                       // the Skill Info hint ends under the list's right edge
            {hint + 2, 257},
            {model, 1},                        // the weapon model is drawn into an empty rectangle
            {model + 2, 1},
            {model + 4, 0},
            {model + 6, 0},
        };
    }
}

struct SmithyLayoutState {
    bool applied = false;
    std::vector<std::uint16_t> saved;
    bool stick_armed = true;
};
SmithyLayoutState g_smithy_layout_state;

void update_smithy_layout(Runtime &rt, bool info_open) {
    static const std::vector<SmithyLayoutWrite> writes = smithy_layout_writes();
    psprecomp::GuestMemory &memory = rt.memory();
    SmithyLayoutState &state = g_smithy_layout_state;
    if (info_open && !state.applied) {
        state.saved.clear();
        for (const auto &w : writes) {
            if (!memory.contains(w.address, 2)) return;
            state.saved.push_back(memory.load16(w.address));
        }
        for (const auto &w : writes) memory.store16(w.address, w.value);
        state.applied = true;
    } else if (!info_open && state.applied) {
        // Put the game's values back, unless the overlay was loaded again meanwhile (then they are fresh already).
        const bool ours = std::ranges::all_of(writes, [&](const SmithyLayoutWrite &w) {
            return memory.load16(w.address) == w.value;
        });
        if (ours) {
            for (std::size_t i = 0; i < writes.size(); ++i) memory.store16(writes[i].address, state.saved[i]);
        }
        state.applied = false;
    }
}

// The left stick turns Info's pages, one per push (the d-pad's left/right pages the list).
void page_smithy_info_with_stick(Runtime &rt, std::uint32_t list) {
    const int x = static_cast<int>(mhf::psp::controller_state(rt).lx) - 128;
    SmithyLayoutState &state = g_smithy_layout_state;
    if (std::abs(x) < 40) {
        state.stick_armed = true;
        return;
    }
    if (!state.stick_armed || std::abs(x) < 80) return;
    state.stick_armed = false;
    psprecomp::GuestMemory &memory = rt.memory();
    const unsigned pages = memory.load8(list + kSmithyListInfoPages);
    if (pages < 2) return;
    const unsigned page = memory.load16(list + kSmithyListInfoPage) % pages;
    memory.store16(list + kSmithyListInfoPage, static_cast<std::uint16_t>(x > 0 ? (page + 1) % pages : (page + pages - 1) % pages));
}

// On entry to a smithy list's per-frame function (List* in a0).
void on_smithy_list_update(Runtime &rt, Context &ctx, std::uint32_t setup, SmithyInfoState &seen) {
    if (!village_overlay_at(rt, setup)) return;
    const std::uint32_t list = ctx.gpr[4];
    if (!rt.memory().contains(list, kSmithyListFlags + 4)) return;
    refresh_smithy_info(rt, ctx, list, setup, seen);
    if (!g_smithy_layout) return;
    // Info only: its skill page (X again) keeps the game's own layout.
    const bool info_open = rt.memory().load8(list + kSmithyListInfoLevel) == 1;
    update_smithy_layout(rt, info_open);
    if (info_open) page_smithy_info_with_stick(rt, list);
}

void on_smithy_create_list_update(Runtime &rt, Context &ctx) {
    if constexpr (kSmithyBrowseMapped) on_smithy_list_update(rt, ctx, *region::mh_smithy_create_info_setup, g_smithy_create_info);
}

void on_smithy_improve_list_update(Runtime &rt, Context &ctx) {
    if constexpr (kSmithyBrowseMapped) on_smithy_list_update(rt, ctx, *region::mh_smithy_improve_info_setup, g_smithy_improve_info);
}

// Hook on mh_smithy_model_update(Model*): the left stick turns Info's pages while the layout is on, so the hidden weapon
// model must not turn with it (it would come back turned): the stick reads as centred for the model.
void on_smithy_model_update(Runtime &rt, Context &) {
    if constexpr (kSmithyLayoutMapped) {
        if (!g_smithy_layout_state.applied || !village_overlay_at(rt, *region::mh_smithy_panel_layout)) return;
        psprecomp::GuestMemory &memory = rt.memory();
        const std::uint32_t pad = memory.load32(*region::mh_pad_input);
        if (!memory.contains(pad, 5)) return;
        memory.store8(pad + 2, std::uint8_t{0});
        memory.store8(pad + 4, std::uint8_t{0});
    } else {
        (void)rt;
    }
}

// Hook on mh_smithy_panel_draw(List*): the game draws the materials panel or Info, never both. With the layout on and
// Info open, draw the materials first (the same function with the materials flag set for the call), then let it draw
// Info as usual.
void on_smithy_panel_draw(Runtime &rt, Context &ctx) {
    static bool drawing_materials = false;
    if constexpr (kSmithyLayoutMapped) {
        if (drawing_materials || !g_smithy_layout_state.applied) return;
        if (!village_overlay_at(rt, *region::mh_smithy_panel_layout)) return;
        const std::uint32_t list = ctx.gpr[4];
        psprecomp::GuestMemory &memory = rt.memory();
        if (!memory.contains(list, kSmithyListFlags + 4) || memory.load8(list + kSmithyListInfoLevel) != 1) return;
        const std::uint32_t flags = memory.load32(list + kSmithyListFlags);
        if ((flags & kSmithyMaterialsOpen) != 0) return;
        memory.store32(list + kSmithyListFlags, flags | kSmithyMaterialsOpen);
        drawing_materials = true;
        Context call = ctx;
        rt.call(call, *region::mh_smithy_panel_draw_entry);
        drawing_materials = false;
        memory.store32(list + kSmithyListFlags, flags);
    } else {
        (void)rt;
        (void)ctx;
    }
}

// --analog-camera. The game turns its camera with the d-pad by a fixed amount per frame and tilts it in five steps (a
// level 0-4 that picks one of five presets: where the eye sits and what it looks at). The region map's call patches
// run inside that d-pad code, so the right stick turns and tilts the camera by how far it is pushed exactly where the
// d-pad works. The offsets are the camera's (s4) and its tilt state's (s0) in that code. With --mouse-camera the mouse
// turns and tilts it the same way, its motion in a frame standing for a push (kMousePixelsPerPush).
constexpr int kRegV1 = 3, kRegA0 = 4, kRegA1 = 5, kRegS0 = 16, kRegS4 = 20;
constexpr std::uint32_t kCameraFov = 0x64;          // f32 in the camera: the field of view, set from the tilt level
constexpr std::uint32_t kCameraPresetTable = 0x6C;  // u32 in the camera: the presets (the area's own, or the default)
constexpr std::uint32_t kCameraPreset = 0x70;       // u32 in the camera: the preset the camera moves to
constexpr std::uint32_t kCameraButtons = 0x84;      // u16 in the camera: the buttons held, copied from the pad each frame
constexpr std::uint32_t kTiltLevel = 0x14;          // u8 in the tilt state: 0 (from above) to 4 (from below)
constexpr std::uint32_t kGameSysCameraSetting = 0x6ADE1; // u8 in GameSys: the camera setting, not 0 reverses the tilt
constexpr std::uint32_t kPresetSize = 0x20;         // 8 floats: the eye's offset (y, back) and the target's (y)
constexpr std::size_t kEyeY = 1, kEyeBack = 2, kTargetY = 5; // floats of a preset
constexpr float kFovLevel0 = std::bit_cast<float>(0x3F75BE0Bu); // the field of view the game sets at level 0 (55 degrees)
constexpr float kFovOther = std::bit_cast<float>(0x3F5F66F3u);  // and at levels 1-4 (50 degrees)
constexpr int kTiltLevels = 5;
// The stick tilts along a curve through the views of levels 0, 2, 3 and 4. Level 1 is a close-up: tilting through it
// would zoom in and out again, so the curve leaves it out (the d-pad still steps to it). Above the default view (level
// 2) the camera keeps that view's distance and field of view, so it only turns to look down: level 0's angle at the top.
constexpr std::array<int, 4> kTiltCurveLevels{0, 2, 3, 4};
constexpr float kStickDeadZone = 0.15f;
constexpr float kTiltPerFrame = 0.0384f; // radians at a full push (2.2 degrees): the whole range (about 62) in 28 frames
// The mouse's motion in one frame that counts as a full push of the stick, at 100% (pointer units), and the most a frame
// may count for (a fling past it turns no faster).
constexpr float kMousePixelsPerPush = 24.0f;
constexpr float kMouseMostPush = 8.0f;

// How far a stick axis is pushed past the dead zone, 0 to 1.
float stick_push(float axis) {
    const float push = (std::abs(axis) - kStickDeadZone) / (1.0f - kStickDeadZone);
    return std::clamp(push, 0.0f, 1.0f);
}

// The preset a tilt level picks: level 0 the table's sixth entry, levels 1-4 its second to fifth.
std::uint32_t tilt_preset(std::uint32_t table, int level) {
    return level == 0 ? table + 5u * kPresetSize : table + static_cast<std::uint32_t>(level) * kPresetSize;
}

// The eye's offset from what it looks at, and the angle it looks down at (negative: up).
struct CameraView {
    std::array<float, kPresetSize / 4> preset{};
    float fov{};
    [[nodiscard]] float rise() const { return preset[kEyeY] - preset[kTargetY]; }
    [[nodiscard]] float pitch() const { return std::atan2(rise(), preset[kEyeBack]); }
};

std::atomic<bool> g_analog_camera{false}; // --analog-camera, or the in-game menu while playing
std::atomic<float> g_turn_speed{1.0f};  // --analog-camera-turn-speed: a full push turns this many times as fast as the d-pad
std::atomic<float> g_tilt_speed{1.0f};  // --analog-camera-tilt-speed: scales kTiltPerFrame
std::atomic<bool> g_mouse_camera{false}; // --mouse-camera: the mouse turns and tilts the camera too (the analog camera's hooks)
std::atomic<float> g_mouse_speed{1.0f};  // --mouse-camera-speed: scales kMousePixelsPerPush's push
bool g_mouse_known = false;              // the mouse's motion has been read once
double g_mouse_last_x = 0.0, g_mouse_last_y = 0.0; // where its added-up motion stood at the last read
float g_mouse_dx = 0.0f, g_mouse_dy = 0.0f; // its motion this frame, 0 when the camera does not have the pad
float g_turn_rest = 0.0f;                // the part of a mouse turn too small for this frame, carried to the next
bool g_camera_has_pad = false; // the camera got the whole pad this frame (no menu or scene has it)
float g_turn_push = 0.0f;      // the stick's push for this frame's turn, 0 when the stick is not turning
bool g_tilt_known = false;
int g_tilt_level = 0;          // the level the tilt last saw or set: when the game's differs, the d-pad stepped
bool g_stick_tilted = false;   // the stick has tilted since that d-pad step: the curve holds the camera, not a level
float g_tilt_pitch = 0.0f;     // where on the curve, as the angle the camera looks down at
std::optional<std::uint32_t> g_tilt_preset_block; // where the curve's preset is written
float g_fov_level0 = kFovLevel0; // the field of view the game last set at level 0, and at levels 1-4
float g_fov_other = kFovOther;

// The camera has copied this frame's buttons from the pad (into s0, its button copy): a0 is 1 when it took them all.
// Otherwise a menu or a scene has the pad (the camera keeps only L, or nothing), and the stick leaves the camera alone
// too. The right stick presses the d-pad as well (bowgun aiming reads it), but the camera takes only the d-pad's own
// presses: a quick push would step its tilt level.
// Mouse aiming (--mouse-camera, while aiming a bowgun or a bow). Aiming does not move the camera: the d-pad turns the
// hunter's aim (the camera follows it) by 576 a frame and raises or lowers it by 5 a frame, from -100 to 100 (measured
// 2026-11-11, EU). While the hunter aims, the camera does not take the whole pad (a0 is 0 in the camera's hook) and
// the hunter's aim state is 5 (as it starts) or 10; then the mouse turns and raises the aim itself, a frame's
// motion of kMousePixelsPerPush counting as a frame of the d-pad.
constexpr std::uint32_t kGameSysPlayerSlot = 0x28;      // u8 in GameSys: the player slot this machine plays
constexpr std::uint32_t kPlayerManagerPlayers = 0x0C;   // Player*[6] in the PlayerManager, by player slot
constexpr std::uint32_t kPlayerAimYaw = 0x1F4;          // u16 in the Player: where the hunter faces and aims
constexpr std::uint32_t kPlayerAimYawCopy = 0x320;      // u16: its copy, kept equal while aiming
constexpr std::uint32_t kPlayerAimState = 0x11B0;       // u8: 5 as the aim starts, 10 while it holds
constexpr std::uint32_t kPlayerAimHeight = 0x67E;       // s8: the aim's height, -100 (down) to 100 (up)
constexpr float kAimTurnPerPush = 576.0f, kAimRaisePerPush = 5.0f;
constexpr int kAimHeightMost = 100;
float g_aim_turn_rest = 0.0f, g_aim_raise_rest = 0.0f;

// The Player of the hunter on this machine, 0 when there is none (horn_songs.cpp local_player).
std::uint32_t local_player(const psprecomp::GuestMemory &memory) {
    if constexpr (region::mh_game_sys.has_value() && region::mh_player_manager.has_value()) {
        const std::uint32_t sys = memory.load32(*region::mh_game_sys), manager = memory.load32(*region::mh_player_manager);
        if (!memory.contains(sys + kGameSysPlayerSlot) || !memory.contains(manager + kPlayerManagerPlayers, 24)) return 0;
        const std::uint32_t slot = memory.load8(sys + kGameSysPlayerSlot);
        if (slot >= 6) return 0;
        const std::uint32_t player = memory.load32(manager + kPlayerManagerPlayers + slot * 4);
        return memory.contains(player, kPlayerAimState + 1) ? player : 0;
    } else {
        (void)memory;
        return 0;
    }
}

void mouse_aim(Runtime &rt, float dx, float dy) {
    auto &memory = rt.memory();
    const std::uint32_t player = local_player(memory);
    const std::uint32_t state = player != 0 ? memory.load8(player + kPlayerAimState) : 0u;
    if (state != 5u && state != 10u) { // 5 as the aim starts, 10 while it holds
        g_aim_turn_rest = g_aim_raise_rest = 0.0f;
        return;
    }
    const float speed = g_mouse_speed.load() / kMousePixelsPerPush;
    // Left turns the aim up the angle, as the d-pad's Left; a turn and a raise too small for a whole step carry over.
    const float turn = std::clamp(-dx * speed, -kMouseMostPush, kMouseMostPush) * kAimTurnPerPush + g_aim_turn_rest;
    // Keep a stationary axis still: rounding its carried half-step again would reverse the last step.
    const long whole_turn = dx == 0.0f ? 0L : std::lround(turn);
    g_aim_turn_rest = turn - static_cast<float>(whole_turn);
    if (whole_turn != 0) {
        const auto yaw = static_cast<std::uint16_t>(memory.load16(player + kPlayerAimYaw) + static_cast<std::uint16_t>(whole_turn));
        memory.store16(player + kPlayerAimYaw, yaw);
        memory.store16(player + kPlayerAimYawCopy, yaw);
    }
    const float raise = std::clamp(-dy * speed, -kMouseMostPush, kMouseMostPush) * kAimRaisePerPush + g_aim_raise_rest;
    const long whole_raise = dy == 0.0f ? 0L : std::lround(raise);
    g_aim_raise_rest = raise - static_cast<float>(whole_raise);
    if (whole_raise != 0) {
        const int height = std::clamp(static_cast<int>(static_cast<std::int8_t>(memory.load8(player + kPlayerAimHeight))) +
                                          static_cast<int>(whole_raise), -kAimHeightMost, kAimHeightMost);
        memory.store8(player + kPlayerAimHeight, static_cast<std::uint8_t>(static_cast<std::int8_t>(height)));
    }
}

// --widescreen. The game's 3D camera keeps its aspect ratio (width over height) at camera + 8, which the projection reads
// for every picture. The two functions that set a camera up store the PSP's 480:272 there (built with lui/ori in v0);
// their call patches (the region map's mh_camera_aspect_made and mh_camera_aspect_reset) put the window's shape in v0
// instead. The main camera (EU 0x09998D30, JP 0x09994A70) is set up again whenever a screen or a zone loads; the game
// can set up others in between. Every camera set up is remembered, and at every host poll each one that still holds
// 480:272 or a shape put there before gets the wanted shape, so a change of window or setting applies at once, also to
// a camera the game reset itself. The camera's update builds its projection again only when camera + 12 differs from
// the copy it keeps at camera + 16 (the copy is taken as it builds it), so a shape written from outside also changes
// that copy: the next update builds the projection with the new shape. The GL backend stretches the picture to the
// same shape (gl_backend.cpp).
constexpr std::uint32_t kCameraAspect = 8;             // float
constexpr std::uint32_t kCameraBuilt = 12;             // float, read by the projection
constexpr std::uint32_t kCameraBuiltCopy = 16;         // float, kCameraBuilt as the projection was last built
constexpr std::uint32_t kPspAspectBits = 0x3FE1E1E2u;  // 480 / 272, as the game builds it
std::atomic<std::uint32_t> g_wanted_aspect{kPspAspectBits}; // from the frontend at every poll
std::vector<std::uint32_t> g_cameras;                   // the cameras set up so far (the latest last)
std::vector<std::uint32_t> g_aspects_put;               // the shapes put into them so far (wider than 480:272)

void set_camera_aspect(Context &ctx, std::uint32_t camera) {
    const std::uint32_t wanted = g_wanted_aspect.load();
    ctx.gpr[2] = wanted; // v0: what the next instruction stores at camera + 8
    std::erase(g_cameras, camera);
    g_cameras.push_back(camera);
    if (g_cameras.size() > 16) g_cameras.erase(g_cameras.begin()); // the oldest: long gone
    if (wanted != kPspAspectBits && std::find(g_aspects_put.begin(), g_aspects_put.end(), wanted) == g_aspects_put.end()) {
        if (g_aspects_put.empty()) {
            std::fprintf(stderr, "[mhfu] widescreen: the camera at %08X draws at %.3f:1\n", camera, std::bit_cast<float>(wanted));
        }
        g_aspects_put.push_back(wanted);
    }
}
void on_camera_aspect_made(Runtime &, Context &ctx) { set_camera_aspect(ctx, ctx.gpr[16]); }  // s0 is the camera
void on_camera_aspect_reset(Runtime &, Context &ctx) { set_camera_aspect(ctx, ctx.gpr[4]); }  // a0 is the camera

// The camera's culling planes (view space, through the eye, the game draws characters and props only inside them),
// made at every update (call patch mh_camera_aspect_culling, right after). The game makes the side planes from the
// field of view alone, a little wider than the PSP's picture, and the top and bottom ones from those divided by the
// aspect ratio: with a wider shape the sides stay where they were (what the picture shows past them, an NPC, a post,
// is left out) and the top and bottom close in. With a wider shape than 480:272 the planes are made again as the PSP
// has them, the sides then widened by as much as the picture: everything keeps the margin it has on the PSP.
constexpr std::uint32_t kCameraCullLeft = 3408, kCameraCullRight = 3424, kCameraCullTop = 3440, kCameraCullBottom = 3456;
void on_camera_aspect_culling(Runtime &rt, Context &ctx) {
    auto &memory = rt.memory();
    const std::uint32_t camera = ctx.gpr[16]; // s0
    if (!memory.contains(camera + kCameraAspect, 4) ||
        !memory.contains(camera + kCameraCullLeft, kCameraCullBottom + 16 - kCameraCullLeft)) {
        return;
    }
    const float aspect = std::bit_cast<float>(memory.load32(camera + kCameraAspect));
    const float psp = std::bit_cast<float>(kPspAspectBits);
    if (!(aspect > psp * 1.001f) || aspect > 16.0f) return;
    // The right plane's normal is (cos a, 0, sin a) for a side half-angle a (the view looks down -z): tan a = z / x.
    const float x = std::bit_cast<float>(memory.load32(camera + kCameraCullRight));
    const float z = std::bit_cast<float>(memory.load32(camera + kCameraCullRight + 8));
    if (!(x > 1e-4f) || !(z > 0.0f)) return;
    const float side = z / x * (aspect / psp); // tan of the side half-angle, widened with the picture
    const float up = z / x / psp;              // tan of the top half-angle, as on the PSP
    const auto put = [&](std::uint32_t plane, float nx, float ny, float nz) {
        memory.store32(camera + plane, std::bit_cast<std::uint32_t>(nx));
        memory.store32(camera + plane + 4, std::bit_cast<std::uint32_t>(ny));
        memory.store32(camera + plane + 8, std::bit_cast<std::uint32_t>(nz));
    };
    const float side_len = std::sqrt(1.0f + side * side), up_len = std::sqrt(1.0f + up * up);
    put(kCameraCullLeft, -1.0f / side_len, 0.0f, side / side_len);
    put(kCameraCullRight, 1.0f / side_len, 0.0f, side / side_len);
    put(kCameraCullTop, 0.0f, 1.0f / up_len, up / up_len);
    put(kCameraCullBottom, 0.0f, -1.0f / up_len, up / up_len);
}

// At every host poll: the shape the frontend wants, into every remembered camera that holds 480:272 or a shape put there
// before. A camera holding anything else is left alone (the game set it itself, or that memory is something else now).
void keep_camera_aspect(Runtime &rt, float aspect) {
    const std::uint32_t wanted = aspect > 0.0f ? std::bit_cast<std::uint32_t>(aspect) : kPspAspectBits;
    g_wanted_aspect = wanted;
    if (wanted != kPspAspectBits && std::find(g_aspects_put.begin(), g_aspects_put.end(), wanted) == g_aspects_put.end()) {
        g_aspects_put.push_back(wanted);
    }
    auto &memory = rt.memory();
    for (const std::uint32_t camera : g_cameras) {
        if (!memory.contains(camera + kCameraAspect, kCameraBuiltCopy - kCameraAspect + 4)) continue;
        const std::uint32_t now = memory.load32(camera + kCameraAspect);
        if (now == wanted) continue;
        if (now == kPspAspectBits || std::find(g_aspects_put.begin(), g_aspects_put.end(), now) != g_aspects_put.end()) {
            memory.store32(camera + kCameraAspect, wanted);
            memory.store32(camera + kCameraBuiltCopy, memory.load32(camera + kCameraBuilt) ^ 1u); // build it again
        }
    }
}

void on_camera_buttons_copied(Runtime &rt, Context &ctx) {
    g_camera_has_pad = g_analog_camera.load() && ctx.gpr[kRegA0] == 1u; // off: the stick is the d-pad, as on the PSP
    // The mouse's motion since the last frame. It is read every frame, so motion while a menu or a scene had the pad is
    // dropped rather than turning the camera all at once afterwards.
    const auto &pad = mhf::psp::controller_state(rt);
    const double dx = g_mouse_known ? pad.mouse_x - g_mouse_last_x : 0.0, dy = g_mouse_known ? pad.mouse_y - g_mouse_last_y : 0.0;
    g_mouse_known = true;
    g_mouse_last_x = pad.mouse_x;
    g_mouse_last_y = pad.mouse_y;
    const bool mouse = g_camera_has_pad && g_mouse_camera.load();
    g_mouse_dx = mouse ? static_cast<float>(dx) : 0.0f;
    g_mouse_dy = mouse ? static_cast<float>(dy) : 0.0f;
    if (!mouse) g_turn_rest = 0.0f;
    // The camera does not have the pad: the hunter may be aiming, and then the mouse moves the aim.
    if (g_analog_camera.load() && g_mouse_camera.load() && ctx.gpr[kRegA0] != 1u) mouse_aim(rt, static_cast<float>(dx), static_cast<float>(dy));
    if (!g_camera_has_pad) return;
    constexpr std::uint32_t kDpad =
        mhf::psp::buttons::kUp | mhf::psp::buttons::kDown | mhf::psp::buttons::kLeft | mhf::psp::buttons::kRight;
    const std::uint32_t from_stick = kDpad & ~mhf::psp::controller_state(rt).dpad_buttons;
    const std::uint32_t copy = ctx.gpr[kRegS0] + kCameraButtons;
    if (!rt.memory().contains(copy, 4)) return;
    rt.memory().store16(copy, static_cast<std::uint16_t>(rt.memory().load16(copy) & ~from_stick));         // held
    rt.memory().store16(copy + 2, static_cast<std::uint16_t>(rt.memory().load16(copy + 2) & ~from_stick)); // pressed
}

// Before the camera tests the turn buttons (its button copy is in a1 as well): the stick, or else the mouse, holds Left
// or Right down.
void on_camera_turn_buttons_test(Runtime &rt, Context &ctx) {
    float x = mhf::psp::controller_state(rt).right_stick_x;
    g_turn_push = g_camera_has_pad ? stick_push(x) * g_turn_speed : 0.0f;
    if (g_turn_push == 0.0f && g_mouse_dx != 0.0f) {
        x = g_mouse_dx;
        g_turn_push = std::min(std::abs(g_mouse_dx) / kMousePixelsPerPush * g_mouse_speed, kMouseMostPush);
    } else {
        g_turn_rest = 0.0f;
    }
    if (g_turn_push == 0.0f) return;
    const std::uint32_t buttons = ctx.gpr[kRegS4] + kCameraButtons;
    if (!rt.memory().contains(buttons, 2)) return;
    constexpr std::uint32_t kTurn = mhf::psp::buttons::kLeft | mhf::psp::buttons::kRight;
    const std::uint32_t held = (rt.memory().load16(buttons) & ~kTurn) |
                               (x < 0.0f ? mhf::psp::buttons::kLeft : mhf::psp::buttons::kRight);
    rt.memory().store16(buttons, static_cast<std::uint16_t>(held));
    ctx.gpr[kRegA1] = held;
}

// The game has chosen this frame's turn (v1, its sign set by the camera setting): the push scales it. A mouse turn too
// small for a whole step carries its rest to the next frame, so slow motion still turns.
void on_camera_turn_amount_chosen(Runtime &, Context &ctx) {
    if (g_turn_push == 0.0f) return;
    const auto amount = static_cast<float>(static_cast<std::int32_t>(ctx.gpr[kRegV1]));
    float turn = amount * g_turn_push;
    if (g_mouse_dx != 0.0f) {
        if ((g_turn_rest < 0.0f) != (turn < 0.0f)) g_turn_rest = 0.0f; // the other way: start afresh
        turn += g_turn_rest;
        g_turn_rest = turn - static_cast<float>(std::lround(turn));
    }
    ctx.gpr[kRegV1] = static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(turn)));
    g_turn_push = 0.0f;
}

using TiltCurve = std::array<CameraView, kTiltCurveLevels.size()>;

// The view on the tilt curve at `pitch` (between the first and last views' pitches): on the segment between two of
// the views, the point the camera looks down from at exactly that angle; above the default view, moved out to its
// distance.
CameraView tilt_curve_view(const TiltCurve &curve, float pitch) {
    std::size_t segment = 0;
    while (segment + 2 < curve.size() && pitch < curve[segment + 1].pitch()) ++segment;
    const CameraView &a = curve[segment], &b = curve[segment + 1];
    // rise(s) / back(s) = tan(pitch), both linear in s.
    const float slope = std::tan(pitch);
    const float back_a = a.preset[kEyeBack], back_b = b.preset[kEyeBack];
    const float denominator = (b.rise() - a.rise()) - slope * (back_b - back_a);
    const float s = denominator != 0.0f ? std::clamp((slope * back_a - a.rise()) / denominator, 0.0f, 1.0f) : 0.0f;
    CameraView view;
    for (std::size_t i = 0; i < view.preset.size(); ++i) view.preset[i] = a.preset[i] + (b.preset[i] - a.preset[i]) * s;
    view.fov = a.fov + (b.fov - a.fov) * s;
    if (pitch > curve[1].pitch()) { // above the default view: its distance and field of view
        const CameraView &level2 = curve[1];
        const float scale = std::hypot(level2.rise(), level2.preset[kEyeBack]) /
                            std::hypot(view.rise(), view.preset[kEyeBack]);
        const float rise = view.rise() * scale;
        view.preset[kEyeBack] *= scale;
        view.preset[kEyeY] = view.preset[kTargetY] + rise;
        view.fov = level2.fov;
    }
    return view;
}

// The camera has picked its preset and field of view from the tilt level. The stick moves the camera along the tilt
// curve, and the level follows to the nearest one. The d-pad still steps the level, and the camera goes to that
// level's own view until the stick tilts again.
void on_camera_tilt_preset_chosen(Runtime &rt, Context &ctx) {
    if (!g_analog_camera.load()) { // off (the in-game menu): the game's own views; on again, the tilt starts afresh
        g_tilt_known = false;
        return;
    }
    auto &memory = rt.memory();
    const std::uint32_t camera = ctx.gpr[kRegS4];
    const std::uint32_t level_at = ctx.gpr[kRegS0] + kTiltLevel;
    if (!memory.contains(camera + kCameraFov, kCameraPreset + 4u - kCameraFov) || !memory.contains(level_at)) return;
    const std::uint32_t table = memory.load32(camera + kCameraPresetTable);
    const int level = memory.load8(level_at);
    // A camera with a fixed preset of its own is not tilted.
    if (level >= kTiltLevels || memory.load32(camera + kCameraPreset) != tilt_preset(table, level)) return;

    // The field of view the game has just set for its level (it sets it every time, right before this): FUComplete's
    // field of view option rewrites the one of levels 1-4 (issue #105), so the curve takes the game's, not ours.
    const float game_fov = std::bit_cast<float>(memory.load32(camera + kCameraFov));
    if (std::isfinite(game_fov) && game_fov > 0.0f) (level == 0 ? g_fov_level0 : g_fov_other) = game_fov;
    std::array<CameraView, kTiltLevels> levels;
    for (int l = 0; l < kTiltLevels; ++l) {
        const std::uint32_t at = tilt_preset(table, l);
        if (!memory.contains(at, kPresetSize)) return;
        for (std::size_t i = 0; i < levels[l].preset.size(); ++i)
            levels[l].preset[i] = std::bit_cast<float>(memory.load32(at + static_cast<std::uint32_t>(i) * 4u));
        levels[l].fov = l == 0 ? g_fov_level0 : g_fov_other;
    }
    TiltCurve curve;
    for (std::size_t i = 0; i < curve.size(); ++i) {
        curve[i] = levels[kTiltCurveLevels[i]];
        // The curve needs each view to look down less than the one before (the game's do); otherwise leave the levels.
        if (curve[i].preset[kEyeBack] <= 0.0f || (i > 0 && curve[i].pitch() >= curve[i - 1].pitch())) return;
    }

    if (!g_tilt_known || level != g_tilt_level) { // the first frame, or the d-pad stepped
        g_tilt_known = true;
        g_tilt_level = level;
        g_stick_tilted = false;
        g_tilt_pitch = levels[level].pitch();
    }
    float y = mhf::psp::controller_state(rt).right_stick_y;
    float push = g_camera_has_pad ? stick_push(y) * g_tilt_speed : 0.0f;
    if (push == 0.0f && g_mouse_dy != 0.0f) { // the mouse, when the stick is not tilting: up looks up, as the stick
        y = g_mouse_dy;
        push = std::min(std::abs(g_mouse_dy) / kMousePixelsPerPush * g_mouse_speed, kMouseMostPush);
    }
    if (push > 0.0f) {
        // Up raises the level (the camera looks from lower down), as the d-pad does, unless the setting reverses it.
        bool reversed = false;
        if constexpr (region::mh_game_sys.has_value()) {
            const std::uint32_t setting = memory.load32(*region::mh_game_sys) + kGameSysCameraSetting;
            reversed = memory.contains(setting) && memory.load8(setting) != 0;
        }
        const float raise = (y < 0.0f) != reversed ? push : -push;
        g_tilt_pitch = std::clamp(g_tilt_pitch - raise * kTiltPerFrame, curve.back().pitch(), curve.front().pitch());
        g_stick_tilted = true;
        int nearest = 0;
        for (int l = 1; l < kTiltLevels; ++l) {
            if (std::abs(levels[l].pitch() - g_tilt_pitch) < std::abs(levels[nearest].pitch() - g_tilt_pitch)) nearest = l;
        }
        g_tilt_level = nearest;
        memory.store8(level_at, static_cast<std::uint8_t>(nearest));
    }
    if (!g_stick_tilted) return; // the game's own view of the level

    if (!g_tilt_preset_block) g_tilt_preset_block = rt.allocate_kernel_block("analog camera preset", kPresetSize);
    if (!g_tilt_preset_block) return;
    const float pitch = std::clamp(g_tilt_pitch, curve.back().pitch(), curve.front().pitch()); // areas differ
    const CameraView view = tilt_curve_view(curve, pitch);
    for (std::size_t i = 0; i < view.preset.size(); ++i) {
        memory.store32(*g_tilt_preset_block + static_cast<std::uint32_t>(i) * 4u,
                       std::bit_cast<std::uint32_t>(view.preset[i]));
    }
    memory.store32(camera + kCameraPreset, *g_tilt_preset_block);
    memory.store32(camera + kCameraFov, std::bit_cast<std::uint32_t>(view.fov)); // the game's wider one, if set, follows
}

// The disc's product code ("ULES01213") from its PARAM.SFO, which ad hoc servers use to group the players of one game.
std::string disc_product_code(const std::filesystem::path &disc_image) {
    try {
        mhf::psp::IsoImage image(disc_image);
        if (const auto entry = image.find("/PSP_GAME/PARAM.SFO")) {
            if (const auto sfo = mhf::psp::ParamSfo::parse(image.read_file(*entry, 0, entry->size))) return sfo->string("DISC_ID");
        }
    } catch (const std::exception &) {
    }
    return {};
}

// "MHForever - <the disc's own title>": the window names the game that is running. The title comes from the disc image's
// PARAM.SFO (upper-case titles are shown in title case); without a readable image the window is just "MHForever".
std::string window_title(const std::filesystem::path &disc_image) {
    std::string title;
    try {
        if (!disc_image.empty()) {
            mhf::psp::IsoImage image(disc_image);
            if (const auto entry = image.find("/PSP_GAME/PARAM.SFO")) {
                if (const auto sfo = mhf::psp::ParamSfo::parse(image.read_file(*entry, 0, entry->size))) {
                    title = sfo->string("TITLE");
                }
            }
        }
    } catch (const std::exception &) {
    }
    // The disc's title carries a trademark sign (UTF-8 "\xE2\x84\xA2" or "\xC2\xAE"): not wanted in a window title.
    for (const char *mark : {"\xE2\x84\xA2", "\xC2\xAE"}) {
        for (std::size_t at = title.find(mark); at != std::string::npos; at = title.find(mark)) title.erase(at, std::strlen(mark));
    }
    while (!title.empty() && (title.back() == ' ' || title.back() == '\n')) title.pop_back();
    // A patched disc may end its title with its own version ("... COMPLETE v1.4.0"): dropped.
    if (const auto space = title.rfind(' '); space != std::string::npos && space + 2 < title.size() &&
        (title[space + 1] == 'v' || title[space + 1] == 'V') && title[space + 2] >= '0' && title[space + 2] <= '9') {
        title.erase(space);
    }
    // The taskbar cuts long window titles: a title longer than the retail "MONSTER HUNTER FREEDOM UNITE" (FUComplete's
    // "MONSTER HUNTER FREEDOM UNITE COMPLETE") drops its "MONSTER HUNTER " prefix, as the window already says MHForever.
    constexpr std::string_view kPrefix = "MONSTER HUNTER ";
    if (title.size() > 30 && title.size() > kPrefix.size()) {
        bool prefix = true;
        for (std::size_t i = 0; i < kPrefix.size(); ++i) {
            const char c = title[i] >= 'a' && title[i] <= 'z' ? static_cast<char>(title[i] - 'a' + 'A') : title[i];
            prefix = prefix && c == kPrefix[i];
        }
        if (prefix) title.erase(0, kPrefix.size());
    }
    if (title.empty()) return "MHForever";
    bool all_upper = true;
    for (const char c : title) all_upper = all_upper && !(c >= 'a' && c <= 'z');
    if (all_upper) {
        bool word_start = true;
        for (char &c : title) {
            const bool letter = c >= 'A' && c <= 'Z';
            if (letter && !word_start) c = static_cast<char>(c - 'A' + 'a');
            word_start = c == ' ' || c == '-';
        }
    }
    return "MHForever - " + title;
}

// --extract-wiki: the game wiki's data from the player's own copy (games/mhfu/wiki, docs/17-wiki.md), written to `out`
// for the launcher. Runs before anything else starts and exits: no window, no game.
int extract_wiki(const std::filesystem::path &iso_path, const std::string &exe_path, const std::filesystem::path &out) {
    namespace wiki = mhf::mhfu::wiki;
    wiki::Layout layout;
    layout.items = region::mh_wiki_items;
    layout.blade_weapons = region::mh_wiki_blade_weapons;
    layout.gun_weapons = region::mh_wiki_gun_weapons;
    layout.weapon_model_classes = region::mh_wiki_weapon_model_classes;
    layout.attack_multipliers = region::mh_wiki_attack_multipliers;
    layout.sharpness_bars = region::mh_wiki_sharpness_bars;
    layout.blade_descriptions = region::mh_wiki_blade_descriptions;
    layout.gun_descriptions = region::mh_wiki_gun_descriptions;
    layout.armor = region::mh_wiki_armor;
    layout.armor_descriptions = region::mh_wiki_armor_descriptions;
    layout.decorations = region::mh_wiki_decorations;
    layout.skill_activations = region::mh_wiki_skill_activations;
    layout.create_recipes = {region::mh_wiki_recipes_head,  region::mh_wiki_recipes_chest, region::mh_wiki_recipes_arms,
                             region::mh_wiki_recipes_waist, region::mh_wiki_recipes_legs,  region::mh_wiki_recipes_blade,
                             region::mh_wiki_recipes_gun};
    layout.decoration_recipes = region::mh_wiki_decoration_recipes;
    layout.weapon_upgrades = region::mh_wiki_weapon_upgrades;
    layout.combo_list = region::mh_wiki_combo_list;
    layout.combo_index = region::mh_wiki_combo_index;
    layout.combo_records = region::mh_wiki_combo_records;
    layout.combo_rates = region::mh_wiki_combo_rates;
    layout.item_icon_colors = region::mh_wiki_item_icon_colors;
    layout.sprites = region::mh_wiki_sprites;
    layout.weapon_class_sprites = region::mh_wiki_weapon_class_sprites;
    layout.item_icon_sprites = region::mh_wiki_item_icon_sprites;
    layout.rarity_colors = region::mh_wiki_rarity_colors;
    layout.rarity_palette = region::mh_wiki_rarity_palette;
    if (region::mh_wiki_lobby_overlay_file && region::mh_wiki_lobby_overlay_address)
        layout.lobby_overlay = wiki::Layout::Overlay{*region::mh_wiki_lobby_overlay_file, *region::mh_wiki_lobby_overlay_address};
    if (region::mh_wiki_farm_overlay_file && region::mh_wiki_farm_overlay_address)
        layout.farm_overlay = wiki::Layout::Overlay{*region::mh_wiki_farm_overlay_file, *region::mh_wiki_farm_overlay_address};
    // Each shop's stages: the village store and the Pokke Points shop have 8, the guild store 9, Granny's 5 stocks.
    for (const auto &[id, lists, count] : {std::tuple{"village", region::mh_wiki_shop_village, 8u},
                                           {"guild", region::mh_wiki_shop_guild, 9u},
                                           {"granny", region::mh_wiki_shop_granny, 5u},
                                           {"pokke_points", region::mh_wiki_shop_pokke_points, 8u}})
        if (lists) layout.shops.push_back({id, *lists, count});
    for (const auto table : {region::mh_wiki_farm_mining_1, region::mh_wiki_farm_mining_2, region::mh_wiki_farm_mining_3,
                             region::mh_wiki_farm_mining_4, region::mh_wiki_farm_mining_5, region::mh_wiki_farm_mining_6})
        if (table) layout.farm_mining.push_back(*table);
    for (const auto table : {region::mh_wiki_farm_bugs_1, region::mh_wiki_farm_bugs_2, region::mh_wiki_farm_bugs_3,
                             region::mh_wiki_farm_bugs_4, region::mh_wiki_farm_bugs_5})
        if (table) layout.farm_bugs.push_back(*table);
    layout.farm_fishing = region::mh_wiki_farm_fishing;
    layout.farm_field = region::mh_wiki_farm_field;
    // The seeds' item ids: Red, Green and Yellow Seed.
    for (const auto &[seed, table] : {std::pair{std::uint16_t{194}, region::mh_wiki_farm_seed_red},
                                      {std::uint16_t{195}, region::mh_wiki_farm_seed_green},
                                      {std::uint16_t{196}, region::mh_wiki_farm_seed_yellow}})
        if (table) layout.farm_seeds.push_back({seed, *table});
    layout.farm_trenya = region::mh_wiki_farm_trenya;
    layout.drop_rows = region::mh_wiki_drop_rows;
    layout.carve_lists = region::mh_wiki_carve_lists;
    layout.carve_list_count = region::mh_wiki_carve_list_count.value_or(0);
    layout.reward_lists = region::mh_wiki_reward_lists;
    layout.reward_list_count = region::mh_wiki_reward_list_count.value_or(0);
    layout.reward_descriptors = region::mh_wiki_reward_descriptors;
    layout.capture_draws = region::mh_wiki_capture_draws;
    layout.break_draws = region::mh_wiki_break_draws;
    for (const auto &[language, file] : {std::pair{"en", region::mh_wiki_text_en}, {"fr", region::mh_wiki_text_fr},
                                         {"de", region::mh_wiki_text_de}, {"it", region::mh_wiki_text_it},
                                         {"es", region::mh_wiki_text_es}, {"ja", region::mh_wiki_text_ja}})
        if (file) layout.texts.push_back({language, *file});
    layout.quest_files_first = region::mh_wiki_quest_files_first;
    layout.quest_files_last = region::mh_wiki_quest_files_last;
    layout.quest_data_first = region::mh_wiki_quest_data_first;
    layout.quest_data_last = region::mh_wiki_quest_data_last;
    layout.quest_key = region::mh_wiki_quest_key;
    layout.item_icon_file = region::mh_wiki_item_icon_file;
    // A quest's text blocks: a Japanese slot (unused in the Western releases), then English, German, French, Spanish
    // and Italian. The Japanese release (and FUComplete, which translates it) has the first one alone, in the menu
    // text's language.
    layout.quest_languages = {"", "en", "de", "fr", "es", "it"};
    if (region::mh_wiki_quest_one_language && !layout.texts.empty()) layout.quest_languages = {layout.texts.front().language};
    if (layout.texts.empty()) {
        std::fprintf(stderr, "[mhfu] --extract-wiki: the wiki is not mapped for this release\n");
        return 3;
    }
    try {
        std::ifstream file(exe_path, std::ios::binary | std::ios::ate);
        if (!file || file.tellg() <= 0 || file.tellg() > 64 * 1024 * 1024) throw std::runtime_error("cannot read the executable");
        std::vector<std::uint8_t> exe(static_cast<std::size_t>(file.tellg()));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char *>(exe.data()), static_cast<std::streamsize>(exe.size())))
            throw std::runtime_error("cannot read the executable");
        const auto tables = mhf::mhfu::find_substitution_table_candidates(exe);
        const wiki::ElfImage image(std::move(exe));
        mhf::psp::IsoImage iso(iso_path);
        const auto entry = iso.find("/PSP_GAME/USRDIR/DATA.BIN");
        if (!entry) throw std::runtime_error("DATA.BIN is not on the disc");
        const auto data = mhf::mhfu::DataBin::open(
            [&](std::uint64_t offset, std::size_t size) { return iso.read_file(*entry, offset, size); }, entry->size,
            tables);
        if (!data) throw std::runtime_error("DATA.BIN could not be opened");
        wiki::Input input;
        input.disc_id = disc_product_code(iso_path);
        input.encode_png = [](std::uint32_t width, std::uint32_t height, std::span<const std::uint32_t> rgba) {
            return mhf::psp::textures::encode_png(width, height, rgba.data());
        };
        input.read = [&](std::uint32_t address, std::span<std::uint8_t> bytes) { return image.read(address, bytes); };
        input.file = [&](std::uint32_t id) {
            if (id >= data->files().size() || data->files()[id].size > 16u * 1024 * 1024) return std::vector<std::uint8_t>{};
            return data->read(id);
        };
        const auto result = wiki::extract(input, layout);
        std::error_code ec;
        std::filesystem::create_directories(out.parent_path(), ec);
        auto partial = out;
        partial += ".part";
        {
            std::ofstream o(partial, std::ios::binary | std::ios::trunc);
            o.write(result.json.data(), static_cast<std::streamsize>(result.json.size()));
            if (!o) throw std::runtime_error("cannot write " + partial.string());
        }
        std::filesystem::rename(partial, out); // all or nothing: the launcher never reads a half-written file
        std::fprintf(stderr, "[mhfu] wiki: %s -> %s\n", result.summary.c_str(), out.string().c_str());
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "[mhfu] --extract-wiki failed: %s\n", e.what());
        return 1;
    }
}

} // namespace

int main(int argc, char **argv) {
    mhf::psp::RuntimeOptions options;
    std::string exe;
    std::filesystem::path dump_folder;
    unsigned dump_every = 30;
    double dump_from = 0.0; // seconds of run time before frames are dumped
    double seconds = 0;
    bool window = false;
    bool auto_dialogs = false;
    bool software = false; // --software: draw with the CPU renderer even in a window
    int render_scale = 4;  // --scale N: internal resolution = N x 480x272 (GPU renderer)
    bool fullscreen = false;
    std::string texture_filter = "auto"; // --texture-filter auto|linear|nearest (enhancement, auto by default)
    bool smaa = false; // --smaa: SMAA 1x anti-aliasing on 3D scenes (enhancement, off by default)
    int target_fps = 30; // --fps N: 30 (the game's own rate) or a multiple of it up to 180
    int hud_size = 100; // --hud-size N: the quest HUD's size in percent (enhancement)
    bool widescreen = false; // --widescreen: the 3D fills a window wider than the PSP's screen (enhancement)
    // The projected shadows (enhancement): --projected-shadows turns them on, --no-whole-map-shadows leaves only the hunter and
    // monsters casting, --shadow-quality 0..2 (low by default), --shadow-darkness 0..100 (50: as each zone was tuned).
    bool projected_shadows = false, whole_map_shadows = true;
    int shadow_quality = 0, shadow_darkness = 50;
    bool true_weapon_values = false; // --true-weapon-values: menus show attack and element without display multipliers
    bool fast_supply_box = false; // --fast-supply-box: the supply box takes the next button soon after a take-out
    bool hall_felyne_meal = false;       // --hall-felyne-meal: Triangle at a hall table opens the Felyne Kitchen's meals
    bool hall_change_equipment = false; // --hall-change-equipment: the hall's Small Item Box offers Change Equipment
    bool extended_halls = false; // --extended-halls: the hub, in halls of its own (hall_extended.hpp)
    bool smithy_browse = false; // --smithy-browse: the smithy's lists scroll with the R or Info panel open
    bool smithy_layout = false; // --smithy-layout: with Info open, Info on the left and the list with materials on the right
    bool analog_camera = false; // --analog-camera: the right stick turns and tilts the camera by how far it is pushed
    bool horn_songs = false; // --horn-songs: the hunting horn's songs over the quest HUD (enhancement)
    bool sharpness_gauge = false; // --sharpness-gauge: how much of the sharpness colour is left, on the blade (enhancement)
    std::string horn_songs_place = "next-to-sheet"; // --horn-songs-place: where (overlay/song_panel.hpp, parse_song_spot)
    mhf::host::KeyBindings keyboard; // --keymap: the launcher's keyboard bindings
    mhf::host::PadBindings controller; // --padmap: the launcher's controller bindings
    std::string controls_file;         // --controls-file: where the in-game menu writes the bindings the player changes
    std::string texture_pack;          // --texture-pack: a texture pack's folder (MHF_TEXTURE_PACK too; the argument wins)
    bool pack_mipmaps = false;         // --pack-mipmaps: mip levels made for the pack's images that ship none
    int anisotropy = 16;               // --anisotropy N: the pack's anisotropic filtering, 1 (off) to 16
    std::string friends_file, friend_actions_file; // --friends-file, --friend-actions-file: friends in the Online tab
    std::string adhoc_nick;            // --adhoc-nick: the name other players see online (default: --name)
    std::vector<ScriptedPress> script;
    std::string wiki_out;       // --extract-wiki <file>
    bool language_pick = false; // --language was given: the game screen that confirms it is answered by one press
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--iso" && i + 1 < argc) options.disc_image = argv[++i];
        else if (a == "--exe" && i + 1 < argc) exe = argv[++i];
        else if (a == "--memstick" && i + 1 < argc) options.memstick_root = argv[++i];
        else if (a == "--trace") options.trace_imports = true;
        else if (a == "--quiet-overlays") g_log_overlays = false;
        else if (a == "--dump-frames" && i + 1 < argc) dump_folder = argv[++i];
        else if (a == "--dump-every" && i + 1 < argc) dump_every = static_cast<unsigned>(std::stoul(argv[++i]));
        else if (a == "--dump-from" && i + 1 < argc) dump_from = std::stod(argv[++i]);
        else if (a == "--seconds" && i + 1 < argc) seconds = std::stod(argv[++i]);
        else if (a == "--window") window = true;
        else if (a == "--software") software = true;
        else if (a == "--scale" && i + 1 < argc) render_scale = std::clamp(std::stoi(argv[++i]), 1, 10);
        else if (a == "--fullscreen") fullscreen = true;
        else if (a == "--smooth-textures") texture_filter = "linear"; // deprecated alias for --texture-filter linear
        else if (a == "--texture-filter" && i + 1 < argc) {
            const std::string mode = argv[++i];
            if (mode == "auto" || mode == "linear" || mode == "nearest") texture_filter = mode;
            else std::fprintf(stderr, "[mhfu] --texture-filter: unknown mode '%s' (auto, linear, nearest), ignored\n", mode.c_str());
        }
        else if (a == "--smaa") smaa = true; // enhancement, off by default
        else if (a == "--fps" && i + 1 < argc) target_fps = std::clamp(std::stoi(argv[++i]), 30, 180); // enhancement
        else if (a == "--hud-size" && i + 1 < argc) hud_size = std::clamp(std::stoi(argv[++i]), 50, 100); // enhancement
        else if (a == "--widescreen") widescreen = true; // enhancement, off by default
        else if (a == "--projected-shadows") projected_shadows = true; // enhancement, off by default
        else if (a == "--no-whole-map-shadows") whole_map_shadows = false;
        else if (a == "--shadow-quality" && i + 1 < argc) shadow_quality = std::clamp(std::stoi(argv[++i]), 0, 2);
        else if (a == "--shadow-darkness" && i + 1 < argc) shadow_darkness = std::clamp(std::stoi(argv[++i]), 0, 100);
        else if (a == "--true-weapon-values") true_weapon_values = true; // enhancement, off by default
        else if (a == "--fast-supply-box") fast_supply_box = true; // enhancement, off by default
        else if (a == "--hall-change-equipment") hall_change_equipment = true; // research, off by default
        else if (a == "--hall-hub") hall_change_equipment = g_hall_hub = true; // research: a 5th player as a figurant
        else if (a == "--hall-felyne-meal") hall_felyne_meal = true;           // research, off by default
        else if (a == "--hall-no-group") extended_halls = g_departure_lab = true;
        else if (a == "--extended-halls") extended_halls = true;               // off by default
        else if (a == "--smithy-browse") smithy_browse = true; // enhancement, off by default
        else if (a == "--smithy-layout") smithy_layout = true; // enhancement, off by default; needs --smithy-browse
        else if (a == "--analog-camera") analog_camera = true; // enhancement, off by default
        else if (a == "--analog-camera-turn-speed" && i + 1 < argc)
            g_turn_speed = static_cast<float>(std::clamp(std::stoi(argv[++i]), 50, 200)) / 100.0f; // in percent
        else if (a == "--analog-camera-tilt-speed" && i + 1 < argc)
            g_tilt_speed = static_cast<float>(std::clamp(std::stoi(argv[++i]), 50, 200)) / 100.0f; // in percent
        else if (a == "--mouse-camera") g_mouse_camera = true; // enhancement, off by default; works with --analog-camera
        else if (a == "--mouse-camera-speed" && i + 1 < argc)
            g_mouse_speed = static_cast<float>(std::clamp(std::stoi(argv[++i]), 25, 300)) / 100.0f; // in percent
        else if (a == "--skip-intro") g_skip_intro = true; // enhancement, off by default
        else if (a == "--gathering-indicators") g_gathering.indicators = true;
        else if (a == "--auto-gathering-tools") g_gathering.automatic_tools = true;
        else if (a == "--hold-to-gather") g_gathering.hold_to_gather = true; // enhancement, off by default
        else if (a == "--horn-songs") horn_songs = true; // enhancement
        else if (a == "--sharpness-gauge") sharpness_gauge = true; // enhancement, off by default
        else if (a == "--horn-songs-place" && i + 1 < argc) horn_songs_place = argv[++i];
        else if (a == "--music-volume" && i + 1 < argc) options.music_volume = std::clamp(std::stoi(argv[++i]), 0, 100);
        else if (a == "--sfx-volume" && i + 1 < argc) options.sfx_volume = std::clamp(std::stoi(argv[++i]), 0, 100);
        else if (a == "--language" && i + 1 < argc) {
            // The PSP's system language, which the game reads with sceUtilityGetSystemParamInt(8). English by default.
            const std::string_view code = argv[++i];
            const auto found = std::find_if(std::begin(kLanguages), std::end(kLanguages),
                                            [code](const auto &entry) { return entry.first == code; });
            if (found == std::end(kLanguages)) {
                std::fprintf(stderr, "error: unknown --language '%.*s' (en, fr, de, es, it, jp)\n",
                             static_cast<int>(code.size()), code.data());
                return 2;
            }
            options.system_language = found->second;
            language_pick = true; // the screen that answers after the highlight is satisfied by the game itself
        }
        else if (a == "--keymap" && i + 1 < argc) keyboard = mhf::host::parse_keymap(argv[++i]);
        else if (a == "--padmap" && i + 1 < argc) controller = mhf::host::parse_padmap(argv[++i]);
        else if (a == "--controls-file" && i + 1 < argc) controls_file = argv[++i];
        else if (a == "--texture-pack" && i + 1 < argc) texture_pack = argv[++i];
        else if (a == "--pack-mipmaps") pack_mipmaps = true;
        else if (a == "--anisotropy" && i + 1 < argc) anisotropy = std::clamp(std::stoi(argv[++i]), 1, 16);
        else if (a == "--friends-file" && i + 1 < argc) friends_file = argv[++i];
        else if (a == "--friend-actions-file" && i + 1 < argc) friend_actions_file = argv[++i];
        else if (a == "--adhoc-server" && i + 1 < argc) options.adhoc_server = argv[++i]; // online play: an ad hoc server (PPSSPP's)
        else if (a == "--adhoc-nick" && i + 1 < argc) adhoc_nick = argv[++i];
        else if (a == "--adhoc-room" && i + 1 < argc) options.adhoc_room = argv[++i]; // a private room's code
        else if (a == "--adhoc-mac" && i + 1 < argc) {
            if (!mhf::psp::parse_adhoc_mac(argv[++i], options.adhoc_mac)) std::fprintf(stderr, "[mhfu] --adhoc-mac: not a MAC address, ignored\n");
        }
        else if (a == "--input" && i + 1 < argc) script = parse_input_script(argv[++i]);
        else if (a == "--name" && i + 1 < argc) options.osk_default_text = argv[++i]; // text typed into keyboards
        else if (a == "--font" && i + 1 < argc) options.custom_font = argv[++i]; // a font file of the player's
        else if (a == "--auto-dialogs") auto_dialogs = true; // system dialogs answer at once even in a window
        else if (a == "--extract-wiki" && i + 1 < argc) wiki_out = argv[++i]; // the wiki's data, then exit
        else {
            std::fprintf(stderr, "usage: %s --iso <image.iso> --exe <decrypted executable> [--trace] [--memstick <dir>]\n",
                         argv[0]);
            return 2;
        }
    }
    if (options.disc_image.empty() || exe.empty()) {
        std::fprintf(stderr, "error: --iso and --exe are required\n");
        return 2;
    }
    if (!wiki_out.empty()) return extract_wiki(options.disc_image, exe, mhf::psp::textures::from_utf8(wiki_out));
    if constexpr (!kTrueWeaponValuesMapped) {
        if (true_weapon_values) {
            std::fprintf(stderr, "[mhfu] --true-weapon-values: not mapped for this release, ignored\n");
            true_weapon_values = false;
        }
    }
    // In a window the player answers the system dialogs (messages, keyboard, save/load) on screen.
    options.interactive_dialogs = window && !auto_dialogs;
    if (texture_pack.empty()) {
        if (const char *pack = std::getenv("MHF_TEXTURE_PACK")) texture_pack = pack;
    }
    if (options.adhoc_server.empty()) {
        if (const char *server = std::getenv("MHF_ADHOC_SERVER")) options.adhoc_server = server; // until the launcher sets it
    }
    // Extended halls: the hub is set up for the session and applies in the extended halls' room only (a private room's
    // code is kept, so friends meet in a private extended room; all of them need the option). The Game tab's switch
    // goes back to the normal halls and returns, from the next hall entered on.
    if (extended_halls) {
        g_hall_hub = hall_change_equipment = true;
        if (options.adhoc_room.empty()) options.adhoc_room = g_departure_lab ? "NGHALL01" : hall::kExtendedHallsRoom;
    }
    g_hub_set_up = g_hall_hub;
    const std::string hub_room = options.adhoc_room; // --hall-hub alone: the halls it starts in
    options.adhoc_nickname = adhoc_nick.empty() ? options.osk_default_text : adhoc_nick;
    if (!options.adhoc_server.empty()) options.adhoc_product_code = disc_product_code(options.disc_image);
    // The halls' names start with these (docs/14-rooms-and-friends.md section 1): Freedom Unite's two modes, and the
    // Japanese release's "集会所" in Shift-JIS. Any other prefix the game uses is learnt when it joins a hall.
    options.adhoc_hall_prefixes = {"MHP2Q0", "MHP2A0", "\x8F\x57\x89\xEF\x8F\x8A"};
    try {
        // The hall hub's figurant pool (about 0x4A900 bytes each) does not fit in the 32 MB PSP's free memory: the
        // PSP-2000's 64 MB, whose user partition then has the rest.
        if (g_hall_hub) options.ram_size = 64u * 1024u * 1024u;
        Runtime runtime{options};
        runtime.load_elf(exe);
        read_display_multipliers(runtime);
        g_true_weapon_values = true_weapon_values;
        const auto programs = mhf::psp::generated::mhfu_programs();
        for (std::size_t i = 1; i < programs.size(); ++i) {
            runtime.add_overlay(*programs[i]);
        }
        runtime.register_hook("mh_overlay_prepare", &on_overlay_prepare);
        // Hooks that read a switch every time, so the in-game menu can turn their enhancement on and off.
        g_fast_supply_box = fast_supply_box;
        runtime.register_hook("mh_supply_box_update", &on_supply_box_update);
        if (hall_change_equipment && kHallEquipmentMapped) {
            for (const char *patch : kHallEquipmentPatches) runtime.enable_patch(patch);
            reserve_staging_block(runtime);
            runtime.register_hook("mh_lobby_model_memory_set", &on_lobby_model_memory_set);
            runtime.register_hook("mh_model_slots_copy", &on_model_slots_copy);
            runtime.register_hook("mh_player_fix_vram_end", &on_player_fix_vram_end);
            runtime.register_hook("mh_player_draw", &on_player_draw);
            runtime.register_hook("mh_label_peer_index", &on_label_peer_index);
            if (clone_test() || g_hall_hub) runtime.enable_patch("mh_label_players_bound");
            runtime.register_hook("mh_label_name_ready", &on_label_name_ready);
            runtime.register_hook("mh_label_player", &on_label_player);
            runtime.register_hook("mh_players_modified", &on_players_modified);
            runtime.register_hook("mh_players_hair_moved", &on_players_hair_moved);
            runtime.register_hook("mh_players_deleting", &on_players_deleting);
            runtime.register_hook("mh_label_member_rows", &on_member_rows);
            runtime.register_hook("mh_label_members_done", &on_members_done);
            runtime.register_hook("mh_hall_player_info_update", &on_player_info_update);
            runtime.register_hook("mh_hall_player_info_updated", &on_player_info_end);
            runtime.register_hook("mh_hall_player_info_draw", &on_player_info_draw);
            runtime.register_hook("mh_hall_player_info_drawn", &on_player_info_end);
            if (g_hall_hub) {
                runtime.register_hook("mh_hall_give_list", &on_give_list);
                runtime.register_hook("mh_hall_give_peer", &on_give_peer);
                runtime.register_hook("mh_hall_receive_input", &on_receive_input);
                runtime.register_hook("mh_hall_receive_done", &on_player_info_end);
                runtime.register_hook("mh_hall_receive_draw", &on_receive_draw);
                runtime.register_hook("mh_hall_receive_drawn", &on_player_info_end);
                runtime.register_hook("mh_hall_gift_send", &on_gift_send);
                runtime.register_hook("mh_hall_gift_present", &on_gift_present);
                runtime.register_hook("mh_hall_gift_read", &on_gift_read);
                runtime.register_hook("mh_hall_gift_name", &on_gift_name);
                runtime.register_hook("mh_hall_card_open", &on_card_open);
                runtime.register_hook("mh_hall_card_input", &on_card_input);
                runtime.register_hook("mh_hall_card_target", &on_card_target);
                runtime.register_hook("mh_hall_card_wait", &on_card_wait);
                runtime.set_adhoc_visible_peers(3);
                runtime.set_adhoc_hub_room(hub_room);
                runtime.register_hook("mh_hall_board_poll", &on_board_poll);
                runtime.register_hook("mh_hall_board_host", &on_board_host);
                runtime.register_hook("mh_hall_board_join_result", &on_board_join_result);
                runtime.set_adhoc_send_observer(&on_game_datagram_sent);
            }
            if constexpr (kHallAppearanceMapped) {
                runtime.set_adhoc_message_handler(&on_adhoc_message);
                runtime.register_hook("mh_lobby_peers_update", &on_lobby_peers_update);
                if (clone_test()) hub_log("[hub] test on: slot %u, staging 0x%08X\n", clone_slot(), g_staging_block);
            }
        } else if (hall_change_equipment) {
            std::fprintf(stderr, "[mhfu] --hall-change-equipment: not mapped for this release, ignored\n");
        }
        if ((hall_felyne_meal || g_hall_hub) && kHallMealGuideMapped) {
            runtime.register_hook("mh_hall_guide_text", &on_hall_guide_text);
            if (std::getenv("MHF_HUB_TRACE") != nullptr) {
                runtime.register_hook("mh_log_line", &on_log_line<'a'>);
                runtime.register_hook("mh_log_line_b", &on_log_line<'b'>);
                runtime.register_hook("mh_log_line_c", &on_log_line<'c'>);
                runtime.register_hook("mh_log_line_d", &on_log_line<'d'>);
                runtime.register_hook("mh_format", &on_format);
            }
            if (!hall_felyne_meal) runtime.register_hook("mh_hall_guide_done", &on_hall_guide_done);
        }
        if (hall_felyne_meal && kHallMealMapped) {
            runtime.register_hook("mh_hall_seat_update", &on_hall_seat_update);
            runtime.register_hook("mh_hall_seat_buttons", &on_hall_seat_buttons);
            if constexpr (kHallMealGuideMapped) {
                runtime.register_hook("mh_hall_guide_stand_up", &on_hall_guide_stand_up);
                runtime.register_hook("mh_hall_guide_done", &on_hall_guide_done);
            }
        } else if (hall_felyne_meal) {
            std::fprintf(stderr, "[mhfu] --hall-felyne-meal: not mapped for this release, ignored\n");
        }
        g_gathering.language = language_pick ? options.system_language
                               : kFucomplete ? 1 : disc_product_code(options.disc_image) == "ULJM05500" ? 0 : options.system_language;
        bool gathering_icons_loaded = false;
        const auto load_gathering_icons = [&] {
            if (gathering_icons_loaded) return;
            gathering_icons_loaded = true; // failed loads keep the text fallback; do not retry every frame
            const char *gathering_icons = "unavailable (text fallback)";
            unsigned gathering_pack_atlases = 0;
            if (region::mh_gathering_hud_file && region::mh_gathering_items_file) {
                std::unique_ptr<mhf::psp::textures::Pack> pack;
                if (!texture_pack.empty()) {
                    const auto game_id = disc_product_code(options.disc_image);
                    const auto folder = mhf::psp::textures::Pack::locate(texture_pack, game_id);
                    std::string error;
                    if (!folder.empty()) pack = mhf::psp::textures::Pack::open(folder, game_id, error);
                }
                if (auto art = mhf::mhfu::load_game_gathering_art(options.disc_image, exe,
                        *region::mh_gathering_hud_file, *region::mh_gathering_items_file, pack.get(), &gathering_pack_atlases)) {
                    g_gathering.set_icons(std::move(*art));
                    gathering_icons = gathering_pack_atlases ? "selected texture pack" : "original game textures";
                }
            }
            std::fprintf(stderr, "[gathering] icons: %s (%u/2 pack atlases, originals for the rest)\n",
                         gathering_icons, gathering_pack_atlases);
        };
        if (g_gathering.indicators || g_gathering.automatic_tools) load_gathering_icons();
        runtime.register_hook("mh_gathering_prompt_update", &on_gathering_update);
        runtime.register_hook("mh_pad_updated", &on_pad_updated); // --hold-to-gather gives the game its presses here
        runtime.register_hook("mh_draw_wait", &on_draw_wait); // sleeps through the game's wait for its drawing
        runtime.register_hook("mh_intro_title_screen", &on_intro_title_screen); // --skip-intro's sound banks
        if (smithy_layout) smithy_browse = true; // the layout scrolls the list with Info open
        if (smithy_browse && kSmithyBrowseMapped) {
            for (const char *patch : kSmithyBrowsePatches) runtime.enable_patch(patch);
            runtime.register_hook("mh_smithy_create_list_update", &on_smithy_create_list_update);
            runtime.register_hook("mh_smithy_improve_list_update", &on_smithy_improve_list_update);
            if (smithy_layout && kSmithyLayoutMapped) {
                for (const char *patch : kSmithyLayoutPatches) runtime.enable_patch(patch);
                runtime.register_hook("mh_smithy_panel_draw", &on_smithy_panel_draw);
                runtime.register_hook("mh_smithy_model_update", &on_smithy_model_update);
                g_smithy_layout = true;
            } else if (smithy_layout) {
                std::fprintf(stderr, "[mhfu] --smithy-layout: not mapped for this release, ignored\n");
            }
        } else if (smithy_browse) {
            std::fprintf(stderr, "[mhfu] --smithy-browse: not mapped for this release, ignored\n");
        }
        g_analog_camera = analog_camera;
        { // the region map's call patches (FUComplete's camera function runs in the interpreter, which runs them too)
            runtime.register_hook("mh_camera_aspect_made", &on_camera_aspect_made); // widescreen
            runtime.register_hook("mh_camera_aspect_reset", &on_camera_aspect_reset);
            runtime.register_hook("mh_camera_aspect_culling", &on_camera_aspect_culling);
            runtime.register_hook("mh_camera_buttons_copied", &on_camera_buttons_copied);
            runtime.register_hook("mh_camera_turn_buttons_test", &on_camera_turn_buttons_test);
            runtime.register_hook("mh_camera_turn_amount_chosen", &on_camera_turn_amount_chosen);
            runtime.register_hook("mh_camera_tilt_preset_chosen", &on_camera_tilt_preset_chosen);
        }
        std::function<void()> extra;
        if (!dump_folder.empty() || seconds > 0 || !script.empty() || language_pick) {
            if (!dump_folder.empty()) std::filesystem::create_directories(dump_folder);
            auto *rt = &runtime;
            std::uint64_t last_vblank = 0;
            unsigned frame = 0;
            double script_end = 0;
            for (const auto &p : script) script_end = std::max(script_end, p.at_seconds + p.duration + 0.1);
            // The boot's language screen is the first screen that waits for input. When the player picked a language
            // with --language (the launcher shortcut already selects it), the game highlights that language, so one
            // confirm press satisfies the screen and the boot goes on without a language step.
            //
            // Sending the press blind (a fixed time after the boot) races the player's first seconds: on a slow boot
            // it could land before the screen, on a fast one long after. Instead the press waits for the screen: the
            // boot's scene counter (a data symbol of the region, see kLanguageScreenStageAddress) steps through its
            // start-up screens and holds a known value while the language screen waits, verified against dumps of the
            // whole guest RAM paired with the dumped display.
            // The language is preselected by the runtime's answer either way; the press only happens where the
            // region's symbol map names that counter.
            // The marker fires while the screen is still fading in and ignoring input, so the cross is pulsed (press
            // and release, each ~150 ms) until the screen answers and the stage moves on. A fresh press is what the
            // screen reads; a cross merely held since the fade-in never counts. The sequence is capped and sent once.
            constexpr std::uint64_t kLanguagePressMaxUs = 6000000;
            constexpr std::uint64_t kLanguagePulseUs = 9 * mhf::psp::kVblankPeriodUs;
            bool language_screen_handled = false;
            std::uint64_t language_press_deadline = 0;
            extra = [=]() mutable {
                const std::uint64_t now = rt->now_us();
                if (seconds > 0 && static_cast<double>(now) > seconds * 1e6) {
                    std::fprintf(stderr, "[mhfu] time limit reached\n");
                    rt->dump_threads();
                    rt->exit_program_from_host(0);
                }
                const std::uint32_t stage =
                    kLanguageScreenStageAddress ? rt->memory().load32(*kLanguageScreenStageAddress) : 0u;
                const bool language_screen_up =
                    kLanguageScreenStageAddress.has_value() && stage == kLanguageScreenStageValue;
                if (language_pick && !language_screen_handled && language_screen_up) {
                    language_screen_handled = true; // one press sequence: the screen answers and the boot continues
                    language_press_deadline = now + kLanguagePressMaxUs;
                }
                const bool answering_language_screen =
                    language_pick && language_screen_handled && language_screen_up && now < language_press_deadline;
                const bool press_language = answering_language_screen && (now / kLanguagePulseUs) % 2 == 0;
                // The pad state is refreshed on every poll while answering, including the released half: leaving it
                // untouched would keep the cross latched and the screen would never see a fresh press. Only while
                // answering, though: the frontend sets the player's own input on the same poll before this runs, so
                // writing here afterwards would throw it away and leave the controls dead.
                // The script drives the pad until its last press is over; the player's own input works after it.
                if ((!script.empty() && static_cast<double>(now) / 1e6 < script_end) || answering_language_screen) {
                    mhf::psp::ControllerState pad;
                    for (const auto &p : script) {
                        const double t = static_cast<double>(now) / 1e6;
                        if (t < p.at_seconds || t >= p.at_seconds + p.duration) continue;
                        pad.buttons |= p.buttons;
                        if (p.stick_x != 0) pad.lx = static_cast<std::uint8_t>(128 + p.stick_x);
                        if (p.stick_y != 0) pad.ly = static_cast<std::uint8_t>(128 + p.stick_y);
                    }
                    if (press_language) pad.buttons |= mhf::psp::buttons::kCross;
                    pad.dpad_buttons = pad.buttons & (mhf::psp::buttons::kUp | mhf::psp::buttons::kDown |
                                                      mhf::psp::buttons::kLeft | mhf::psp::buttons::kRight);
                    mhf::psp::set_controller_state(*rt, pad);
                }
                // One dump per `dump_every` vblanks, even when the host is not polled on that exact vblank.
                const std::uint64_t slot = now / mhf::psp::kVblankPeriodUs / dump_every;
                if (dump_folder.empty() || slot == last_vblank || static_cast<double>(now) < dump_from * 1e6) return;
                last_vblank = slot;
                char name[32];
                std::snprintf(name, sizeof name, "frame_%06u.png", ++frame);
                mhf::psp::dump_display(*rt, dump_folder / name);
            };
        }
        // In a window the in-game menu can turn true weapon values on later, so they are looked after on every poll.
        if (true_weapon_values || (window && kTrueWeaponValuesMapped && !kFucomplete)) {
            // Headless runs then always have a host poll, so the kernel no longer reports a deadlock (kernel.cpp).
            extra = [rt = &runtime, previous = std::move(extra)]() {
                show_true_weapon_values(*rt);
                if (previous) previous();
            };
        }
#if defined(MHF_HAS_FRONTEND)
        mhf::psp::Frontend frontend;
        const mhf::psp::TextureFilter filter_mode =
            mhf::psp::parse_texture_filter(texture_filter).value_or(mhf::psp::TextureFilter::Auto);
        if (window && frontend.open(window_title(options.disc_image).c_str(), false, 2, !software, render_scale, fullscreen, filter_mode, target_fps, keyboard, controller)) {
            frontend.set_controls_file(controls_file);
            frontend.set_friends_files(friends_file, friend_actions_file);
            if (!texture_pack.empty()) frontend.set_texture_pack(texture_pack, disc_product_code(options.disc_image), pack_mipmaps, anisotropy);
            frontend.set_shadow_textures({std::begin(kShadowAirTextures), std::end(kShadowAirTextures)},
                                         {std::begin(kShadowSolidTextures), std::end(kShadowSolidTextures)},
                                         {}); // caves go by the zones below
            frontend.set_shadow_cave_zones({std::begin(kShadowCaveZones), std::end(kShadowCaveZones)});
            frontend.set_shadow_haze_textures({std::begin(kShadowHazeTextures), std::end(kShadowHazeTextures)});
            frontend.set_shadow_zone_suns(shadow_zone_suns());
            frontend.set_shadow_zones({std::begin(kShadowZoneNames), std::end(kShadowZoneNames)}, shadow_zone_textures());
            frontend.set_hud(hud_size);
            frontend.set_widescreen(widescreen);
            frontend.set_smaa(smaa);
            const char *shadow_env = std::getenv("MHF_SHADOW"); // MHF_SHADOW=1 turns them on as --projected-shadows does
            frontend.set_shadows(projected_shadows || (shadow_env != nullptr && shadow_env[0] != '0'), whole_map_shadows, shadow_quality,
                                 shadow_darkness);
            // The horn's songs over the quest HUD, read from the game a few times a second (horn_songs.hpp). The
            // in-game menu turns them on and off, so they are read even while off.
            g_gathering.input_blocked = [&frontend] { return frontend.game_input_blocked(); };
            frontend.offer_songs(horn_songs, mhf::overlay::parse_song_spot(horn_songs_place).value_or(mhf::overlay::SongSpot{}));
            // The sharpness gauge (sharpness.hpp), read with them; the Game tab turns it on and off.
            g_sharpness_gauge = sharpness_gauge;
            extra = [&frontend, rt = &runtime, songs = mhf::mhfu::HornSongs{}, read_at = std::uint64_t{0},
                     previous = std::move(extra)]() mutable {
                if (const std::uint64_t now = rt->now_us(); now - read_at >= 50'000) {
                    read_at = now;
                    frontend.set_song_panel(songs.read(*rt));
                    frontend.set_sharpness(g_sharpness_gauge ? mhf::mhfu::SharpnessGaugeReader{}.read(*rt) : std::nullopt);
                    auto sprites = g_gathering.sprites(*rt);
                    auto text = sprites.empty() ? g_gathering.hint(*rt) : std::string{};
                    frontend.set_game_hint(std::move(text), std::move(sprites));
                }
                if (previous) previous();
            };
            if (region::mh_gathering_probe && region::mh_gathering_interact) {
                frontend.add_game_option({"gatheringAssistance", "Gathering assistance",
                    "Shows nearby targets; Circle selects a usable pickaxe or bug net.",
                    false, g_gathering.indicators && g_gathering.automatic_tools ? 1 : 0, 0, 1, 1, "",
                    [&load_gathering_icons](int v) {
                        if (v != 0) load_gathering_icons();
                        g_gathering.indicators = g_gathering.automatic_tools = v != 0;
                    }});
            }
            if (region::mh_gathering_probe && region::mh_gathering_interact && region::mh_pad_pressed) {
                frontend.add_game_option({"holdToGather", "Hold to gather",
                    "Holding Circle keeps gathering, carving or mining until the spot is used up.", false,
                    g_gathering.hold_to_gather ? 1 : 0, 0, 1, 1, "",
                    [](int v) { g_gathering.hold_to_gather = v != 0; }});
            }
            // The enhancements the in-game menu changes while playing; the launcher keeps what is chosen there.
            const auto percent = [](float speed) { return static_cast<int>(std::lround(speed * 100.0f)); };
            if (kTrueWeaponValuesMapped && !kFucomplete) {
                frontend.add_game_option({"trueWeaponValues", "Show true weapon values",
                                          "Displays attack and element without the game's display multipliers.", false,
                                          g_true_weapon_values ? 1 : 0, 0, 1, 1, "",
                                          [](int v) { g_true_weapon_values = v != 0; }});
            }
            if (mhf::mhfu::SharpnessGaugeReader::mapped()) {
                frontend.add_game_option({"sharpnessGauge", "Sharpness gauge",
                                          "Shows how much of the sharpness colour is left, on the blade, in steps of 5%.", false,
                                          g_sharpness_gauge ? 1 : 0, 0, 1, 1, "", [](int v) { g_sharpness_gauge = v != 0; }});
            }
            if (extended_halls) { // for this session only: the launcher keeps its own setting
                frontend.add_game_option({"extendedHalls", "Extended halls",
                                          "Gathering Halls for more than 4 hunters. Off: the normal halls. From the next hall you enter.",
                                          false, 1, 0, 1, 1, "",
                                          [&runtime, hub_room](int v) { runtime.set_adhoc_room(v ? hub_room : std::string()); }});
            }
            frontend.add_game_option({"fastSupplyBox", "Fast supply box",
                                      "Shortens the delay between items taken from the supply box.",
                                      false, g_fast_supply_box ? 1 : 0, 0, 1, 1, "",
                                      [](int v) { g_fast_supply_box = v != 0; }});
            {
                frontend.add_game_option({"analogCamera", "Analog camera",
                                          "The right stick turns and tilts the camera in proportion to how far it is pushed.",
                                          false, g_analog_camera ? 1 : 0, 0, 1, 1, "",
                                          [](int v) { g_analog_camera = v != 0; }});
                frontend.add_game_option({"analogCameraTurnSpeed", "Camera turn speed", "100% matches the D-pad.", true,
                                          percent(g_turn_speed), 50, 200, 10, "analogCamera",
                                          [](int v) { g_turn_speed = static_cast<float>(v) / 100.0f; }});
                frontend.add_game_option({"analogCameraTiltSpeed", "Camera tilt speed",
                                          "Tilt speed at full stick deflection.",
                                          true, percent(g_tilt_speed), 50, 200, 10, "analogCamera",
                                          [](int v) { g_tilt_speed = static_cast<float>(v) / 100.0f; }});
#if defined(__ANDROID__) // a finger's drag arrives as the mouse's motion (platforms/android/touch_pad.cpp)
                constexpr const char *kDragCamera = "Touch camera", *kDragSpeed = "Touch sensitivity";
                constexpr const char *kDragCameraDetail = "Dragging on the right side controls the camera and bow and bowgun aiming.";
                constexpr const char *kDragSpeedDetail = "Camera sensitivity to dragging.";
#else
                constexpr const char *kDragCamera = "Mouse camera", *kDragSpeed = "Mouse sensitivity";
                constexpr const char *kDragCameraDetail = "The mouse controls the camera and bow and bowgun aiming. Press Esc to release the mouse.";
                constexpr const char *kDragSpeedDetail = "Camera sensitivity to mouse movement.";
#endif
                frontend.add_game_option({"mouseCamera", kDragCamera, kDragCameraDetail, false,
                                          g_mouse_camera ? 1 : 0, 0, 1, 1, "analogCamera",
                                          [](int v) { g_mouse_camera = v != 0; }});
                frontend.add_game_option({"mouseCameraSpeed", kDragSpeed, kDragSpeedDetail,
                                          true, percent(g_mouse_speed), 25, 300, 25, "mouseCamera",
                                          [](int v) { g_mouse_speed = static_cast<float>(v) / 100.0f; }});
                // The mouse is held in the window while it moves the camera: both switches on.
                frontend.set_mouse_look([] { return g_analog_camera.load() && g_mouse_camera.load(); });
            }
            // Widescreen: the shape the frontend works out from the window reaches the game's camera at every poll.
            extra = [rt = &runtime, fe = &frontend, previous = std::move(extra)]() {
                keep_camera_aspect(*rt, fe->game_aspect());
                if (previous) previous();
            };
            frontend.attach(runtime, extra);
        } else if (window) {
            // A player asked for a window: never keep running invisibly.
            std::fprintf(stderr, "error: the game window could not be opened (see the messages above)\n");
            return 3;
        } else if (extra) {
            runtime.kernel_host_poll(extra);
        }
#else
        (void)texture_filter;
        (void)smaa;
        (void)keyboard; // only the windowed frontend maps the keyboard and the controller
        (void)controller;
        (void)controls_file;
        (void)friends_file;
        (void)friend_actions_file;
        (void)horn_songs;
        (void)horn_songs_place;
        (void)sharpness_gauge;
        if (window) std::fprintf(stderr, "[mhfu] built without the SDL frontend; running headless\n");
        if (extra) runtime.kernel_host_poll(extra);
#endif
        return runtime.run(*programs[0], "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN");
    } catch (const std::exception &e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
