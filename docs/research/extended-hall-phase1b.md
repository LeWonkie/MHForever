# Extended Gathering Hall — Phase 1B research update

**Status:** static research and offline prototypes. No gameplay hook enabled or in-game validation.
**Scope:** FUComplete v1.4.0 (ULJM05500-FUC). Other regional builds require independent verification.

This is an unofficial research note for [MHForever](https://github.com/Mango77x/MHForever), reconstructed from the Phase 1B investigation record. It is not an upstream proposal or a production patch.

## Objectives

- Enable native equipment selection and saved equipment sets from the Gathering Hall item box.
- Investigate native Felyne Kitchen meal application from the hall table.
- Investigate a social hall capacity beyond four players.
- Evaluate 250 simultaneous server connections independently of per-hall capacity.
- Preserve the original single-player areas and four-player hunting quests.

## Architecture and evidence

```mermaid
flowchart TD
    A["Gathering Hall item box"] --> B["Native equipment menu"]
    B --> C["Native selection / eligibility / saved sets"]
    C --> D["Active equipment and appearance state"]
    D --> E["Native local model reload"]
    D -.-> F["Publish updated appearance after successful application"]
    F --> G["Native network announcement / remote cache"]
    G -.-> H["Refresh an existing remote hunter safely"]
    H --> I["Existing remote entity"]
    J["Gathering Hall table"] -.-> K["Native meal validation and effects — research"]
    L["Extended social hall"] -.-> M["Separate avatar and presence capacity — research"]
    N["Server infrastructure"] -.-> O["250 concurrent connections — load test required"]
    P["Hunting quests: four players unchanged"]
```

Solid links represent mechanisms reported in the static investigation, not verified end-to-end behavior; dotted links indicate integration work or unresolved research.

## Equipment findings

The house and Gathering Hall share a native item-box entry point but select different modes. The reported scene interaction tables associate house stage 66 / interaction type 6 with mode 0 and Gathering Hall stage 85 / interaction type 7 with mode 1. Mode 1 restricts both menu visibility and selection handling. A global mode substitution is not proposed because the mode also affects unrelated context-dependent behavior, including camera initialization.

The investigation reports native paths for individual equipment, stored sets, presence/type and compatibility checks, rebuilding active equipment, copying appearance data, queuing model reloads and refreshing player state. The remaining validation must establish ownership and eligibility semantics, the full statistics/skill lifecycle, failure behavior and overlay lifetime. The native menu should be reused only after those dependencies are resolved.

## Appearance networking

The reported static analysis identifies a native appearance publication path, serialization, PDP transport, reception, cache updates, slot assignment and remote hunter model loading. A native publication example uses a 124-byte appearance payload. The internal appearance record is reported as 140 bytes; these sizes describe different layers and must not be used interchangeably.

| Observed structure | Reported capacity or size |
| --- | ---: |
| Active equipment entries | 6 × 12 bytes |
| Active equipment block | 72 bytes |
| Saved set | 32 bytes |
| Saved sets | 20 |
| Internal appearance record | 140 bytes |
| Internal appearance records | 6 |
| Native network records | 4 |
| Native hall slots | 4 |

The six internal records are not evidence of support for six human players. The network and hall slot limits are separate.

Two integration gaps remain: the equipment application path has not been shown to publish changes in the hall, and a new announcement for an already-present player has not been shown to trigger a safe model refresh. Reusing the native join path could recreate the entity and lose state.

## Existing remote hunter reload

Native model release, resource exchange and rebinding primitives were identified, together with logical movement resolution and an animation initialization primitive accepting an integer frame. Position, orientation and network interpolation are reported to be distinct from model resources.

The existing local reload routine is unsuitable for direct reuse without further work: it resets animation state and may use a resource slot already occupied in the hall. Preserve the remote entity, movement and transform; reconstruct animation state from logical identifiers rather than retaining stale model pointers. Exact fractional phase, transition continuity, weapon-class motion compatibility, resource-slot ownership and safe cleanup remain unverified.

## Research progress — 10 December 2026

### Resource ownership and remote animation continuity

- The native backing store can create six player entities, while the hall's network mapping and its native remapper are limited to indices 0–3. Slot 4 is a candidate staging resource, but native creation can occupy it. Slot 5 is also used by an arcade path. Neither slot is proven vacant in a live hall.
- The native motion descriptor is slot-indexed and its referenced buffer can be released through the data manager and resource manager. Cached pointers become invalid on release. The native model resource exchange uses temporary scratch storage; that allocation does not reserve an avatar slot.
- The animation transition maintains chain cursors, a blend accumulator, increment, countdown and transition flag. Native transition initialization captures a previous per-joint matrix and vector into a second pose bank. Logical joint lookup and parent/child/sibling links were identified.
- A game-free single-writer lease prototype rejects occupied slots, pending work and competing reservations. Generation tokens prevent stale operations, and release requires confirmed cleanup and restore completion. This is a proposed contract, not a native reservation hook.
- Twenty armor assets from the locally owned FUComplete image were compared in ten same-part pairs. All ten exhibited matching parsed topology and joint identifiers; only one had identical full hierarchy data. Bind inputs differed in many joints. The sample therefore rules out assuming that matching identifiers alone imply equivalent local transforms.
- Under a candidate column-vector TRS convention, the offline retarget computes `C = B_new * inverse(B_old)` and applies it to each of the two pose banks. All 104 sampled joints yielded invertible matrices; the maximum bind-relative algebra residual was approximately 7.11e-15. This is numerical validation of the candidate convention, not evidence of native VFPU equivalence, exact visual continuity, or compatibility across weapon classes. Native transform order, separate vector semantics, frame-boundary commit and rollback remain open.

### Felyne Kitchen

The static investigation now identifies native confirmation, price lookup, an insufficient-balance branch and a successful currency debit. Observed price-table entries range from zero to 400. The native skill selection path writes selected kitchen skill identifiers and mirrors them into a second player-state region; later code reads the skill identifiers. The actual gameplay effect and expiration/consumption lifecycle still require tracing.

A separate computed item-selection table contains 18 entries matching the candidate regular/plus meal-pass IDs among 192 records. A lobby inventory path can read the computed item identifier and call box removal, alongside bag-add operations. This demonstrates an inventory handling path, not net meal-pass consumption in exchange for a meal. The currency-funded confirmation is the only payment path established so far.

### Current verification

The latest local game-free suite passes **51/51 synthetic tests**, including slot reservation conflict and stale-token handling, joint matching and bind-relative retarget mathematics. The static research has examined 298 overlays; the latest asset comparison used the owned local image in read-only mode. No game was launched during these follow-up investigations. No gameplay patch, regional address map, assets, raw traces, save data or proprietary code is published here.

## Offline refresh coordinator — 11 December 2026

The standalone `games/mhfu/tools/hall-refresh.mjs` model implements a serialized, hall-only refresh transaction. It coalesces validated appearance revisions, defers unchanged appearances and resource exhaustion, rejects stale session/revision tokens, requires a safe frame boundary and exclusive staging at commit, and quarantines staging if rollback or cleanup cannot be confirmed. Session identities and monotonic revisions are abstract caller inputs, not a change to the native wire protocol. The caller must serialize the pre-commit check, hypothetical atomic commit and completion; no native operation is performed by the model.

Run `node --test games/mhfu/tests/hall-refresh.test.mjs` (seven scenarios). The CI content-guard job runs this suite without game data. The native resource arbiter, safe pose convention, validated equipment eligibility, session identity and revision source, and actual atomic commit remain unresolved. Nothing is linked into the game or enabled by default.

### Native C++ transaction boundary

`games/mhfu/host/hall_reload.{hpp,cpp}` now provides a compiled host-side transaction library and a CTest target (`mhfu_hall_reload`). It explicitly requires verified region, hall context, eligibility, frame boundary, exclusive dispatcher ownership and pose compatibility before acquisition. The backend stages isolated resources, rechecks the request at commit, and either applies atomically or restores and releases; uncertain commit or failed cleanup quarantines the lease. All operations are serialized and the transaction is non-copyable. A native C++ reservation object also rejects unproven occupancy, overlapping reservations and stale generation tokens, and blocks reuse on a failed restoration or cleanup. It is not a native slot allocator. The native backend is intentionally abstract: no guest hook or region address has been added. A concrete backend needs independently verified native ownership and a commit point that cannot yield to competing native jobs; the current region maps do not establish those guarantees. No gameplay behavior changes.

### Native host refresh queue

The C++ `HallRefreshQueue` connects session-scoped appearance announcements to `HallReloadTransaction`: duplicate, unchanged and stale updates are suppressed, the latest validated revision is coalesced, and a fair rotating dispatcher attempts at most one peer per verified boundary. A failed restoration stops future native transactions. Queue inputs must originate from a verified native event source, and the caller must serialize events rather than deliver them reentrantly during dispatch. The end-to-end CTest uses the concrete `HallNativeBackend` adapter, simulated native operations and a real shared generation-token lease. The adapter checks the prepared request and current region/peer/boundary evidence again immediately before replacement; failed preparation is disposed through the same lease. This is host integration, not an installed game hook; the native session/revision source and concrete guest operations remain unverified.
### FUComplete native call bridge

A follow-up static audit resolved the six original indirect sites to two bounded six-entry dispatch tables and three resource-manager methods plus one hierarchy method. Two recursive hierarchy calls and one nested resource-manager call were then resolved using the observed constructed object tables. The expanded walk covers all eight audited primitive entry points with no unresolved indirect sites under these statically identified types. The body/weapon bind paths reach only the identified synchronous DMA-copy and no-op cache HLEs; the load path additionally reaches suspend/resume dispatcher and wakeup-thread HLEs. The latter explicitly permits preemption: resource loading must be a separately scheduled, multi-frame operation rather than part of an atomic replace. The static result is conditional on the native object types and does not establish live ownership or pose compatibility.

The FUComplete region map now explicitly declares seven host-callable primitive entry points (clear body/weapon, exchange, bind body/weapon, load and release); other region maps remain unmapped. `HallGuestCalls` invokes the real mapped guest targets through `Runtime::call`, validates arity and the presence of compiled executable targets, rejects overlay substitutions and isolates the interrupted CPU context. Loading is rejected in the commit phase. The CTest registers synthetic guest functions at the mapped entries to verify calls and arguments without any game data. No game hook is installed: the safe native frame/ownership proof and the asynchronous loading lifecycle are still required before invoking the destructive sequence in a live hall.
### Multi-frame loading

HallAsyncReload now retains one shared staging lease across pending load, ready, commit and asynchronous drain frames. It rechecks native ownership and peer identity, defers commit until pose and frame evidence are complete, drains cancelled requests, and quarantines on ownership loss or uncertain cleanup. Synthetic CTest validates these transitions and competing leases. The region-specific provider still needs to prove native queue ownership and animation continuity; the existing bind-relative algebra is not a runtime pose validation. No hook is activated.

### Native asynchronous load polling (12 December 2026)

The FUC loader dispatches eight steps using the PlayerManager counter. Successful final step 7 returns 1 and resets the counter to zero; absent records and out-of-range counters also have a success-looking return, so a return value alone is insufficient. HallGuestAsyncLoader connects the multi-frame coordinator to the mapped guest load call, requiring a reserved backing slot with an exact staged record and no live entity. It checks manager/record identity and counter progression around the potentially yielding call, and accepts completion only on the verified terminal transition. Synthetic guest-memory tests cover eight polls, absent records, occupied slots and refusal to commit without pose/boundary evidence. The decoder audit and tests do not establish native queue exclusivity, the staging-record writer, drain semantics or real animation continuity. Those remain required before any hook is installed.

### Native occupancy and pose preflight

The asynchronous loader now reads native PlayerManager entity and load counters, the GameSys presence record, all eight ObjManager resource states and the motion descriptor before granting a candidate reservation. Unknown/unmapped addresses, occupied resources and missing independently verified dispatcher exclusivity or empty native work queue fail closed. For a remote entity, the read-only pose snapshot captures both logical motion IDs, exact cursor and duration bits, transition counts/flags, actions and transform. Fractional phases, nonfinite/out-of-range times and transitions defer the integer restoration candidate. Synthetic guest-memory tests cover vacancy, motion descriptor occupancy, competing queue/dispatcher evidence and pose change detection. These checks are necessary, not sufficient: they do not intercept every native consumer or demonstrate that restoring a captured pose produces the same visual pose. No native hook is enabled.

The FUC adapter reads all eight native lobby job headers at reservation, around each loader call and at the commit check. The coordinator asks the provider to acquire and release the native reservation by generation. Direct immediate native operations and preempting jobs still require arbitration. For two compatible non-blending chains, the guest bridge resolves both logical motion IDs against the rebound player before calling the native integer seek. It checks both durations before the first seek and compares both resource pointers and the saved scalar state after the second. A partial seek requires rollback. Offline tests substitute guest functions. Restoring skeletal pose banks, implementing the native reservation provider and validating a live frame boundary remain open.

The bridge now shares a nonblocking reservation between its direct calls and async providers. A contending call returns to its caller without touching guest state, including reentry during a load. An independently verified dispatcher remains mandatory: an uninstrumented direct guest call can still bypass the bridge. The guarded hierarchy restore handles the main player skeleton with matching joint order, parentage, keys and bind inputs. It transfers both matrix/vector banks and scalar chain state for fractional and blended poses after both rebound clips resolve. It preserves destination pointers. Game-free tests exercise a competing release, a cyclic hierarchy, a late bind mismatch and a compatible blended pose. Coverage of immediate guest callers, secondary equipment hierarchies and native next-frame progression remains open. The hook stays disabled.

### Rechecking motion state after guest callbacks (12 December 2026)

The integer seek path now checks the expected intermediate pose, skeleton root, clip bindings, dispatch targets and overlay generation after each guest call. It rechecks the first clip's duration after resolving the second. A mismatch before seeking defers the operation. Once a seek has started, a mismatch stops the sequence with an uncertain result requiring caller rollback.

The blended hierarchy path checks the reservation, peer, queue, frame evidence and bindings after each resolver call. It rejects inconsistent copies of cursor, rate, duration or transition count before writing. Synthetic tests simulate departure, invalidation of the first clip, an action change after one seek, a newly queued job, a replaced skeleton root and inconsistent saved data. They do not establish native exclusivity or next-frame visual continuity. No hook is enabled.

### Secondary hierarchies and one-tick comparison (12 December 2026)

The default path captures the main skeleton. The optional FUC equipment path requires all five body parts and the held item. Synthetic RAM fixtures now use the field positions derived from the FUC v1.4.0 executable.

Capture and restore use a shared address-range check across all selected trees, with separate key namespaces. They reject missing roots, overlaps, cycles, incompatible bind data and tree changes during motion resolution. All selected joints must pass before any bank write. Only the two pose banks are transferred for secondary trees. Destination links stay intact. Independent secondary animation clocks and different bind poses are unsupported.

For a replay check, capture the same remote player at simulation ticks N and N+1 in an uninterrupted run and in a restored run with identical inputs. Supply the same peer generation, player address and layout. The comparator distinguishes incomparable samples, a bad starting pose and divergence on the next tick. It compares captured words exactly, including both banks, and never invokes an extra game tick. Tests use synthetic samples for a blend countdown and equipment motion, including a frozen attachment, skipped tick and changed peer generation. A match does not establish rendered continuity.

### FUC root tables and attachment updates (12 December 2026)

Static cross-check: body binding iterates parts 0 through 5. Part 0 uses Player+0x80. Parts 1 through 5 use Player+0x8D0 with stride 0x140. Held equipment uses Player+0xF80. Both binding paths call the same constructor, which writes indexed joint pointers from model+0x110, a 16-bit root count at +0x120 and a joint count at +0x124. Cleanup reads the first entry. The six secondary table offsets relative to Player are 0x9E0, 0xB20, 0xC60, 0xDA0, 0xEE0 and 0x1090. These locate fields, not permanent joint addresses.

The offline equipment path accepts only one root per model with every declared joint reachable in a contiguous 0x250-stride range starting at that root. It rejects missing parts, multiple roots, gaps and overlaps, including overlaps beyond the last pose word. This conservative subset may exclude valid native models.

The held-item update accesses the first bank at joint indices 2 and 3. A four-joint fixture exercises writes at root+0x620 and +0x870, restoration and a replay missing one update. No live hook or guest tick is invoked. Paired native traces, confirmation of update ordering and independent resource ownership remain open.

## Next technical milestones

1. Resolve remaining native resource ownership and dispatcher arbitration, establish an independent staging lifetime, verify the native pose coordinate convention and safe frame-boundary commit/rollback.
2. Define a native, region-resolved and opt-in hall-only equipment path. Design transactional failure handling, deferred/coalesced refresh and stale/disconnected peer checks before any implementation.
3. Add game-free tests for resource exhaustion, duplicate announcements, rapid successive equipment changes, peer departure/rejoin, invalid sets, unchanged appearance and cleanup. Treat those tests as logic validation, not game validation.
4. Complete kitchen menu and restriction tracing, prove net meal-pass consumption or its absence, map stat/skill effects and reset lifecycle. No meal application implementation is claimed.
5. Investigate a separate social-presence architecture for an extended hall without changing the four-player hunting path.
6. Test 250 concurrent infrastructure connections separately. The prior review reported a 4,000 relay-session ceiling; at 16 sessions per player, 250 players would consume it fully. Measure real session usage, CPU, memory, bandwidth, latency and reconnect behavior; do not infer capacity from configuration alone.

## Verification status and limitations

The latest recorded local analysis reports 298 overlays examined and 51/51 passing synthetic tests. These figures are results from the local research record; this publication does not include the underlying toolkit or raw traces. A previous isolated debugger session did not validate the proposed equipment feature; the latest research was static only.

No claim is made that hall equipment changes, remote animation continuity, kitchen meals, expanded hall capacity or 250 concurrent connections work in-game. No production code, regional maps, game-derived code, proprietary game assets, saves, memory dumps or private local paths are included in this note. Future code should follow upstream contribution rules, resolve symbols via the active region map, and keep game-free CI independent of game data.

**Publication note:** This is a sanitized reconstruction of the research summary, not a byte-for-byte copy of the original local reports, tools, test logs or architecture image. The diagram above is an editable Mermaid replacement.
