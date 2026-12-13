# Extended hall lab — Freedom Unite EU (ULES01213 v1.01)

Offline experiment based on Mango77x/MHForever d07ed857. No guest hooks, save access, experiment networking or live fifth hunter.
A separately compiled, read-only host observer is available below. The original four-player quest path stays untouched.
The separate research/extended-hall-phase1b work on FUC equipment is not part of this branch.

## Build and run

From the repository root, with C++20 and CMake (Node 18+ for the diagnostic tests):

    cmake -S games/mhfu/research/extended_hall -B build/hall-lab
    cmake --build build/hall-lab --config Release
    ctest --test-dir build/hall-lab -C Release --output-on-failure

Alternatively, configure the parent build with -DMHF_MHFU_HALL_LAB=ON (default OFF)
and build targets mhfu_hall_lab and mhfu_hall_probe. This enables only a developer executable.
The standalone path compiles the repository's actual adhocctl.cpp with a scripted link.
The simulation repeats the full event stream from each observer's viewpoint, serially, at
4/5/8/16/20 members. It supplies explicit admissions separately from simulated link events.
It does not measure throughput, timing or cross-client agreement in a running session.

## Evidence map

High = repository symbol, manifest, or source behaviour. Medium = interpretation of an existing
reader, unconfirmed here in a live EU hall. Candidate = static heuristic only.

| Location | Confidence | Meaning and limit |
|---|---|---|
| regions/ULES01213/symbols.toml, 0x089CC438 | High | Address of GameSys pointer, not the object |
| 0x09A4F0C4 | High | Address of PlayerManager pointer |
| GameSys + 0x28 | Medium | Local slot byte in host/horn_songs.cpp |
| PlayerManager + 0x0C through +0x20, stride 4 | Medium | Six Player pointers read by that code. Ownership and use of indices 4 and 5 unknown. Never reserve or write them. |
| regions/ULES01213/overlays.toml, file 70 | High | lobby_task, 0x09A5F200, text 0xA2880 bytes. Also contains village functions. |
| Same manifest, file 71 | High | game_task, same base, text 0x157ED4 bytes. Always identify overlay before interpreting a PC. |
| 0x08890144, mh_overlay_request | High | Asynchronous request by file ID and group, not proof of completed activation |
| audit.mjs output | Candidate | Nearby global references, conditional back edges and direct calls. No inferred function boundaries or confirmed player counts. |
| platforms/psp/runtime/src/adhocctl.cpp | High | Adhocctl::connect/disconnect initiate group changes. poll inserts or updates by MAC, removes by link ID, clears on error. LeaderMac completes joining. kMaxHandlers=4 limits callbacks, not peers. |
| adhoc_link_aemu.cpp | High | AemuLink::request_connect/request_disconnect enqueue control commands for adhocctl_connect/disconnect |
| adhoc_sockets.cpp | High | Sockets::pdp_send/pdp_recv use relay datagrams. These are transport functions, not decoded game messages. |

See docs/08-multiplayer.md for the default TCP control/relay ports 27312/27313,
PDP 10 KiB and PTP 50 KiB block limits, and EU/NA group naming. A larger control peer
list does not prove that the relay, native lobby or spawning logic accepts a fifth player.
No server changes or compatibility claims. Do not send experiment messages to stock groups,
PPSSPP or real PSPs. The negotiated flag is a test input, not a discovery protocol.

## Host model

A dynamically sized vector stores up to 20 logical avatars, including self. Each admission
requires an ordered, never-reused incarnation from a trusted coordinator. Reconcile after each
control event batch. A real integration must preserve leave/rejoin edges even if both occur
between polls with identical IDs. Transport identity comes from outside the payload.
No authentication, clock, timeouts, retransmission, real coordinator or migration yet.
A silent peer can retain a stale pose. Restart the epoch before counters wrap.

The lab record is exactly 40 bytes: HEU and version byte 1, followed by nine little-endian
u32s: room epoch, incarnation, sequence, three biased millimetre coordinates, yaw in 0.01
degrees, animation token, equipment revision. These are synthetic units and identifiers.
Absolute updates tolerate loss. The receiver rejects late/duplicate samples, malformed
lengths, wrong bindings and out-of-domain coordinates. No model data is transferred.
No collisions, physics, skeletal updates or equipment reloads run. A future visual-only
avatar must have independent lifetime and no participation in native collision or AI lists.

can_depart validates one to four distinct, present, sampled members in caller order, including
a possible fifth arrival. Revalidate at departure. It does not elect a leader, reserve slots,
move clients, remap guest IDs or start a quest. Those operations require an agreed roster,
a transition barrier and recovery when a member disconnects.

## Read-only investigation

From this directory use locally extracted overlays from the EU copy:

    node audit.mjs path/to/lobby_task.ovl path/to/game_task.ovl

