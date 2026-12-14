# Phase A · Runtime feasibility

14 December 2026 · [Proposal](../../proposals/README.md) · [Initial Wasmtime tests](../experiments/wasmtime.md) · [VM source map](../upstream/README.md)

**Proceed to a small PEX compiler experiment. Keep the runtime design provisional.** Standalone Wasmtime can suspend many calls, resume each selected call once, and interrupt busy guests. The largest measured costs were creating instances and touching guest memory. A live guest stack still cannot serve as a portable save record.

The five cloud investigations below are complete for the stated fixtures. No Skyrim executable, Windows DLL, real save, Papyrus scheduler or external mod ran. These are recommendations for the next experiments. They do not authorize any production change.

## R01 · How many calls can wait?

[Scheduler source](scheduler.cpp) · [Measurements](results.csv) · [Repeat](repeat.csv) · [Summary tool](summarize.py)

Each process shared one compiled module across independent stores. Each store held one instance, one 64 KiB memory and one pending async host call. The write case filled every byte before suspension. The pool used Wasmtime's instance allocator with memory, stack and core instance capacities set to the batch size. Stores were created fresh in both cases. Pooling did not reuse application state.

Three processes per combination, three rounds per process, four batch sizes, two allocation modes and two memory patterns gave 144 rows in each run. Each run suspended 97,344 calls, cancelled 24,336 and completed 73,008. The first run supplies all tables. A separate repeat checked reproducibility.

### Additional resident memory while suspended

Median of round three minus the same process's baseline after compiler and linker setup, in MiB. This includes host bookkeeping and memory retained from previous rounds. It excludes any pool reservations already present at baseline.

| Waiting calls | On demand, idle | Pooled, idle | On demand, written | Pooled, written |
| ---: | ---: | ---: | ---: | ---: |
| 16 | 1.11 | 1.08 | 2.00 | 2.07 |
| 128 | 2.39 | 2.50 | 10.19 | 10.57 |
| 512 | 6.72 | 7.44 | 38.83 | 39.48 |
| 2,048 | 24.82 | 26.97 | 153.00 | 154.93 |

At 2,048 pooled calls the written case used about 170 MiB total resident memory and 8.07 TiB of process virtual address space. The second run measured 154.92 MiB additional resident memory. Writing one page per call accounts for 128 MiB alone. Check address reservations and actual committed memory separately on Windows. Do not extrapolate these figures to a full Rust guest with larger heaps.

After deleting all stores in the final written round, median process RSS was 31.6 MiB on demand and 42.1 MiB pooled. The engine, linker, vectors and allocator caches were still alive. Three rounds cannot establish leak freedom.

### Timing at 2,048 calls with memory written

Median across three processes in round three. Each resume percentile is calculated within a batch first.

| Measurement | On demand | Pooled |
| --- | ---: | ---: |
| Create store, instantiate and reach wait per call | 46.17 µs | 36.76 µs |
| Delete one pending future, batch mean | 5.20 µs | 2.96 µs |
| Resume and release, p50 | 1.60 µs | 1.17 µs |
| Resume and release, p99 | 3.46 µs | 1.88 µs |
| Drain 6,144 messages including 1,536 successful calls | 3.24 ms | 2.08 ms |

Drain times ranged from 3.22–5.76 ms on demand and 1.81–2.19 ms pooled. The second pooled run's median was 2.35 ms. The first pooled round cost 53.27 µs per setup. Even the warm 36.76 µs multiplied by 2,048 is about 75 ms of serial setup. Avoid creating a burst of stores on the game thread. Begin with a bounded number of active invocations. Measure real workloads before setting that limit. Compare pooling and on-demand allocation again on Windows before selecting either.

## R02 · Scheduling and cancellation

