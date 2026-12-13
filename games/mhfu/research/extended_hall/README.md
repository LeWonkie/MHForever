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
and build targets mhfu_hall_lab and mhfu_hall_probe. These are standalone developer executables.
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

Next capture one through four members, then a departure, quest and return. Match the trace
to control events. Ownership of player indices 4 and 5, animation resources, collisions,
quest packing and the actual draw path still need verification. See the EU replay below.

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

## EU 1.01 evidence and replay

From this directory, supply local files from the same EU release:

    node replay.mjs path/to/executable.elf path/to/lobby_task.ovl

Alternatively set both MHF_HALL_EU_ELF and MHF_HALL_EU_LOBBY to absolute local
file paths during CMake configuration. The optional fourth test is mhfu_hall_eu_replay.
The ELF and overlay hashes are checked before interpreting any instructions.
Do not commit the files or build cache. No game code is included here.

The first instruction is at 0x09A5F240. The 64-byte MWo3 header starts at
0x09A5F200. Earlier audit.mjs output placed overlay sites 0x40 too low.
Regenerate reports. Absolute JAL targets and resident addresses were unaffected.
The observer now queries the code range and also emits three masks: loading for nonzero
manager stage words, mismatch for a Player index differing from its slot and unreadable
when the index byte lies out of bounds. These are transient observations, not proof
of a free slot, a network peer, or a stable render boundary.

| EU address | Evidence | Interpretation |
|---|---|---|
| 0x088DAFC8 | Static, high | Clears two six-word arrays at manager +0x0C and +0x24 |
| 0x088DCEBC | Replayed | Read slot 0..5, null outside range. 112 resident direct call sites, 99 lobby and 59 game sites with a candidate manager argument in the delay slot |
| 0x088DB5D8 | Replayed | First free index across six pointers, -1 if full |
| 0x088DB488 | Static, high | Stores at manager +0x0C + 4*index and writes index byte at Player +0x1E4. No local bounds check |
| 0x088DBBBC, 0x088DBF3C | Static, medium | Resource preparation stages. First uses manager +0x24 + 4*index and GameSys +0x30 + 140*index |
| 0x088DB608 | Static, high | Creation path. Index -1 invokes free search. One branch requests 0x1120 bytes aligned to 16 at 0x088DB688, calls lobby code at 0x09AA9218 and registers via 0x088DB488 |
| 0x088DBA0C, 0x088DBB5C | Static, high | Remove one entry or iterate six for cleanup. Never invoke on an unverified index |
| 0x088994AC | Static plus insertion replay | Reconcile identities. The insertion block 0x0889976C..0x0889980C (exclusive end) stops at four descriptors of eight bytes each. A local occupied entry is assumed in the replay |
| lobby 0x09A6DFFC, 0x09A6E1A8 | Static plus loop-tail replay | Pass descriptor list and process remote indices 1..3. New assignment tests a bit. Existing entities have a timeout at Player +0x10F4 |
| lobby 0x09A7C9B8, 0x09A7C95C | Static, high | Enqueue type 1, dispatch to 0x09A7D598. Eight 132-byte jobs are a work queue, not eight seats |
| lobby 0x09A7D598 | Static, high | Reads slot at job +4. Can remove an existing entity. Sets the GameSys presence byte at 0x09A7D63C and calls the resource stages then creation |
| lobby 0x09A7D858 | Static, high | Release and remove. Checks pending type-1 work before clearing presence at 0x09A7D8E8 |

The initial checks run the indicated leaf bodies, insertion block and loop tail on
synthetic data. It checks all 64 pointer masks, 640 lookups, eight descriptor
occupancies and nine direct call edges. No native allocation or networking occurs.
The counterfactual run varies two SLTI bounds in the interpreter only. When both
are five, the insertion sets bit 4 and the loop would advance to index 4. This
does not exercise the rest of reconciliation, actual packet receipt or spawning.

**Do not extend the descriptor list in place.** The list starts at s3+0x50 in the
caller. Index 4 spans +0x70..+0x77. Its sixth identity byte aliases +0x75, read
at 0x09A6E27C before a conditional branch. The test verifies this overlap. The
meaning of that field is unresolved. Use separate host storage for extra identities
and retain the four native descriptors until every consumer is understood.

### Detached fifth descriptor to GameSys staging

