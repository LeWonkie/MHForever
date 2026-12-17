# MHForever Extended Gathering Hall · 13 December 2026

**Development branch:** dev/extended-hall. **Release decision:** laboratory only. No public deployment, game launch, save modification, push, merge or PR.

The branch integrates five Skadi changes and the existing phase 1b reload work. A separate social simulation reaches 20 participants. Native hunt logic stays unchanged. Two synthetic clients exchanged an equipment snapshot through a private relay. No remote data is applied to a live entity.

## Implementation ledger

| Commit | Scope | Validation |
|---|---|---|
| ce3c15e | Snapshot base, upstream 1ced775 | 714 blob IDs checked |
| bea9d81 through f7c0803 | Five Skadi replays | See SKADI_INTEGRATION.md |
| 60a0678 | games/mhfu/host/hall_* backend, guest calls, hierarchy, tests and FUC map from the existing project | Synthetic RAM and lifecycle tests |
| b9125ce, b25860d, 234854c | PSP runtime receive filter, EU host, hall_channel.hpp, channel and relay tests, load harness | Malformed frames, coalescing, dedicated local PDP |
| 80ffcef, f2b2a40 | hall_staging.hpp, main.cpp and hall_async_reload.* | Arithmetic, overlaps, timeout and quarantine |
| 6c05870 | hall_meal.hpp, EU seat and overlay callbacks | One-shot and stale-state tests |
| 029f688 | games/mhfu/research/extended_hall and CMake host checks | Synthetic roster, models, expiry and departure |
| 838f406, fce1b3d | scripts/hall_load.py and packaging/hall | Windows load measurements, Linux configuration fixture |
| afa1b14, a0d3268 | SettingsPage.tsx, launcher tests and CMake copy destination | TypeScript, Vite and Windows build |

## Review guide

- [Architecture](ARCHITECTURE.md) and [protocol](NETWORK_PROTOCOL.md)
- [Skadi provenance](SKADI_INTEGRATION.md) and [safety findings](SECURITY_AUDIT.md)
- [Social hall](EXTENDED_HALL.md) and [regional support](REGION_COMPATIBILITY.md)
- [Server measurements](SERVER_BENCHMARKS.md) and [tests](TEST_RESULTS.md)
- [Known issues](KNOWN_ISSUES.md) and [next gates](ROADMAP.md)

Use `git diff --stat integration/upstream-snapshot HEAD` for the whole experiment and `git log --name-status f7c0803..HEAD` for per-commit files after the Skadi baseline.