[Queue and cancellation test](scheduler.cpp) · [Fairness test](fairness.cpp) · [Wasmtime async contract](https://github.com/bytecodealliance/wasmtime/blob/v48.0.11/crates/c-api/include/wasmtime/async.h)

The scheduler cancelled every fourth future. Four producer threads posted an old generation, a current completion and a duplicate for each slot. A single owner drained the queue after producers joined. Every resumed guest returned 42. Every host continuation released exactly once, including cancellations. Timings exclude producer work, queue wait and final store destruction. This tests concurrent producers and serial consumption. It does not measure a race between cancellation and an executing game callback.

The separate fairness test alternated 32 constant calls with 32 endless loops. A 64-entry ready queue rejected entry 65. Each busy call received 10,000 fuel units and yielded every 1,000. All short calls completed on their first poll before any loop trapped. The first loop took ten polls. Synchronous instantiation initially failed with async yielding enabled. Async linker instantiation succeeded.

Recommended scheduling rules for a prototype:

1. Reserve capacity before starting a call. Give one owner exclusive access to each store. Keep all arguments, outputs and future storage stable until deletion.
2. Distinguish a host wait from a fuel yield. Park host waits until their operation signals readiness. Requeue a fuel yield at the tail. Bound both polls and elapsed time per scheduling turn.
3. Post only generation, invocation ID, operation ID and owned result data across threads. Recheck all three IDs before resuming. Never hold a VM lock while waiting for game work.
4. Serialize completion and cancellation on the owner. Invalidate the ticket before releasing guest state. Cancel the underlying host request separately when possible. A late reply cannot reverse a completed game mutation.
5. On reload, stop admissions and advance the generation. Drain or classify pending mutations before snapshotting. Never force the game thread to wait for work only it can perform.

The measured queue uses one wait per slot per generation. Multiple waits in one invocation need the additional operation ID. A production queue also needs bounds on incoming messages and retained bytes. The synthetic ready queue alone does not enforce those limits.

## R03 · Persistence across process exit

[Checkpoint experiment](checkpoint.py) · [SKSE and VM save paths](../upstream/README.md#scheduling-and-persistence-risks)

A manually split WASM function doubled 20, then saved local value 40 and exited. A new process rebuilt the guest, resolved a synthetic handle to 2, waited until simulated tick five and returned 42. The record held a version, module digest, stage, request, handle, remaining delay, local and simulated effects. No engine object or live stack crossed processes.

| Restore input | New effects | Total in that timeline |
| --- | ---: | ---: |
| Pending record | 1 | 1 |
| Completed record | 0 | 1 |
| Original pending record loaded again | 1 | 1 |

A stale generation, incorrect request, early tick and duplicate did not cause additional execution. The experiment rejected an unresolved handle, uncertain mutation at save, changed version, changed module, negative delay, truncation and oversized data. The checksum detects accidental damage. It provides no authentication.

**Save only at defined suspension points.** Freeze admission, identify the code and schema, capture typed locals and remaining game time, and persist the pending operation or its committed result together with its owner. Reject unsupported versions and unresolved effects during development. Restore only after handle remapping and VM state are ready. Validate the entire record before scheduling anything.

The fixture keeps its effect log inside the record, which makes the simulated commit indivisible. A real game mutation and the SKSE companion file may be saved at different times. A crash between applying a mutation and writing its receipt remains unresolved. Test before and after each boundary with disposable saves. Never replay a mutation with unknown status. Arbitrary native futures and compiled module caches cannot reconstruct this state.

## R06 · C++ and Rust ownership

[C++ caller](bridge.cpp) · [Rust static library](bridge.rs) · [Wasmtime memory API](https://github.com/bytecodealliance/wasmtime/blob/v48.0.11/crates/c-api/include/wasmtime/memory.h)

A C++20 program owned the engine, store and Wasmtime linear memory. It passed a borrowed buffer through a C interface to Rust. Both builds asserted a 24-byte request with the 64-bit ticket at byte eight. A ticket larger than 32 bits survived. The last byte of a page was readable. A two-byte span there failed until memory grew from one page to two and the caller fetched the base and length again.

The test accepted a zero-length end span and rejected an excessive offset, wrong version, wrong size and null pointers. It checked the output after failures. A separate deliberate Rust panic produced status 4 under panic=unwind. The next valid read succeeded. The panic hook still printed a message. The initial compile exposed a version difference in the memory type constructor. This release requires an output pointer and a checked error result.

Prefer a narrow, versioned C interface with fixed-width fields, opaque tickets and caller-owned results. Borrow only for one synchronous call. Copy data needed after suspension. Validate offsets as length ≤ capacity − offset after checking the offset. Reacquire memory after growth or guest reentry. Release resources on the allocating side. Catch C++ exceptions and Rust unwinds before crossing the boundary. Abort-mode panics cannot be caught this way.

The native caller must supply valid aligned pointers and a truthful capacity. A size field inside an already dereferenced struct cannot validate a short allocation. For evolving layouts, check an independent length before reading the struct. Still needed on Windows: Microsoft ABI layout checks, runtime library compatibility, DLL shutdown order and callbacks during teardown.

## R10 · Resource limits and fault isolation

[Isolation tests](isolation.py) · [Store limit API](https://github.com/bytecodealliance/wasmtime/blob/v48.0.11/crates/c-api/include/wasmtime/store.h)

| Test | Observed result |
| --- | --- |
| Missing host capability | Instantiation failed because the requested host function was unavailable |
| 128 KiB memory limit | Second page succeeded, third returned −1, three-page initial memory failed |
| Table and instance limits | Third table element and second instance rejected |
| Explicit trap, integer division by zero, recursion | Received the expected distinct trap codes |
| Endless loop | Fuel exhaustion and separate epoch interruption both stopped it |
| Two stores sharing code | Peer memory stayed zero and peer returned 42 after the first store trapped |

The epoch test requested a timer tick after 20 ms. It does not establish a 20 ms deadline guarantee. Fuel counts guest work. Neither mechanism bounds a blocking host function or compilation. A previous write remained visible after a trap. Treat host mutations as potentially committed and never rerun a failed call automatically.

Start with an explicit import allowlist and no ambient filesystem, networking or process access. Bound module bytes before compilation, store count, memories, tables, queue depth, retained payloads, recursion and execution time. Cap aggregate memory independently of per-memory limits. Include module identity, invocation ID, stage and error in diagnostics. Fail one invocation through a defined VM completion path. Native host failures can still terminate the process. This experiment is insufficient for running arbitrary untrusted mods.

## Reproduce the cloud run

Linux x86-64, Intel Xeon Platinum 8573C, two CPU equivalents and an 8 GiB container limit. GCC 14.2.0, Rust 1.88.0, Python 3.12.14. Native experiments used the [48.0.11 C API archive](https://github.com/bytecodealliance/wasmtime/releases/download/v48.0.11/wasmtime-v48.0.11-x86_64-linux-c-api.tar.xz) with SHA-256 `e19c436df3926a5e7010fd2540e21e6d6d6e4542278bb4e8a332c8020844b8b6`. The two Python experiments used the separate wasmtime 48.0.0 wheel. Retest against one selected release before integration.

From this directory with a Python virtual environment active and the archive extracted outside the repository:

```sh
python3 -m pip install wasmtime==48.0.0
export WASMTIME_ROOT=/absolute/path/to/extracted-c-api
sh run.sh > /tmp/phase-a.csv
python3 summarize.py /tmp/phase-a.csv
```

[The runner](run.sh) uses temporary binaries and timeouts. Keep assertions enabled and run Python without optimization. The expected Rust panic message precedes a successful recovery check. Summary fields follow the CSV header, excluding the run number and adding the median paired RSS difference. Linux process memory comes from /proc/self/statm. This runner is separate from the mod build and requires no Skyrim assets.

## Next decision

Start Phase B with R04 and R05 together. Compile one self-authored integer loop and compare its output, destination changes and error behavior with a reference. Before expanding the runtime, validate unmodified OpenPapyrus, nested returns, real latent calls, DLL loading and save order on the selected game runtime.
