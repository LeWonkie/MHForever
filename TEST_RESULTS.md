# Test record · 13 December 2026

**Windows desktop Release: 69/69 passed in 29.90 s, zero skips.** MSVC 19.44, Visual Studio 2022 generator, SDL 3.2.24, bundled FFmpeg, cached WebView and launcher dependencies. The CLI and graphical launcher linked. TypeScript no-emit checks and Vite succeeded. The cached UI lock differed only in the two application version fields. The five host object targets compiled against synthetic regional headers. No recompiled guest was linked or launched.

| Check | Result and boundary |
|---|---|
| Headless build | 57/59 passed offline, two opt-in network tests skipped then passed against a local reference server. |
| Desktop CTest | All 69 passed together with a private server, including Ad Hoc, backpressure, timeouts, MHFX relay, launcher settings, regional maps, synthetic RAM and OpenGL tests. |
| Strict network run | 48 of 48 submitted PDP probes received, 12 intentional omissions. Median 15.52 ms, p95 16.03 ms. PTP transferred 262,144 of 262,144 bytes. Independent two-client MHFX test passed on separate sockets. |
| ASan | MSVC AddressSanitizer passed channel, staging, meal, asynchronous reload, refresh queue and reload executables. No UBSan run. |
| Existing phase1b | 51/51 Node tests passed. FUC executable hash, 99 ELF predicates and motion checks passed. No overlay re-extraction. |
| Server | Six TCP ramps and private relay saturation completed. See SERVER_BENCHMARKS.md. Linux config fixture verified source preservation, limits and rejection of an existing destination. No systemd execution. |

## Reproduction

Configure with tests on using the Visual Studio 17 2022 x64 generator and build Release. Use cached SDKs or a connected development machine. Provide a writable short temporary directory via TEMP and TMP. Run the normal suite and the relay-specific command separately, or keep the local harness running for the whole suite as in the final run.

```sh
cmake --build build/desktop --config Release -- /m:1 /nr:false
ctest --test-dir build/desktop -C Release --output-on-failure --timeout 75
python scripts/hall_load.py /path/to/server_cpp/aemu_postoffice.exe --ctest build/desktop
```

The combined run used the same temporary server harness with the CTest name filter removed, MHF_ADHOC_TEST_SERVER and MHF_HALL_LOOPBACK set to its loopback endpoint, strict checks and jitter probes enabled. No public host. PSPDEV was unavailable, so homebrew suites were not generated.

Ninja compiler detection stalled and the parallel MSBuild attempt was abandoned. Serial MSBuild with parallel compiler processes succeeded. The first desktop build copied the 3DS host into a file named Release before the destination directory existed. The directory was restored after verifying the file hash and a0d3268 adds a creation step. A subsequent SteamGridDB local file fixture failed under the original temporary directory. It passed alone and in the complete run after changing TEMP and TMP, with assertions unchanged. The precise environmental cause is unconfirmed. The Git shell hook could not spawn in this environment. The same Python content guard was run explicitly before commits.

## Required game validation

Use disposable copies only. Record build hashes and aggregate outcomes, never raw game content.

1. Compare a four-player unmodified hall and mixed MHForever, PPSSPP and hardware peers. Confirm no extension traffic without negotiation and exercise small receive buffers and reconnects.
2. With the EU staging lock still in place, trace all resource owners before and after each load, cancel, queue conflict, departure and map transition. Do not unlock on the basis of an empty slot alone.
3. For paired FUC traces compare object identity, position, yaw, animation ID, phase, blend, secondary joints, interaction, network state and other players' allocations on ticks N and N+1. Require rollback evidence.
4. Compare the native kitchen and hall using matched inputs and controlled randomness. Test no chefs, insufficient money, already eaten, cancellation, confirmation, ticket use, exactly one debit, skills, stats, simultaneous diners, disconnect before and after payment, quest start and return. No parity claim until all match.
5. Apply the staged observer and soak gates in EXTENDED_HALL.md. Never use a fifth quest slot.
