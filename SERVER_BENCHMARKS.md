# Server measurements · 13 December 2026

**Decision:** keep 250 as a pilot target. The measured ceiling is 4,000 concurrent PDP relay sessions in this configuration. No sustained gameplay capacity has been demonstrated.

## Test identity

Windows loopback, local aemu_postoffice.exe SHA-256 `7f8478100bf15fff48bf099d7fc052e2d8c188d79ae9d01a9d20a349e1d60eaa`. Exact source revision of this binary unknown. [Kethen/aemu_postoffice](https://github.com/Kethen/aemu_postoffice) HEAD ed2dc78 was two commits beyond d26abc5. The comparison covered two server.cpp files. Both push workflows succeeded. Current server_cpp/config.h still defaults to 1,000 controls, 16 per IP, 4,000 relays, 20 per MAC. server_cpp/server.cpp counts pending plus active sessions. We did not rebuild the server at HEAD.

## TCP control ramp

The first unpaced run timed out during admission at 250. The measured run waited for scan completion every 20 admissions. Each client had a distinct synthetic MAC and sent 30 timed scans of an empty directory after warm-up. All connections closed between rounds of admission. Each cohort rejoined after a 1.2 s pause. The per-IP limit was raised to 1,000 in the temporary copy only. No relay messages during these scans.

| Clients | Responses | p50 ms | p95 ms | CPU % of one core | Sampled RSS MiB | Scan payload B/s | Rejoined |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 25 | 750 | 33.66 | 34.88 | 225.75 | 10.10 | 1,474 | 25 |
| 50 | 1,500 | 33.17 | 35.35 | 238.65 | 10.30 | 2,975 | 50 |
| 100 | 3,000 | 32.98 | 37.11 | 266.56 | 10.65 | 5,917 | 100 |
| 250 | 7,500 | 77.40 | 87.20 | 272.68 | 11.20 | 6,561 | 250 |
| 500 | 15,000 | 118.28 | 137.05 | 291.82 | 11.80 | 8,227 | 500 |
| 1,000 | 30,000 | 199.06 | 231.89 | 298.85 | 13.01 | 9,368 | 1,000 |

All 57,750 timed responses arrived. TCP delivery is not a packet loss metric. p95 includes client scheduling. Throughput counts the one-byte request and completion only. CPU is server process time divided by wall time, so 300% is about three cores. Short sampling windows of 1.0–6.4 seconds, shared machine, concurrent work and a separate two-client test during part of the ramp limit reproducibility. No NIC counters, NAT traversal or Linux performance measured.

## Strict relay capacity

250 controls in 125 isolated pairs. Each active socket sent one four-byte sequence marker to its partner at every checkpoint. The harness verified the returned source MAC, port, length and payload on every socket.

| Active PDP | Verified messages | Whole batch ms | Server CPU seconds | RSS before batch MiB |
|---:|---:|---:|---:|---:|
| 250 | 250 | 15.51 | 0.031 | 11.92 |
| 1,000 | 1,000 | 22.34 | 0.094 | 13.01 |
| 2,000 | 2,000 | 36.46 | 0.156 | 14.40 |
| 3,000 | 3,000 | 90.85 | 0.312 | 15.76 |
| 4,000 | 4,000 | 77.30 | 0.234 | 16.98 |

The 4,001st connection closed at 17 sessions for that MAC, below the per-MAC limit. After mass disconnect and a two-second pause, all 250 new control clients replied. This exercises TCP-backed PDP, not unreliable UDP. Batch duration is not per-packet latency. At 250 × 16 or 1,000 × 4 the pool is full. For a proposed 20% reserve, cap observed aggregate occupancy at 3,200 including pending sessions. No assumption that real clients consume exactly 16 sockets.

## Reproduction and Linux pilot

From the repository root, supply an authorized reference binary beside its stock JSON files. No target host option exists.

```sh
python scripts/hall_load.py /path/to/server_cpp/aemu_postoffice --maximum 1000 --rounds 30
python scripts/hall_load.py /path/to/server_cpp/aemu_postoffice --relay-capacity
python scripts/hall_load.py /path/to/server_cpp/aemu_postoffice --ctest build/hall
```

For a separate Linux pilot, use `python3 packaging/hall/prepare_lab.py /path/to/server_cpp /opt/mhf-hall-lab` on a fresh destination. The example unit in packaging/hall expects an executable at that location. Inspect configuration before use. It restricts traffic to localhost and keeps 16 controls per IP. The existing server code requests a file limit of both pools plus 1,100 descriptors. The unit allows 8,192. Also check the generator's own file limit for 4,250 simultaneous sockets. No installation, public binding or firewall change was performed.

Next run on a 5750GE-class Linux machine with NVMe and 16–32 GiB. Measure RSS, CPU, queues, file descriptors, payload and interface bytes, real relay occupancy, p95/p99, loss and recovery for 30 minutes at 250 before a 24-hour soak. Include multiple authorized NATs and mixed private groups. Advance only after measuring headroom and agreeing on latency targets.