The same optional EU test now continues offline through the following blocks.
All offsets are relative to synthetic objects. The interpreter changes no input
files. The live game retains its original limits.

| EU PC | Evidence | Behaviour |
|---|---|---|
| 0x088994C8..0x08899854 (exclusive end) | Replayed, modes 2 and 0 | Peer count at object +3811, records at +1404 with stride 200. Six identity bytes, two extra descriptor bytes, state at record +191. Only state 2 records tested. |
| 0x08899610, 0x08899758, 0x08899800, 0x08899844 | Replayed | Independent bounds for pruning, duplicate detection, insertion and clearing. All four comparisons use five only for the detached experiment. |
| lobby 0x09A6E010..0x09A6E130 | Selected blocks replayed | Nonempty new descriptor and bit 4 route to a six-byte lookup. Matching record +32 supplies the job input. No missing-record dispatch tested. |
| lobby 0x09A7C9B8..0x09A7CB30 | Replayed | First vacant 132-byte job gets type 1, index 4 and payload offsets 0..24 and 28..120 at job +8 and +36. All eight jobs busy leaves the buffer unchanged. |
| lobby 0x09A7D614..0x09A7D78C | Selected blocks replayed | Stage zero writes 1 at GameSys +0x30 + 140*i and copies those payload ranges to +0x40 + 140*i and +0x5C + 140*i. For i=4 these are +0x260, +0x270 and +0x28C. |
| lobby 0x09A6C978..0x09A6C9AC | Static, high | Conditional reset stores zero at offsets 188, 328, 468, 608 and 748. The test checks the five store operands. |

Twelve reconciliation cases cover admission, reorder, loss, repeated polling,
replacement and reset at both capacities. With four entries the waiting peer
takes a vacancy. With five it keeps index 4 even when an earlier slot opens.
The eight-byte clear is modelled. Global pointer loads and call boundaries are
bridged with synthetic arguments. Queue tests use all nine occupied-prefix lengths.
The dispatch copy skips removal and stops before advancing the job state.
This does not establish peer cache capacity, resource ownership or renderability.

The opt-in observer logs a presence mask for the six nonzero GameSys flag bytes
independently of occupied and loading. Compare those masks during a controlled
join, equipment change, departure and quest transition. A flag can precede
allocation. Check indices 4 and 5 for other uses before attempting any spawn.
Only the lobby meaning was investigated. Quest samples are raw observations.

## Graphics isolation for additional hunters

