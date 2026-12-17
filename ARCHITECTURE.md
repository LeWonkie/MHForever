# Extended hall architecture

## Boundaries

1. Stock Ad Hoc owns group membership and gameplay. Standard PSP and PPSSPP clients require no extra messages. The private laboratory endpoints have no role in quest simulation.
2. HallChannel verifies complete host snapshots against caller-provided identity and catalog evidence. HallRefreshQueue coalesces updates. HallReloadTransaction delegates only when region, hall, peer, frame, dispatcher and pose checks all pass.
3. Phase 1b provides HallNativeBackend, HallAsyncReload, guest-call adapters, hierarchical pose capture and a next-tick comparator. These are experimental components. No validated production provider connects them to a live remote player.
4. The social Scene owns presence, expiry and departure checks. ModelPool stages host-only parts for non-native participants. It neither owns PSP resources nor grants a quest slot.
5. The server hosts independent groups. Control clients, relay sockets and social seats are separate counts.

## In-place replacement contract

Capture the same entity, join generation, pose, orientation, interaction and network state before loading. Reserve unowned staging, prove all native consumers excluded, load privately and recheck the session after every yield. Resolve compatible clips and verify all joint layouts before modifying either bank. Compare matched control and restored runs on ticks N and N+1. Include held equipment, blends and secondary trees. A failed cleanup retains the lease. Do not reuse the native local swap job or remote arrival job on a live peer.

The existing FUC bridge covers a conservative compatible subset. Orientation, interaction, network continuity and unrelated resource isolation have no end-to-end proof. The older departure/arrival reference is available in f7c0803. No automatic fallback is invoked.

## Kitchen

The EU hook calls the native menu after checking chef count and the eaten flag. A pending result keeps the menu open. A confirmed result consumes host state before native rolls, ordered notification, skills, eaten flag and effect application. Other terminal results close without applying effects. No custom debit or stat arithmetic. Native parity requires the comparison in TEST_RESULTS.md.
