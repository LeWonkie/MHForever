# Social hall prototype

The C++ laboratory in games/mhfu/research/extended_hall reuses the local EU experiment. Tests run without assets or game code. Every observer reconciles a synthetic Adhocctl roster. The host tracks room, MAC, link, join generation, sequence, position, yaw, animation ID and appearance revision. Actor expiry clears the pose while preserving the replay watermark. A newer valid sample is needed before departure.

| Structure | Evidence | Constraint |
|---|---|---|
| FUC NetPlayerData | Six backing records of 140 bytes | Internal storage is not a human player count. |
| Peer cache | Four 200-byte records, 164-byte payload at +32 in prior FUC analysis | Neither cache updates nor same-peer updates guarantee model refresh. |
| Hall descriptors | Four native human slots | No fifth native slot or enlargement of native loops. |
| Manager and graphics | Six groups of eight resources | Neither slot 4 nor slot 5 is proven free. |
| Host ModelPool | Seven local parts per extra member, up to 108,544 bytes per block | 16 extra blocks use 1,736,704 payload bytes plus metadata and staging. No remote graphics commands. |
| Motion | Diagnostic rig and pose fields | No live rendering, fractional social animation phase, collision or interaction authority. |

## Gates

All listed sizes passed synthetic roster and resource tests. All in-game gates remain open. No human trial may be inferred from a synthetic pass.

| Players | Required evidence before promotion |
|---:|---|
| 4 | Compare vanilla and experimental clients across join, leave, meal, equipment, quest and return. No state drift. |
| 8 | Verify an independently owned fifth through eighth actor, camera, disposal, stale-pose expiry and no native slot writes. |
| 12 | Measure animation phase, culling, frame times and memory during simultaneous swaps and reconnects. No resource leak. |
| 16 | Exercise table contention, collisions and social interaction routing. No interaction may address a native array by social index. |
| 20 | Soak with churn, repeated quest exits and reentry. All observers agree on occupants, no stale identities or fifth quest participant. |

The laboratory also probes five players for the first extra actor. Its explicit departure list rejects duplicates, missing poses, stale generations and groups above four. Routing participants into real four-player groups is pending. No Pokke integration.