Based on [Skadi92's EU findings](https://github.com/LeWonkie/mhfu-remake-tools/blob/9b30cc9588cbd5cf8c8b26024d5f56d3c943c06b/work/extended-gathering-hall/HALL_BOX_FINDINGS.md)
and the accompanying function map. The reported equipment patch stages in
model group 4. Group 5 has no confirmed ownership. Keep both out of the host
pool. The detached index used by admission replay is never a native graphics ID.

| EU site | Confidence | Observation |
|---|---|---|
| Lobby 0x09A6C7B4..0x09A6C7C4 | Replayed arguments | Calls 0x08866AAC with resource size 0xA6000 and VRAM size 0x6A000. Allocation itself is skipped. |
| 0x08866AAC | Static high | ObjManager +0x80234 stores VRAM size and +0x8023C stores the base. |
| 0x08866B8C | Replayed | For index i and part p returns base + i * 0x1A800 + offset[p]. Seven offsets read from the local ELF at 0x089A6060. The return delay slot adds the part offset. |
| 0x08867F08, 0x08868000, 0x08868304 | Static high | Binding loop uses six parts, another caller passes part 6. Eight table entries per group do not establish an eighth VRAM part. |
| 0x08866864, 0x088673CC, 0x08867F34 | Static high for offsets, medium for semantics | 48 entries. Reference words at ObjManager +0x80258, state bytes at +0x803D8. State 3 takes a success path. |

The EU replay checks 42 start addresses. All 28 starts in groups 0 through 3
are inside the reservation. The other 14 start at or beyond its end. No writes
are attempted. These checks do not establish actual part lengths.

With the existing two EU trace gates enabled, filter stderr on [eu-models]
alongside [eu-slots]. The lobby overlay can also cover the village. Each g0
through g5 prints four hexadecimal part masks in order, separated by slashes.
They represent nonzero reference words, states 1 or 2, state 3 and other
nonzero states. Bit 0 denotes the first entry within that group. The reserved
field is the size in hex bytes. An unavailable object is reported explicitly.
Keep an idle baseline and compare joins, equipment changes and departures.
A reference can outlive a hunter. Zero masks do not establish safe ownership.

ModelPool is an offline CPU allocation experiment. Call sync before every pass
with a confirmed hall and four validated native members. Stage seven bounded
local spans by room, full member identity and equipment revision. Movement
retains a block. Revision changes discard it until a new complete set arrives.
Loss of hall confirmation releases all blocks. The tests use synthetic bytes,
check every part boundary and visit projected rigs at 4/5/8/16/20 members.
At 20 members the 16 extra payloads use 1,736,704 bytes excluding metadata
and temporary replacement storage. No guest slot, save or VRAM is modified.

No model loader, PSP display list execution, MHFX codec or live renderer is
connected to the pool. Do not feed peer-supplied graphics commands to it.
Real integration needs local asset resolution, relocatable draw data, a
verified hall predicate and camera, and expiry of stale pose samples.


### Trace from model acquisition to GE submission

```sh
node games/mhfu/research/extended_hall/replay.mjs --graphics /private/mhfu/executable.elf
```

This mode needs only the hash-checked EU ELF. It reports direct calls, jumps out of the
scanned windows, indirect call sites with their source register, and the two native
admission comparisons. The window ends are exclusive. Review the delay slot and actual
execution before attributing a call to a hunter. In particular, the load-file window at
`0x088673CC` assumes the local +8 mapping from the JP neighborhood. The scan does not
resolve indirect targets, infer a call stack, or export instruction encodings.

| Observation | Evidence and next check |
|---|---|
| `0x08866E10` | Skadi92's static EU map associates this with `acquirePlayerModel`. Capture the selected group and part, file identity, request outcome and completion. Match the destination to the ObjManager state transition. |
| `0x088673CC` | Candidate file-loader location. The existing lab maps the reference words and the state bytes in this path. Record which allocation owns the loaded range, its extent, whether any secondary allocations occur, and when it stops being readable. |
| `0x08867EC8` | Skadi92's static map associates this with `bindPlayerModels(Player*, group)`, and the existing replay checks the six-part loop operand. A bind is evidence of association. Follow its resulting per-part pointers to find what the Player uses. Weapon bind is separate at `0x08868234`. |
| `0x08867F34` | Static model-binding candidate, with a state-3 success path in the existing analysis. Capture the caller, the pointer fields written, and compare them before and after the clear path at `0x08868498`. The specific mesh fields and their owners are still open. |
| GE `Ge::draw_primitive` | Host source confirms that the primitive reads vertex type, vertex address and optional index address from GE state. It decodes indexed or sequential guest vertices and applies skinning when present, then world, view and projection transforms. The draw metadata includes the active level-zero texture address. The renderer takes texture format and other texture state from the GE. |
| Ownership across GE execution | The guest emits lists and the GE may run or resume them later. A bind, queue entry, or backend `draw_started` call alone does not establish a visible draw or a retained resource. Correlate with execution of a primitive, then triangle emission and the framebuffer presented. Check frees, replacements, and GE consumption before borrowing any backing storage. |

The JP `ULJM05500` decompilation adds a static cross-check. Its `loadFile`
separates allocation, asynchronous I/O, and completion. A completed entry remembers
the file ID. Player creation binds model and weapon separately and reads motion from a
DataManager slot. Deletion clears both binds before removing the object. These source
details guide tracing in EU. Skadi92's map did not identify an EU match for the loader.
[JP ObjManager](https://github.com/tclamb/mhp2g-decomp/blob/05bb6de/src/eboot/obj_manager.cpp#L275),
[JP PlayerManager](https://github.com/tclamb/mhp2g-decomp/blob/05bb6de/src/eboot/player_manager.cpp#L217).

For a native baseline, follow these additional EU candidates from the matched sizes
in [Skadi92's map](https://github.com/Skadi92/mhfu-remake-tools/blob/80155965af166569cc6b502395ad7b12c747744f/work/extended-gathering-hall/eu_function_map.tsv):
`PlayerManager::draw` `0x088DB0A0`,
`registerObjDraw` `0x08866708`,
`DrawManager::addObj` `0x0884C9B8`,
`DrawManager::draw` `0x0884BB58`,
`ObjBase::draw` `0x088646B4`,
and `pmo::drawWeight` / `drawWeightMesh` at `0x088646F0` / `0x0886477C`.
In the JP reference, player objects are queued for a later virtual draw and the
weighted draw receives the model hierarchy, TMH texture state and object transform.
The draw group used there is a renderer queue, independent of the model storage groups.
The JP `world_model` folds the camera transform into world, giving a concrete case
where copying another hunter's GE world matrix would also copy its object transform.
[JP draw manager](https://github.com/tclamb/mhp2g-decomp/blob/05bb6de/src/eboot/draw_manager.cpp#L352),
[JP object draw](https://github.com/tclamb/mhp2g-decomp/blob/05bb6de/src/eboot/obj_base.cpp#L69).

The JP model source also shows why the ownership trace matters. Its nonweighted PMO
path calls per-strip GE sublists via pointers into separate mesh data. TMH bind writes
texture and palette addresses into reusable GE fragments. A byte copy of one loaded
block would only be reusable after all referenced ranges and their relocation or
retention rules are accounted for. The weighted EU mesh path still needs its own
capture. Locally reusing texture or geometry storage remains a hypothesis until that
capture identifies allocation lifetimes and per-player mutable state.
[JP model and texture bind](https://github.com/tclamb/mhp2g-decomp/blob/05bb6de/src/eboot/model_base.cpp#L175).

For a native trace, use an isolated copy of the EU save for each instance, distinct
`--adhoc-mac` values and `--adhoc-server 127.0.0.1` with a loopback Ad Hoc server.
Join sequentially. Run the existing slot/model observer and capture only debugger
metadata outside the checkout. For each of the four native hunters, bracket a join,
movement, an equipment swap if the corresponding build supports it, a disconnect and
a hall exit. Use the same guest frame or list identifier across the following steps:

1. Record acquisition and successful load, then the native Player index and six-part
   binding. Capture pointer ranges and roles locally. Use `registerObjDraw` at
   `0x08866708` as a candidate to examine if the link from Player to GE is unclear.
   Its name comes from the static map.
2. At the matching primitive, classify texture, vertex and index addresses by allocation,
   and record vertex/index format, matrices, viewport and draw target. The level-zero
   texture address alone is insufficient to reuse a draw. Check any palette, mip levels,
   texture stride, bone matrices, and whether view is already baked into world.
   Follow releases across disconnect, reload and exit. Reused addresses require fresh
   provenance. A read-only native baseline is needed before choosing reusable data.
3. For an original marker, use a calibrated hall-to-eye reference across independent
   movement and camera changes, and use the same depth-tested world pass as the hall.
   The existing SVG rig validates synthetic placement only. A host marker can use
   original untextured triangles and skip guest model allocation altogether. A live
   submission still needs a verified hall-only predicate and an admitted extra host
   identity/pose stream. Leave the feature disabled until that path exists. Remain
   outside all native graphics groups, including the staging group 4 and unclassified
   group 5. Treat exit and disconnect as invalidating the marker immediately.

If the fifth client never reaches a renderable hall, record these events separately:

| Gate | Expected evidence |
|---|---|
| Room admission `0x088AE324` | Skadi92 observed a successful Ad Hoc group join followed by the game's `0x8052` room-full error once the joining client reported four other peers. Record the result for each client before looking for creation. |
| Peer record `0x0889C9A4` | Separately compare the count with four and trace the insertion result. Four entries of `0xC8` at `+0x57C` end exactly where the next table starts at `+0x89C`. Keep the native table and lobby descriptors at their original sizes. |
| Character creation | The branch's detached replay reaches the type-1 queue and the initial GameSys copy with synthetic records. Record dispatch at `0x09A7D598`, assignment of a Player at `0x088DB488`, and the first matching GE primitive as distinct events. |

The [Skadi92 PR](https://github.com/LeWonkie/mhfu-remake-tools/pull/2) contains the
MHFX equipment-message description and reports native tests with two hunters. Its
changed-file list contains the findings document. The public branches inspected on
Skadi92's MHForever fork did not expose the tested implementation. A source location
and a compatibility check are prerequisites for sharing or extending MHFX.
