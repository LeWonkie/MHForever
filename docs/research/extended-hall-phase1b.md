# Extended Gathering Hall — Phase 1B research update

**Status:** static feasibility research; no implementation or in-game validation of the proposed features.  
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

## Next technical milestones

1. Trace animation cursors, blending/transition state and resource allocation statically; establish an independent staging lifetime or a proven safe equivalent.
2. Define a native, region-resolved and opt-in hall-only equipment path. Design transactional failure handling, deferred/coalesced refresh and stale/disconnected peer checks before any implementation.
3. Add game-free tests for resource exhaustion, duplicate announcements, rapid successive equipment changes, peer departure/rejoin, invalid sets, unchanged appearance and cleanup. Treat those tests as logic validation, not game validation.
4. Investigate kitchen menu, native meal restrictions, costs, effects, field writes and reset lifecycle. No meal application implementation is claimed.
5. Investigate a separate social-presence architecture for an extended hall without changing the four-player hunting path.
6. Test 250 concurrent infrastructure connections separately. The prior review reported a 4,000 relay-session ceiling; at 16 sessions per player, 250 players would consume it fully. Measure real session usage, CPU, memory, bandwidth, latency and reconnect behavior; do not infer capacity from configuration alone.

## Verification status and limitations

The latest recorded local analysis reports 298 overlays examined, 57 direct references in the remote-reload investigation, and 40/40 passing synthetic tests. These figures are historical results from the local research record; this publication did not rerun them and does not include the underlying toolkit or raw traces. A previous isolated debugger session did not validate the proposed equipment feature; the latest research was static only.

No claim is made that hall equipment changes, remote animation continuity, kitchen meals, expanded hall capacity or 250 concurrent connections work in-game. No production code, regional maps, game-derived code, proprietary game assets, saves, memory dumps or private local paths are included in this note. Future code should follow upstream contribution rules, resolve symbols via the active region map, and keep game-free CI independent of game data.

**Publication note:** This is a sanitized reconstruction of the research summary, not a byte-for-byte copy of the original local reports, tools, test logs or architecture image. The diagram above is an editable Mermaid replacement.