SHA-256 gates the entire file. Skip the 64-byte header and scan only text. Check LUI
with nearby LW/ADDIU (signed low), SLTI/SLTIU bounds 4 or 6 with BEQ/BNE back edges,
and JAL destinations in those loops. Review delay slots, register clobbering, indirect
calls, unrolled loops, masks and end-pointer comparisons manually. A bound may refer
to UI, equipment or unrelated objects. This is not a complete disassembler.

For ordered, paused debugger snapshots of exactly [0x08800000, 0x0A000000):

    node slots.mjs ULES01213 before.bin joined.bin left.bin

The disc argument is an operator assertion. Verify the running build independently.
Keep dumps private and outside the repository. Output is limited to indices, alias flags
and pointer transitions. Pointer reuse cannot establish identity. Treat manager changes
as a new baseline. A nonzero pointer does not prove a rendered hunter.

Next capture 1→2→3→4→3 in one hall, then quest departure and return. Correlate changes
with control events, watch writes to the corresponding manager fields and identify the
EU allocation, initialization, update, render and destruction callers by overlay and PC.
Compare network lengths and slot masks before and after the fourth join. Determine who
owns slots 4/5, resource pools, queue bounds and collision registrations before attempting
a fifth render. No EU native spawn, disconnect cleanup, pose decoder, quest packing or
allocation size has been confirmed here. FUC addresses must not be transplanted.

## EU slot observer

In an existing EU game build, configure -DMHF_MHFU_SLOT_TRACE=ON and rebuild mhfu.
Only for that process set MHF_TRACE_EU_SLOTS=1 and launch with the regular EU ISO and
executable. Both gates default off. The host checks the ISO product code and generated
symbols and excludes the FUC build. Use a matching executable and region map. The trace
does not authenticate the ELF. Do not mix regions.

Filter stderr on [eu-slots]. The poll runs on the emulation thread at most once per
16 ms of guest time. No guest writes, memory files, names or addresses are emitted.
The overlay label alone cannot distinguish the village from a multiplayer hall.
Note the guest timestamps of each controlled join/leave and quest transition separately.
A baseline records initial occupancy after a gap, area change or pointer-table change.
Each hex mask uses bit 0 for slot 0 through bit 5 for slot 5. For example, 0f to 07
with cleared=08 means slot 3 emptied. A change to 1f does not imply five hunters.
Aliases mark both ends. Reused pointer values and changes between polls can be missed.
Recording a new sample may alter timing. Do not enable the observer for normal play.

The overlay auditor additionally recognises adjacent LUI/LW manager loads, then follows
up to 20 instructions for direct LW/SW fields or SLL by two plus ADDU and offset 12.
It stops at unknown operations and branches and forgets overwritten registers. A zero
store is a candidate clear. indexAtShift names the source register at the shift, not
a recovered player ID. Inspect delay slots, dispatch and actual caller ownership separately.

## Fifth-member display test

Run mhfu_hall_probe --svg with stdout redirected to a local SVG (diagnostics use stderr).
This is an isolated projection test. Four synthetic reference members and one extra
member use the same host pose stream. A changed sequence moves the fifth rig and updates
its yaw and test stance. No game models or textures are copied. The fifth rig is
non-colliding by construction. The test uses a synthetic DrawInfo and metre coordinates.
Real integration needs a verified hall-only predicate, native membership mapping,
coordinate scale and calibrated camera reference because MHFU can bake the camera
into each world matrix. Never reuse an arbitrary model draw for this transform.
The rig is not submitted to the PSP renderer. Depth occlusion, animation playback,
equipment geometry, real packet delivery and a timeout for silent members remain open.

## Locating the resident player accessor

    node resident.mjs executable.elf lobby_task.ovl game_task.ovl

Supply the locally prepared EU executable. The two EU overlays are optional. The
SHA-1 allowlist comes from region metadata. The scanner follows direct JAL targets
in executable ELF sections and also tests targets with a candidate PlayerManager
argument in a call delay slot. It seeks a six-element bound, scale by four, addition
of the manager, a load at +12 and a return in the first 24 instructions. This is
structural evidence only. Check actual branch destinations, register lifetimes,
delay slots and aliases. The reference count excludes indirect calls and tail jumps.

For comparison only, running resident.mjs with the known FUC v1.4.0 ELF alone
identified one candidate, 0x088DF804 (112 resident direct call sites). Manual static
review confirmed a signed index check, null outside 0..5 and a pointer load from
manager + 12 + 4*index. FUC 0x088DD910 clears six entries and a second adjacent
six-word range at +0x24. FUC 0x088DDC80 and 0x088DE4A4 iterate six entries.
These addresses apply only to that ELF. No ownership of indices 4 and 5 follows
from the accessor. The tool rejects mixing FUC ELF with EU overlay inputs.
