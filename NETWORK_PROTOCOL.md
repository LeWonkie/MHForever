# MHFX laboratory protocol

The EU host drops matching legacy prefixes on successful PDP reads. No equipment broadcast or guest writes are driven by that path. The laboratory uses separate sockets. The old v1 frame was 80 bytes. There is no downgrade, unsolicited hello or shared game-socket transmission.

## Version 2 snapshot

| Bytes | Meaning |
|---|---|
| 0–3 | ASCII MHFX |
| 4–7 | E, version 2, two zero reserved bytes |
| 8–15 | Nonzero join generation, little-endian uint64 |
| 16–23 | Nonzero increasing revision, little-endian uint64 |
| 24–95 | Six 12-byte canonical entries in local catalog order |

Exactly 96 bytes. Six distinct piece tags are mandatory. The receiver accepts only a byte-exact match to a full local, compatible catalog entry with a nonzero handle. This covers kind, piece, ID, ordering and auxiliary bytes together. No approved game catalog exists yet. The empty catalog rejects everything. Never populate the catalog from peer claims. Only the local handle enters HallRefreshQueue.

## Control and delivery

The caller supplies both capability masks, an authenticated transport binding and a fresh increasing generation from a serialized room coordinator. Capability bit 0 must be present on both sides. A MAC or a generation is not authentication. The test harness provides consent and identity out of band. No production discovery, authentication or key exchange exists.

One publisher per recipient retains the latest snapshot. Send it again on a bounded cadence until superseded. There is no live scheduler or acknowledgment. Gaps are allowed, old revisions ignored, and a lost final snapshot requires retransmission. Stop publication and close the receiver generation on departure, group change, quest transition or connection loss. Reject stale generations on reconnect. Keep the generation high-water mark for the room lifetime.

Three remote peers maximum per native queue. One pending appearance per peer. One round-robin dispatch attempt per safe boundary. All operations are serialized. Social presence is a separate laboratory format, with no route into the equipment or quest arrays.
