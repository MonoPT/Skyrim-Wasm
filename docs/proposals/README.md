# OpenPapyrus WASM — Technical proposal and development roadmap

**Status:** Proposed / pre-alpha  
**Working name:** SkyrimWasm (provisional)  
**Target:** Skyrim Special Edition, Windows x64, one executable/runtime combination initially  
**Primary integration:** Nightfallstorm/OpenPapyrus development fork  
**Long-term delivery:** Independent SKSE extension using an upstreamed OpenPapyrus backend API  
**Last updated:** 2026-12-14

## 1. Executive summary

Build a WebAssembly scripting platform for Skyrim that provides three complementary capabilities:

1. **Modern multilingual scripting:** author game scripts in languages that target WASM, initially Rust, with non-blocking calls to the game and Papyrus.
2. **Durable asynchronous execution:** support asynchronous operations, suspended scripts, game-thread handoffs, cancellation and save/reload of supported in-flight script continuations.
3. **Transparent acceleration of existing scripts:** progressively compile eligible Papyrus `.pex` functions into WASM, execute them through Wasmtime, and leave the remainder in OpenPapyrus's interpreter.

Start with a temporary OpenPapyrus fork that exposes the VM internals needed for an alternative execution backend. Keep the WASM engine, SDK and compiler logically and physically separate. Once a real backend proves the necessary extension contracts, upstream the generic portions and eliminate the custom OpenPapyrus build if the maintainer accepts them.

The project is **investigation-first and vertical-slice-driven**. We will not build a speculative full framework, exhaustive compatibility suite, universal compiler or public SDK before proving the central technical assumptions. Early development is allowed to break APIs, save formats, guest modules and internal architecture. A small number of focused experiments are required only when they materially reduce uncertainty or unblock the next slice.

Performance is an outcome to measure, not a promise: native compilation should help computation-heavy scripts, but game-thread work, native calls, data marshalling, scheduling and object semantics may dominate real workloads.

## 2. Scope and development principles

### 2.1 Goals

- Execute sandboxed WASM guests inside Skyrim using Wasmtime and an explicit game-facing host API.
- Support ordinary synchronous guest calls and real asynchronous suspension without blocking a game or VM worker thread on an outstanding operation.
- Support Papyrus → WASM, WASM → Papyrus and WASM → engine/native calls, including latent calls where supported.
- Preserve Papyrus-visible behavior for functions selected for automatic compilation; use the existing VM as the semantic authority.
- Integrate with the existing script stack, object model, native dispatch and save/load lifecycle rather than duplicating them unnecessarily.
- Provide durable execution through supported, serializable continuation representations; eventually support language-specific durable SDK tooling and automatic lowering for PEX.
- Permit transparent PEX compilation without requiring `.psc` sources or permanently modifying installed mods.
- Keep runtime, compiler and game-specific integration separable for independent iteration and potential future reuse.
- Upstream a useful general-purpose OpenPapyrus backend interface, not a mandatory dependency on Wasmtime or this project.

### 2.2 Explicit non-goals for early development

- Maintaining backward compatibility with earlier development builds, generated modules, ABI revisions or saves.
- Existing-save migration, removing the extension mid-playthrough, or supporting production modlists.
- Supporting every Skyrim executable, VR, Linux/Proton, Fallout, Starfield or vanilla Papyrus independently of OpenPapyrus.
- Full Papyrus opcode coverage, all native functions, all languages, or arbitrary guest checkpointing without a compatible compiler/instrumentation strategy.
- A plugin marketplace, GUI, installer ecosystem, custom package manager, comprehensive documentation site or polished developer tooling.
- A stable ABI, universal backend specification, public performance guarantees, elaborate telemetry, or comprehensive CI/test matrices.

### 2.3 Engineering rules

1. Prove the riskiest behavior in the actual game before polishing abstractions.
2. Build small end-to-end slices, not large horizontal layers. A slice should produce a concrete observable result.
3. Prefer deletion or replacement over carrying experimental compatibility code. No dual-format readers or deprecated aliases in pre-alpha.
4. Use the smallest implementation that answers the next technical question. Add abstraction after a demonstrated need, not for hypothetical backends.
5. Do not write tests merely to reach coverage targets. Keep a focused executable reproducer if it saves more time than it costs.
6. Reuse OpenPapyrus and SKSE facilities where their ownership and thread contracts actually fit; do not assume every Papyrus native can safely be invoked by an arbitrary thread.
7. Investigate performance with representative measurements before optimizing. Avoid micro-optimization without a measured bottleneck.
8. Treat malformed input, unsafe FFI, stale handles, unbounded execution and lifecycle races as engineering hazards even in a disposable development build. Breaking compatibility is acceptable; avoidable process corruption is not.
9. Record important findings and decisions briefly. No mandatory architecture-review ceremony or documentation for trivial changes.
10. Do not let upstream approval block the proof of concept. Maintain the fork until an accepted alternative exists.

### 2.4 Two different meanings of compatibility

**Our development compatibility:** interfaces, formats and behaviors may be changed or discarded without migration. All saves used during development are disposable.

**Papyrus semantic correctness:** a converted function must produce the expected values, state mutations, call behavior and relevant synchronization semantics of the original function for the supported subset. This is a core product feature, not a requirement to maintain every early prototype. An unsupported function may remain interpreted. An incorrect compiled function must not be presented as supported.

## 3. Current evidence and assumptions

The upstream README describes an independent reference implementation and a modified engine, plus installation hooks. It documents worker-thread tasklets, a VM quiescence mechanism around save/load, suspended-stack handling and native calls passed to the VM update thread. These are valuable potential integration points, not proof that external tasks can already participate in them. The public Papyrus API wiki currently documents stack-related functions rather than a general external execution backend API. [R1–R3]

Wasmtime exposes asynchronous calls and host functions, execution yielding, fuel and epoch interruption. Its asynchronous execution uses runtime-managed fibers/stacks; this is not a portable game-save checkpoint format. The Component Model also supports async interfaces in recent versions, but specific language-toolchain support and Windows behavior must be established for our chosen version. [R4–R7]

SKSE exposes plugin serialization and task interfaces, which are candidate facilities for persistent data and game-thread scheduling. Their ordering relative to the OpenPapyrus lifecycle must be established, not inferred. [R8–R9]

Existing PEX tools provide candidates for decoding or understanding the bytecode format. The conversion design must be verified against actual Skyrim PEX and OpenPapyrus semantics. [R10–R13]

| Assumption | Status | How to resolve |
|---|---|---|
| Fork can intercept function dispatch while retaining VM stack identity | Unproven | I1 / in-game dispatch spike |
| A suspended external backend can release/reacquire the right VM resources | Unproven | I2 / latent round trip |
| Wasmtime can be embedded and scheduled in the selected SKSE build | Documented capabilities; integration unproven | I3 / in-game execution |
| Durable continuations can be restored coherently with Papyrus state | Unproven | I4 / save, exit, reload |
| A small PEX subset can be compiled with useful speedup | Plausible; unmeasured | I5 / translator + baseline |
| Independent DLL can use a small native integration API | Proposed | I6 / split backend |
| Upstream will accept the extension API | Unknown | Maintainer discussion after evidence |
| Arbitrary WASM guest stacks can be persisted automatically | Not assumed | Explicit research after initial durable implementation |

## 4. Architecture

### 4.1 Initial and final deployment

```mermaid
flowchart TD
    P[Existing PEX scripts] --> O[OpenPapyrus development fork]
    O --> I[Existing interpreter]
    O <-->|Experimental backend ABI| A[OpenPapyrus adapter]
    P -. eligible bytecode .-> C[PEX to WASM compiler]
    N[New WASM guest modules] --> W[Wasmtime runtime]
    C --> W
    A <--> W
    W <--> D[Async and durable task runtime]
    D <--> A
    A <--> G[SKSE / Skyrim integration]
    O <--> G
```

During the earliest spike, linking a probe directly into the fork is acceptable if that is the fastest route to learning. Do not spend days designing a DLL ABI before observing the VM contract. Move to two DLLs as soon as the first working dispatch and latent-call path make the boundary clear.

Long-term: replace the development fork with the official OpenPapyrus DLL exposing an accepted generic extension API. The extension ships its own runtime, compiler and adapter. If upstream declines, retain a small fork patch series and distribute a clearly labeled compatible build; do not promise an upstream result.

### 4.2 Ownership

| Concern | Primary owner | Notes |
|---|---|---|
| Script identity, types, properties, object state | OpenPapyrus | Compiled code must observe the same authoritative state |
| Papyrus stack lifecycle, locking, native dispatch | OpenPapyrus | Expose controlled capabilities to backend |
| External guest execution and store ownership | SkyrimWasm runtime | Owns Wasmtime Engine, Store, instances, guest memory |
| External async tasks and wakeups | SkyrimWasm runtime | Cooperates with VM; no duplicate ownership of a Papyrus stack |
| Papyrus/guest conversion and thread handoff | Adapter | Explicit typed values, references and operation IDs |
| Persistent external continuations | SkyrimWasm runtime + adapter | One coordinated save/load protocol |
| PEX parsing, IR and lowering | Compiler | Independent of in-process Skyrim whenever practical |
| Language SDK and guest-facing API | SkyrimWasm | Separate author-facing API from compiler internal ABI |

### 4.3 Runtime implementation

- **Rust** for Wasmtime embedding, task handling and the compiler. Use Wasmtime's Rust API rather than adding Extism's higher-level invocation abstraction. Extism can remain a future optional integration, not the execution foundation.
- **C++** for OpenPapyrus and SKSE glue, using the upstream build system and compatible CommonLib/SKSE dependencies. Keep unsafe engine bindings narrow.
- Start with one shared Wasmtime `Engine` and a deliberately simple store/instance policy: isolate modules or logical guests as appropriate, serialize access to each store, and allow unrelated stores to progress independently. Do not share a mutable store concurrently or assume a pending call permits another call into it.
- Core WASM modules first. Expose asynchronous host functions from Wasmtime; guest code can call a blocking-looking import while the host actually yields. For richer language-authored async interfaces, introduce WIT/Component Model after the basic model is proven.
- Separate the logical async scheduler from the physical executor. A small worker pool or Tokio executor is fine; select after the store/VM thread experiment. No blocking on game thread, and no executor `block_on` in a VM callback awaiting game work.
- Enable a mechanism for CPU yielding and a finite resource budget (epoch/fuel, memory/store limits, bounded queues and recursion). Cancellation of a guest does not necessarily undo native side effects or cancel work already accepted by Skyrim.
- Keep native pointers, VM locks, Rust references, host futures and Wasmtime objects out of guest-visible and persistent representations.

### 4.4 Cross-boundary execution

```mermaid
sequenceDiagram
    participant VM as OpenPapyrus
    participant B as Backend adapter
    participant W as WASM worker
    participant G as VM update / allowed game thread
    VM->>B: dispatch(function, context)
    B->>W: start(task, owned arguments)
    B-->>VM: suspend or yield stack
    W->>B: request native / latent operation
    B->>G: enqueue request
    Note over W,G: Worker is available while awaiting completion
    G-->>B: complete(operation ID, result)
    B-->>W: wake task
    W-->>B: return typed result
    B-->>VM: resume through VM-owned continuation
```

The exact order of state registration and publication must prevent a completion racing ahead of stack suspension. VM resumption must occur through the correct scheduler path, not through an arbitrary worker callback. Re-entrant calls (Papyrus → WASM → Papyrus) must not deadlock on object locks or a store already in use; initially reject unsupported nesting explicitly, then implement the supported call graph.

## 5. Repository and development setup

### 5.1 Repository model

Use two Git repositories and a simple local workspace, not a third orchestration repository unless coordination actually becomes burdensome.

```text
workspace/                       # local, not necessarily a Git repo
├── OpenPapyrus/                  # fork of Nightfallstorm/OpenPapyrus
│   ├── src/reference/            # unchanged by default
│   ├── src/engine/               # actual upstream engine
│   │   └── extensions/           # proposed; create only as needed
│   ├── src/hook/                 # modify only if required
│   ├── CMakeLists.txt
│   └── CMakePresets.json
└── SkyrimWasm/                   # separate repository
    ├── Cargo.toml                # Rust workspace, initially one crate
    ├── Cargo.lock
    ├── rust-toolchain.toml
    ├── CMakeLists.txt            # native bridge build
    ├── CMakePresets.json
    ├── crates/
    │   ├── runtime/              # engine, stores, async, host interface
    │   └── pex-compiler/         # add when I5 starts
    ├── native/
    │   ├── include/              # experimental C ABI
    │   ├── skse/                 # plugin entry and game lifecycle
    │   └── openpapyrus/          # VM adapter
    ├── guests/
    │   ├── wat/                  # tiny deterministic spike modules
    │   └── rust-example/         # first real SDK guest, later
    ├── fixtures/
    │   └── papyrus/              # self-authored PSC/PEX fixtures
    ├── tools/                    # build, deploy, collect logs
    ├── docs/
    │   ├── PROPOSAL.md
    │   ├── INVESTIGATIONS.md
    │   └── DECISIONS.md
    ├── README.md
    └── LICENSE
```

The tree is a target layout, not a checklist to create empty folders. Begin with the fork, one runtime crate, a native entry point and one guest fixture. Split crates when a real boundary appears (e.g. compiler needing to run independently of the game). Add `wit/`, `sdk/`, dedicated benchmark and test directories in the slices that use them.

### 5.2 Initial setup

1. Create a GitHub fork of OpenPapyrus. Keep `upstream` pointing at Nightfallstorm and preserve a clean mirror of its `main`. Work on an integration branch such as `wasm-backend-dev`.
2. Select and record one upstream commit, one Skyrim executable version supported by that commit, one matching SKSE version and required dependencies. SE 1.5.97 is the reverse-engineering reference reported by upstream, not an automatic requirement for our first runtime. Choose the combination that is actually easiest to run.
3. On a Windows x64 development machine, install Visual Studio C++ Build Tools, CMake, the package tooling required by the fork (upstream includes vcpkg configuration), Git and Rust's MSVC target. Use the fork's actual presets and local environment template; do not replace its build system. A Linux cross-build can wait.
4. Create an isolated mod-manager development profile and disposable saves. Keep game binaries, private paths, generated PEX from commercial content and saves out of Git. Use a single small self-authored game fixture.
5. Build the unchanged fork once, deploy, launch and observe the plugin loading. This is an environment check, not an exhaustive regression pass.
6. Create the extension repo and pin the selected Wasmtime release plus Rust toolchain. Prefer a supported Windows x64 release; enable only necessary features initially. Use Cargo for Rust and CMake for the C++ DLL; a Rust `staticlib` linked into the extension DLL through a C ABI is a reasonable initial choice. Check CRT/linkage and symbol/panic behavior in I3; a separate Rust DLL is an acceptable fallback.
7. Make build/deploy/log collection repeatable with a short script or existing tool. Copy artifacts into the isolated mod profile, never blindly overwrite the user's main installation. Build optimized-with-symbols for measurements.

Illustrative shell commands after creating both repositories (replace placeholders; these are not verified upstream preset names):

```powershell
git clone https://github.com/<your-account>/OpenPapyrus.git
git -C OpenPapyrus remote add upstream https://github.com/Nightfallstorm/OpenPapyrus.git
git -C OpenPapyrus fetch upstream
git -C OpenPapyrus switch -c wasm-backend-dev <selected-upstream-sha>
cd OpenPapyrus
cmake --list-presets
# Use the actual configure and build presets from the selected commit.
cd ..
git clone https://github.com/<your-account>/SkyrimWasm.git
cd SkyrimWasm
cargo build --locked
```

Use `cargo build --locked` after creating and committing the initial lockfile. Start with a WAT fixture (no guest toolchain required). When the Rust guest slice begins, select a suitable `wasm32` target based on its imports, e.g. `wasm32-unknown-unknown` for a small core guest. Component/WASI targets are separate choices.

### 5.3 Build and workflow conventions

- Pin the upstream SHA and toolchain versions in a short reproducibility record. Update intentionally; do not merge upstream on every commit.
- One development branch per active slice when useful, otherwise a simple trunk workflow. Avoid elaborate branching rules for one developer.
- Keep fork commits grouped by generic behavior, separated from temporary probes. This makes later upstreaming easier without demanding merge-ready code now.
- Commit readable logs/findings or a tiny reproduction only when valuable; don't commit large runtime traces.
- One fast compile workflow is sufficient when sharing the project. Local game execution is the authoritative integration environment. Add broader CI after interfaces settle and other contributors need it.
- Prefer rebuild → deploy → launch → run a focused fixture → inspect log. No full modlist launch or replay suite per change.

## 6. Investigation phase — validate before committing

This phase is deliberately short in scope. It is not a separate research project. Use disposable code and merge useful discoveries directly into the first implementation slices. Stop each investigation when its question is answered; do not turn spikes into frameworks. The suggested order is I0 → I1/I3 → I2 → I4/I5 → I6, with I1 and I3 able to proceed in parallel. I5 starts as soon as basic dispatch works, not after a full SDK.

| ID | Question and minimal experiment | Evidence / decision |
|---|---|---|
| I0 | Can we build and run the pinned upstream and inspect VM behavior? Locate actual dispatch, stack ownership, native scheduling and lifecycle entry points from source. | One game launch and a brief source map with file/symbol names. If blocked, resolve tooling before runtime design. |
| I1 | Can a fork route one existing Papyrus function to a dummy backend and return a value to its original caller? | One unchanged caller receives a sentinel result, stack finishes normally. If function interception is too invasive, try frame-level substitution or a native bridge; document what transparency is lost. |
| I3 | Can Wasmtime run inside the actual process, asynchronously, within a bounded budget? Embed one WAT module with a computation and an async host import; run another independent task during its wait. | Correct return, suspension without pinning a worker, clean cancellation/yield of a CPU-heavy fixture; confirm link/load and store ownership. If Rust embedding is troublesome, compare C API or DLL boundary before changing runtime. |
| I2 | Can an external invocation participate in a real latent call and resume through the VM without deadlock? | Papyrus → guest → native/latent wait → guest → Papyrus, plus an independent task making progress. Identify lock release/reacquire and thread restrictions. Try a reverse Papyrus call if the same path allows it. |
| I4 | Can we persist a pending task coherently across a real save, process exit and reload? | A manually lowered two-stage continuation, local value, timer and stable handle restore; continuation completes once per restored timeline. Capture save/load order. If VM external frames cannot be serialized, investigate materializing a compatible VM frame or an explicit backend record; do not assume raw fibers can be restored. |
| I5 | Can real PEX be lowered to a useful WASM function? | Decode one self-authored arithmetic/loop PEX function; emit WASM; compare result to interpreted execution and measure steady-state time in process. Add one native-heavy sample only to identify the likely boundary cost. If speed is poor, profile marshalling/dispatch before further compiler work. |
| I6 | Is the backend API small enough to separate into a second DLL? | Move the proven backend out of the fork; exchange a versioned function table/opaque handles and repeat one relevant path. If not, keep the direct integration briefly and isolate remaining dependencies. |

### 6.1 Source investigation map

At I0, record actual file paths and symbols from the pinned commit for:

- Function/frame entry, instruction dispatch, method resolution, arguments/locals and return paths.
- `TaskletManager` submission/worker ownership and tasklet budget; `SuspendedStackManager` wait/wake behavior and object locks.
- Native dispatch, latent completion and VM update-thread windows; how SKSE-registered native functions participate.
- Stack allocation, reference counting, object/handle lifetimes, type reload and script replacement.
- Save/load/revert/reset barriers, serializer ownership, suspended stacks and callback ordering.
- Existing API/messaging interfaces and how the extension can be discovered without load-order assumptions.

Do not map the entire codebase or audit every opcode in I0. Follow one actual call stack and the lifecycle paths it touches. Exact hook symbols are an output of investigation, not a commitment made in this proposal.

### 6.2 Investigation exit and pivot criteria

Proceed with the combined architecture once a small guest runs, a real VM round trip can yield and resume, a durable sample restores in a new process, and at least one real PEX function executes through the compiler path. It is acceptable for the first prototypes to use private hooks and experimental formats.

If a critical experiment fails, change the relevant design rather than spending time on downstream features:

- Transparent dispatch impossible without major VM changes: keep explicit WASM scripting as a useful intermediate deliverable; evaluate a deeper fork or a compatible frame replacement before promising automatic conversion.
- Latent re-entry impossible with the initial model: change scheduler ownership or store topology; do not fake async with blocking worker threads.
- Persistent arbitrary guest state impossible: retain real session-local async and pursue compiler/SDK-generated durable continuations. Do not label ephemeral execution as durable.
- PEX performance unconvincing: identify whether only compute-heavy regions benefit; narrow compiler scope and prioritize multilingual scripting. No invented speedup target.
- Upstream boundary unsuitable: retain a minimal integration patch set, rather than designing a universal plugin API without a proven consumer.

Keep one running `INVESTIGATIONS.md` with question, setup/commit, observed result, decision and next action. One paragraph and a log reference are sufficient for most spikes.

## 7. Extension API and VM integration

### 7.1 Minimal interface, grown from evidence

The first interface should be internal and ugly if necessary. After I6, use a small versioned C ABI between DLLs, with an explicit size, version, capabilities and opaque handles. The version is for rejecting mismatched builds clearly, not a pre-alpha compatibility pledge.

Conceptual contracts (not actual OpenPapyrus APIs):

| Operation | Contract |
|---|---|
| register backend | Bind callbacks after both plugins are available; prohibit callbacks after teardown |
| select function | Inspect resolved script/function identity; select backend before observable effects |
| start invocation | Snapshot/retain the arguments and context needed by the backend; return completion or suspension |
| complete / wake | Enqueue a VM-owned resume request using invocation ID and generation |
| invoke native / Papyrus | Resolve through VM metadata, honor thread policy and latent completion |
| cancel / reset | Stop or invalidate pending work, release retained objects and discard stale completions |
| prepare save / load / revert | Coordinate quiescence and state handoff for both runtimes |
| optional script-load notification | Later: identify candidate functions, enqueue compilation and invalidate changed code |

A small conceptual C-compatible function table is enough to start:

```c
typedef uint64_t OW_InvocationId;
typedef uint64_t OW_FunctionId;
typedef uint32_t OW_Status;

typedef struct OW_BackendV0 {
    uint32_t size;
    uint32_t version;
    void *user_data;
    OW_Status (*select)(void *user, OW_FunctionId function);
    OW_Status (*start)(void *user, OW_InvocationId invocation,
                       const void *owned_context);
    void (*cancel)(void *user, OW_InvocationId invocation);
} OW_BackendV0;
```

This sketch intentionally omits the host table, result schema, ownership mechanics and async lifecycle. Fill them from the proven path, not by guessing. Never allow C++ exceptions or Rust unwinding to cross the FFI boundary. Allocate/free data in its owning module or provide explicit release functions. `size`/`version` mismatches fail clearly; no negotiation matrix yet.

### 7.2 State machine and correctness rules

```text
Created → Ready → Running → Completed
                    │  └──→ Failed
                    ↓
              Waiting / Yielded → Ready
                    │
                    └──→ Cancelled (or invalidated on world reset)
```

- Papyrus owns its stack; the backend owns its guest continuation. Only one scheduler path may claim a resume at a time.
- Each request carries an invocation ID, operation ID and world generation. Duplicate, late or cancelled callbacks must not resume a stale task.
- No VM lock may be held across a suspension unless the original VM semantics explicitly require it and the integration proves it safe.
- A guest import may request work on a permitted game/VM thread, but the worker must yield while waiting; no raw direct calls into thread-affine engine functions.
- Resolve methods, states, properties and overrides through authoritative VM rules. Treat a backend `Unsupported` response as valid only before it has made observable changes.
- Never restart a failed compiled invocation in the interpreter after side effects. Return a script-visible error or follow a specifically proven recovery policy.
- Do not implement backend unloading/hot-swapping until there is a concrete need. During development, restart the game to change DLLs.

### 7.3 Concrete OpenPapyrus hook map

The following are source-level integration candidates, not a request to detour every listed function. Since we control the development fork, prefer direct internal seams and callbacks over binary hooks. The upstream engine README identifies these VM paths [R2, R14]; confirm the call order and data ownership against the pinned source in I0/I1. The first prototype needs only the dispatch and ordinary return seams.

| Capability / priority | Candidate symbol or subsystem | Proposed change |
|---|---|---|
| Resolved function selection — S1 | `VirtualMachine::AttemptFunctionCall` | After normal resolution and requisite VM checks, select backend before guest-visible effects. Preserve ordinary frame creation, locks and call-depth rules. Determine exact selection location in I1. |
| Frame execution — S1/S2 | `CodeTasklet::Process` execution path, `VirtualMachine::PushTask`, `TaskletManager` | Execute a selected frame or bounded external slice instead of interpreting PEX; reuse tasklet lifecycle where feasible. Do not replace worker scheduling up front. |
| Return — S1 | `AttemptFunctionReturn`, `FinishStackOnWorker` | Feed a typed result into existing return handling; preserve the distinction between ordinary final worker returns and callbacks/initialization requiring the VM update path. |
| Suspend/wake — S3 | `SuspendStack`, `AttemptStackResume`, `ProcessResumeQueue`, `SuspendedStackManager`, latent completion paths | Add a backend wait/continuation representation and VM-owned wake request; account for latent-native completions and object lock transitions. Avoid polling all external tasks every frame. |
| Native dispatch — S3 | `AttemptFunctionCall`, `ProcessMessageQueue`, `RunNativeOnUpdateThread`, `ProcessUpdateWindow` | Expose controlled VM call entry and completion. Respect update-thread policy and slow-pacing rules; prefer existing queued path for truly asynchronous requests before attempting fast-window reuse. |
| Freeze/save/reset — S4 | `TaskletExecutionGuard`, `TaskletManager::StopExecution`, `AllStacksFrozen`, `PrepareForSave`, `SaveGame`, `LoadGame`, `DropAllRunningData` | Make external frames visible to quiescence accounting; coordinate backend persistence, cancellation and reconnection with VM state. Avoid deadlocking the update window. |
| Script identity/invalidation — S5/S9 | Type loader/linker, `ReloadType` | Obtain resolved bytecode/metadata and invalidate compiled code; start with explicit selection and add notifications only as needed. |
| Diagnostics — as needed | `DumpRunningStacksToLog`, tasklet/stack status | Expose backend/frame identity for debugging; no new profiler framework initially. |
| Registration — S7 | VM/plugin initialization and teardown | Publish a narrow function table and register after both modules are ready. Establish callback lifetime and unregister/shutdown ordering. |

Important upstream details affecting our design:

- Engine tasklets are not limited to vanilla frame phases. OpenPapyrus routes native calls to the VM update path even if a native advertises tasklet-callable status. The backend must not bypass that policy.
- The update-window optimization may keep request data on a waiting worker's stack. A genuinely non-blocking external operation cannot assume that storage survives suspension; use owned request records and the queued path first.
- Stack completion can race with a worker unwinding its tasklet. Publish the continuation and transfer ownership in the VM's expected order, then avoid touching shared frame data after handoff.
- The documented suspension manager moves ordinary parked stacks into existing queues for saving. External frames require a coherent representation; simply adding a map of external tasks is not sufficient.
- The tasklet execution barrier counts existing tasklets. External work running on a separate executor must participate explicitly, and must not wait on a native call that needs the thread currently freezing the VM.

**Minimal initial patch:** a selection seam, one execution seam, and reuse of the ordinary return path. Add the asynchronous and lifecycle seams in their respective slices. No new script-load hook, DLL ABI, profiling API, generic registration framework or scheduler replacement is needed to prove the first function dispatch.

## 8. Async architecture and persistence

### 8.1 Define full async explicitly

Full runtime async means non-blocking host operations, timer/event waits, nested calls where supported, cancellation, cooperative/preemptive yielding for CPU work, and correct scheduling across game and VM threads. It does not imply that every language runtime or arbitrary in-flight WASM instance is automatically serializable.

Provide two complementary execution modes:

| Mode | Mechanism | Across a game restart? |
|---|---|---|
| Session-local async | Wasmtime async calls, host futures, fiber/runtime suspension | No automatic restoration |
| Durable async | Explicit continuation frames and serializable operations; guest/compiler cooperates | Yes, for supported state and operations |

The durable mode is a primary goal, not an optional post-release feature. However, the first working runtime may expose session-local calls before the durable prototype is ready. Make persistence capability explicit per guest and operation. Never silently lose a persistent quest task.

### 8.2 Session-local implementation

Use Wasmtime async imports and calls. Each suspended call returns control to the executor; when a request completes, the task is scheduled again. Establish a store ownership policy early: one in-flight mutable operation per store initially; independent stores can execute concurrently. A guest requiring concurrent operations in one instance needs a deliberate Component Model or explicit continuation design later.

Initially support timers and one thread-affine native request. Then add event waits, nested Papyrus calls, asynchronous returns, cancellation and reset. Timers must distinguish real time, active gameplay time and game/calendar time as needed by each native's semantics. Do not substitute `sleep` for every latent operation.

Budget guest CPU with fuel and/or epoch-based yielding; a yield is different from a trap and different from durable suspension. Limit memory, pending operations and queue depth. Ensure a slow guest cannot starve the game thread or all VM workers. Collect cancellation/completion through the same scheduler contract.

### 8.3 Durable continuation design

Do not serialize Wasmtime native fibers or raw memory as a substitute for execution state. Start with explicit serializable continuation frames (manually generated in I4, compiler-generated later). At a durable suspension point, unwind guest execution normally and preserve the logical state needed to resume it.

```text
DurableTask
  task_id, guest_id, code_identity, continuation_kind
  script_instance / owning Papyrus stack identity (if applicable)
  logical frames [{function_id, resume_label, typed_locals, operand_values}]
  retained logical object references
  pending operation {id, kind, state, resume destination}
  timer semantics / event subscription
  guest-owned persistent fields or declared memory regions
```

No raw VM pointer, native return address, Rust `Future`, WASM table reference or runtime-specific machine stack belongs in a save record. Module identity, schema and generation must allow incompatible records to be rejected explicitly. Do not promise arbitrary guest linear-memory restore: globals, tables, imported resources, allocators and language runtime invariants may need separate reconstruction.

For PEX, lower yielding calls and relevant control flow into resumable blocks. Preserve live locals, logical frames, pending return slots and ownership. Later, lower nested/recursive calls, call sites that may indirectly suspend, and safe points for CPU-only loops. Unsupported cases stay interpreted.

For new language guests, begin with a durable SDK exposing checkpointable state-machine tasks and serializable operations. Explore language-specific code generation, compiler instrumentation or a transform such as Binaryen Asyncify only after the simple path works. Asyncify or Component Model async alone does not establish save portability or engine consistency. Do not claim every arbitrary Rust `async fn` or WASM language can survive a restart until its lowering and state model are supported.

### 8.4 Save/load protocol

One coordinator (initially the OpenPapyrus adapter plus the fork's lifecycle hook) must manage a consistent cut across both runtimes. SKSE co-save data can store backend state, but callback ordering alone must not be assumed to synchronize it with the main save.

1. Begin save barrier: stop admission of new backend work and reach known safe points without waiting for an operation that needs a blocked game thread.
2. Capture or classify running tasks and pending host operations; persist supported durable tasks and coordinate their associated VM stack representation. A session-local task that cannot checkpoint requires an explicit policy (finish within a bounded time, reject save in development, or cancel if the script contract allows it). Never quietly orphan a VM stack.
3. Write bounded records with format revision, module identities, logical handles and operation state. Ensure both sides describe the same invocation set. If a consistent snapshot cannot be obtained, fail visibly in the development fixture.
4. Resume normal scheduling after the barrier. On load/revert, increment the world generation, cancel/invalidate previous tasks, restore logical handles through the appropriate engine/SKSE resolver, then reconnect stacks and pending operations before admitting execution.
5. Resume timers/events with the correct game semantics. For in-flight engine operations, persist a result, reconstruct a safe request or reject checkpointing if the effect is not replayable. Do not replay an unknown mutation merely because the operation was pending.

A mutation completed just before saving must not happen again solely due to restoration. Guarantees are per restored game timeline and supported game-owned effects; arbitrary external I/O does not have transactional exactly-once semantics. External I/O is outside early scope.

During development, reject outdated save versions and require new disposable saves. No migrations, cross-version restore, or support for disabling the extension on an active save until release policy explicitly changes.

## 9. PEX compiler and automatic conversion

### 9.1 Strategy

Compile the bytecode actually selected by Skyrim's mod load order, not an arbitrary loose PEX file found on disk. Keep PEX as the canonical script format and the VM as the owner of script objects. Initially opt in by function identity; eventually select eligible functions automatically. Do not rewrite distributed PEX files or replace script classes with generated stubs as the main architecture.

```mermaid
flowchart LR
    A[Resolved PEX] --> B[Decode and validate]
    B --> C[Typed control-flow IR]
    C --> D[Eligibility and effect analysis]
    D -->|Supported| E[WASM lowering]
    D -->|Unsupported| F[Interpreter]
    E --> G[Wasmtime compilation/cache]
    G --> H[VM function dispatch]
    H --> I[Shared VM state and return path]
```

Use a small typed control-flow graph with basic blocks, operations, branches, explicit calls and locals. An SSA form may help later; it is not required for the initial compiler. Emit core WASM with `wasm-encoder`, validate with `wasmparser`, and let Wasmtime's optimizing backend do most early optimization. Avoid inventing a general optimizing compiler or introducing LLVM/Binaryen until a measured issue warrants it.

### 9.2 Progressive eligibility

| Tier | Scope | Eligibility restrictions |
|---|---|---|
| C0 | Scalar arithmetic, comparisons, branches, loops, return | No external effects; explicitly selected functions |
| C1 | Locals, string/None semantics, simple conversions | Only operations with verified VM semantics |
| C2 | Script fields, properties, arrays, static/method calls | Shared VM object model; preserve aliases and virtual dispatch |
| C3 | Native and interpreted calls, latent returns | VM call/lock semantics and thread routing are available |
| C4 | Durable suspension, nested calls and recursion | Serializable frame state and recoverable continuation points |
| C5 | Automatic selection and caching | Unsupported functions reliably excluded; supported subset measured |

These are capability increments, not an obligation to implement each tier in strict isolation. A tiny C3/C4 vertical prototype should be built early to de-risk the compiler's continuation model. Do not finish every arithmetic opcode before proving that a lowered function can wait and return.

### 9.3 Semantic boundaries

Papyrus values are not all WASM primitives. Start with scalar values mapped to native WASM numeric types and use VM-owned handles for strings, objects and arrays. Preserve numeric edge cases, coercions, `None`, identity/equality, reference ownership, array aliasing, dispatch by actual state/type, error behavior, stack-depth policy and relevant scheduling. Check arithmetic overflow/division, floating-point comparison and string rules against the interpreter when adding those operations; do not assume Rust or WASM behavior is identical.

A host call per arithmetic instruction defeats the purpose of compiling. Keep ordinary scalar computation inside WASM; cross the boundary for stateful operations that require VM authority. Optimize repeated boundary crossings only after measurements. Do not create a shadow heap of mutable Papyrus objects simply to achieve benchmark wins.

A compiled function may call an interpreted function, and vice versa, through VM-owned frames. Resolve dynamic calls through the current VM state. Store function identity and dependencies rather than embedding unstable pointers. Lower potentially suspending calls into continuation points; if their behavior cannot be determined, conservatively consider them suspendable or exclude the function.

### 9.4 Selection, failure and cache

- Select before execution. If validation, compilation or eligibility fails, leave the original function interpreted. After an observable effect, never blindly restart it in the interpreter.
- Initially compile synchronously outside the gameplay dispatch hot path, using explicit selection and a CLI or a development command. Later compile candidates on a bounded background queue while they continue to execute normally.
- Cache key: effective PEX content hash, function identity, compiler/runtime build, target/configuration, backend ABI and relevant semantic dependencies. Invalidate conservatively on script replacement/reload.
- Prefer storing validated WASM bytes before implementing a native-code cache. Wasmtime's serialized native artifacts must only be loaded from a trusted source; do not deserialize arbitrary mod-provided cache blobs.
- Record a simple reason for rejection (unsupported opcode, call, type, budget or failed validation). Do not build an elaborate eligibility UI.
- Expose a global disable switch and function/script allow/deny lists when automatic selection is introduced. Changing selection must not invalidate live continuations in an active session.
- Avoid automatic rewriting of persistent tasks when switching compiler versions; pre-alpha users start a new save. Production requires a separate compatibility policy.

## 10. Multilingual scripting and host SDK

The compiler ABI and public guest API should be different layers over shared runtime services. The compiler ABI can be low-level and tightly coupled to VM semantics; the author API should use typed game operations, handles, events, tasks and clear error results. Neither is frozen during development.

Initial guest: hand-written WAT, then one Rust example using a minimal generated or handwritten binding. Demonstrate a native read, a deferred game-thread request, an event subscription and a durable task. Add WIT and Component Model support only after these paths work. Select a pinned toolchain and validate async guest generation for the specific language before claiming support; Wasmtime's host-side async does not imply all languages support the same Component Model async features.

Candidate author-facing API domains (grow by use case, not by mechanically exposing every native):

| Domain | First capability | Later |
|---|---|---|
| Forms/actors | Resolve a form/handle, read one property | Typed operations and lifetime semantics |
| Papyrus | Invoke one known function | Typed dynamic calls, event delivery, script discovery |
| Tasks | Timer, result, cancel | Durable events and SDK-generated continuations |
| State | Explicit persistent guest fields | Schemas and language-specific serializers |
| Diagnostics | Guest log and error | Profiling and source mapping |

Modules may use a small manifest for identity, entry points and requested capabilities when there is more than one example. No custom package ecosystem initially. Deny filesystem, network, arbitrary engine memory, process APIs and unrestricted WASI imports by default. Host functions enforce authorization, handle validity and thread requirements. The sandbox protects the host only to the extent that the host interface and runtime configuration are correct; do not promise immunity from malicious modules.

## 11. Vertical implementation slices

These slices are dependency-ordered demonstrations, not subsystem completion milestones. Investigation code can become a slice implementation if useful. Do not repeat an experiment as a separate formal test unless the code changed in a way that invalidates its evidence.

| Slice | Implement only what is needed | Observable completion | Defer |
|---|---|---|---|
| S0 — Dev loop | Pinned fork, one game profile, deploy/log script | Modified fork loads in the game | Cross-platform builds, CI matrix |
| S1 — Dispatch seam | One backend selected for one real function; original interpreter for others | Unchanged PEX caller receives a sentinel return | Public ABI, generalized metadata |
| S2 — Real WASM | Wasmtime, WAT module, typed scalar arguments/return, ownership | Same function runs actual WASM in Skyrim | WIT, SDK, package loader |
| S3 — Non-blocking round trip | One async native/latent request, wakeup, bounded execution, lock handoff | Guest waits; unrelated VM work advances; original caller resumes | All native types, broad event coverage |
| S4 — Durable round trip | Manually lowered continuation and coordinated save/reset/reload | Save while waiting, exit, reload, finish once with correct local/handle | Arbitrary fibers, migrations |
| S5 — Real PEX compiler | Decode a real function, lower it, dispatch transparently | Same scalar loop result and useful measured timing | Full opcode matrix, optimizer passes |
| S6 — Compiled latent call | Lower one PEX function with a real wait and retained local | Converted function survives save/reload without changing its PEX | All recursion and guest languages |
| S7 — Independent extension | Extract runtime to second DLL, minimal versioned ABI, registration | Fork + external DLL reproduce the working path | ABI stability, alternate VM backends |
| S8 — Author SDK | Rust guest, minimal events/native/task bindings, explicit durable state | Small independently authored mod runs and restores | SDKs for every language |
| S9 — Automatic candidates | Function eligibility, in-memory/cache selection, fallback and reason logging | Mixed interpreted/compiled mod fixture without manual rewrite | Whole-modlist optimization |
| S10 — Wider preview | Expand only useful opcode/native/event support, fix concrete bottlenecks | A few opted-in mods run on a disposable profile | Stable-save migration, all modlists |

S5 may start immediately after S2; do not delay the compiler until the full async subsystem is done. S4 and S6 validate the durable model early. S7 can happen earlier if extracting the DLL becomes trivial, but never block the first experiment on it. Upstream discussion can start once S1–S3 demonstrate a viable integration; submit changes when they are coherent, not necessarily after S10.

### Slice workflow

1. Write a one-sentence behavior and choose the smallest fixture that exhibits it.
2. Implement the shortest safe path, allowing internal API and format changes.
3. Run the fixture once in the relevant environment and capture the outcome or the specific blocker.
4. Keep a reproducer if useful; otherwise discard temporary instrumentation. Update the investigation note only for important findings.
5. Move on when the result answers the slice question. Do not polish, expand coverage or refactor unrelated code as a completion ritual.

## 12. Roadmap and release milestones

No calendar estimates are committed; the unknowns in VM frame integration and durable execution dominate scheduling. Advance by evidence and useful deliverables.

| Milestone | Slices | Deliverable / decision |
|---|---|---|
| M0 — Feasibility | S0–S3, I0–I3 | A real guest executes and yields through a Papyrus caller; decide VM integration and runtime ownership |
| M1 — Core proof | S4–S6, I4–I5 | Durable continuation restores; real PEX converts, including one latent call; decide whether the combined approach is viable |
| M2 — Developer prototype | S7–S8 | Independent runtime DLL plus fork, minimal author SDK; upstream-ready shape begins to emerge |
| M3 — Experimental alpha | S9–S10 | Opt-in automatic conversion and a usable multilingual example; explicit unsupported-case behavior |
| M4 — Public preview | Selected hardening work | Documented support subset, controlled resource use, useful logs, targeted correctness checks and representative measurements |
| M5 — Stable release | Separate decision | Versioned public API/save policy, supported game versions, migration decisions, compatibility and security review |

M0–M3 are intentionally disruptive. There is no obligation to preserve APIs, saves, module manifests, caches or experimental behavior between builds. M4 may remain save-breaking with explicit labels. Do not advertise safe adoption by production saves until a release policy and the relevant evidence exist. If upstream accepts the hooks, replace the fork dependency at the appropriate milestone; if not, keep the patch series and state this clearly.

### Practical backlog ordering

```text
build/deploy -> dispatch -> real guest -> latent round trip
                          \-> tiny PEX compiler --------\
latent round trip -> durable round trip -> compiled latent round trip
                                   \-> DLL boundary -> SDK
compiled latent round trip + DLL boundary -> automatic selection -> preview
```

## 13. Validation and performance policy

### 13.1 What we intentionally do not do early

No broad regression suite, exhaustive opcode matrix, mandatory test-per-commit policy, coverage targets, multi-runtime matrix, large modlist soak tests, compatibility layer for old dev builds, or speculative load/save migration fixtures. No repeated unchanged-baseline benchmark on every build. No static-analysis campaign or full fuzzing infrastructure before a working path exists.

This is not a prohibition on tests. Focused checks are cheaper than debugging when they answer a specific question. Write one when the failure would otherwise be hard to observe, when a small reproducer protects an expensive discovery, or when the compiler adds a semantic rule that cannot safely be guessed.

| Development point | Minimum useful evidence | Not required |
|---|---|---|
| Dispatch | One call and return in game | Regression of unrelated VM functions |
| Async | One real wait, second task progresses, result resumes once | Scheduler stress suite |
| Persistence | Save pending fixture, exit, reload, observe continuation | Old save migration and every timer variant |
| Compiler | Compare fixture output and relevant state against original interpreter | Full opcode coverage |
| New semantic feature | A targeted comparison if behavior is uncertain | Exhaustive permutations |
| DLL extraction | One representative path after moving the boundary | Full duplicate integration suite |
| Public preview | Focused failure/cancellation, lifecycle, malformed input/resource checks and representative workloads | Universal mod compatibility claims |

Compiler differential fixtures are specifically useful because they define the supported semantic subset; grow them with actual implemented features rather than accumulating speculative cases. Retain the handful of costly integration reproductions (latent completion, save while pending, reset, callback race) once they have paid for themselves. Later, automate them if re-running manually becomes a recurring cost.

### 13.2 Performance investigation

Measure against the pinned OpenPapyrus interpreter first, using the same PEX and game conditions. Vanilla and native C++ comparison are useful context later, not blockers. A Wasmtime-only benchmark is insufficient evidence of an in-game improvement.

Start with three workload shapes: a scalar loop, shared state/array work once supported, and repeated native calls. Capture steady-state wall time/CPU where possible, throughput, boundary crossings and compilation/instantiation costs separately. For async, observe completion latency and independent-task progress. For practical release assessment, add game frame-time distribution, VM queue delay and peak memory under representative load. Avoid treating average FPS as a direct measure of script throughput.

Use optimized builds with symbols, keep input and output equivalent, prevent work from being optimized away, warm up compiled modules, record game/runtime/CPU/configuration, and report variation over a small useful set of runs. No fixed speedup target before measurement. If the result is slower, identify whether data conversion, dispatch, locking, runtime instantiation or native work dominates; narrow the selected workload instead of optimizing everything.

## 14. Operational safety, diagnostics and failure policy

Early development may break formats, but should not deliberately ignore memory lifetime and game-thread requirements. These concerns are part of implementing a slice, not separate heavyweight process gates.

- Generation-tag invocation IDs and retained handles; drop stale completions after load/reset. Enforce a single terminal transition for each invocation.
- Bound guest memory, stack/recursion, CPU execution, queue depth and pending operations. Treat resource exhaustion as a guest failure, not a reason to block the game thread.
- Validate PEX/WASM sizes and guest memory ranges; use explicit ownership, handle validation and FFI error translation. Never pass raw VM pointers to a guest.
- On guest trap, report module/function/stack identity and complete or abort through an explicit VM path. Do not rerun effects in the interpreter. If consistency is unknown, fail visibly on the disposable development save.
- Keep logs compact: selected backend, invocation/operation ID, status transitions, module identity, error reason. Enable detailed traces only while investigating a problem. No remote telemetry.
- Freeze/save must not wait for a worker that is waiting on game-thread work. Use cooperative safe points and account for external tasks in the VM freeze contract.
- Keep script code and cache artifacts separate from save state; do not silently recreate missing code or reinterpret incompatible continuation records.

Before distributing to untrusted users, review the host capability surface, parser and FFI boundaries, runtime patch level, resource limits, failure cleanup and save behavior. Early dev builds are for trusted fixtures only; do not position them as a hardened sandbox.

## 15. Upstream strategy and licensing

The temporary fork is an enabling tool, not a competing Papyrus distribution. Keep changes in the engine implementation wherever possible, avoid altering the reference implementation and preserve generic VM contracts rather than introducing Wasmtime dependencies upstream.

Propose the smallest demonstrated seam first: resolved frame/backend selection, controlled execution/return, safe suspension and completion. Follow with lifecycle support and optional script-load invalidation when the compiler needs it. Present a minimal dummy backend and the real external consumer as evidence. Explain costs when no backend is registered, ownership rules, threading, and save implications. Do not demand a stable generic API while both projects are evolving.

A candidate PR series (adjust based on findings):

1. Internal frame execution seam, defaulting to the current interpreter.
2. Backend registration/selection and typed context with explicit lifetime.
3. External completion and cooperative suspension in existing tasklet/VM paths.
4. Lifecycle and persistence coordination, including reset and freeze accounting.
5. Optional load/reload notification and lightweight diagnostic identity.

An upstream PR does need narrow evidence that its changes work and that the ordinary path is unaffected; that is a later review requirement, not a requirement for every experimental commit. The maintainer may request a different interface or reject the change. Keep the extension adapter replaceable.

OpenPapyrus is GPL-3.0. Preserve license notices, provide corresponding source when required for distributed modified binaries, and review dependencies and PEX-tool licensing before copying implementation code. A separate dynamically linked DLL does not automatically settle whether a combined work is subject to GPL obligations. A GPL-3.0-compatible license for the tightly integrated extension is a reasonable working choice, subject to review; no proprietary relicensing assumption. Keep Bethesda assets and third-party mod bytecode out of distributed fixtures and repositories unless licensed to redistribute them. This is a technical licensing plan, not legal advice.

## 16. Risks and open decisions

| Risk / question | Response / decision point |
|---|---|
| External frames cannot be naturally represented by the VM | I1/I4: retain original frame with sidecar or investigate materialization; deeper fork if necessary |
| VM's update window uses worker-stack request lifetimes | I2: reuse queued/persistent requests for async, never retain a pointer to a departed worker stack |
| Latent completion races with ownership transfer | I2: explicit publication and generation/terminal-state contract |
| Cross-runtime call graph deadlocks on a store or object | I2/S3: define ownership; reject unsupported re-entry temporarily, then implement proper nesting |
| Save barrier fails to include external work | I4: extend freeze/quiescence accounting and coordinate serialization |
| Arbitrary language continuations cannot be restored | S4/S8: distinguish session-local and durable capabilities; require SDK/compiler lowering |
| Converted code loses VM semantic behavior | S5/S6: conservative eligibility and focused differential checks |
| Host boundary costs eliminate speedup | I5: measure and limit compiler to useful workloads |
| Runtime/DLL integration or licensing complications | I3/I6: choose a supported embedding/linkage strategy; review distribution terms |
| Upstream declines API | Keep small patch series, pin releases, communicate dependency |
| Too much SDK/IR design before evidence | Enforce slice scope and delete speculative code |

Decisions deferred until evidence: exact backend insertion point; whether execution is polled on VM workers or a separate Rust pool; frame sidecar versus materialized PEX frames; store topology for reentrant calls; durable guest lowering strategy beyond the first explicit state machine; initial public SDK target/toolchain; cache policy; support for vanilla without OpenPapyrus. No need to decide all of these before S1.

## 17. First implementation issue

**Goal:** an existing Papyrus function, called from another unchanged function, returns a backend-provided value in a disposable Skyrim session.

Scope: pin upstream and build it; inspect the resolved function/frame dispatch and normal return; add a single hardcoded backend probe for one self-authored scalar function; route its result through the existing VM return path. Record where selection happens, who owns the frame and whether there is an appropriate tasklet boundary. Do not embed Wasmtime, design a generic ABI, write a compiler, implement serialization, or add an exhaustive regression suite in this issue. If it is easier to instrument the tasklet than the call dispatcher, try that. A successful sentinel result is the handoff to S2.

## 18. References and verification limits

The following are primary implementation references or useful tooling leads. Pin exact revisions before development; links to `main` and `latest` are moving targets. The proposal is an architecture and implementation plan, not a completed source audit or a claim that the integration has already been compiled or run.

- **R1:** [OpenPapyrus repository](https://github.com/Nightfallstorm/OpenPapyrus) — license, layout and upstream implementation.
- **R2:** [OpenPapyrus engine README](https://github.com/Nightfallstorm/OpenPapyrus/blob/main/src/engine/README.md) — tasklet decoupling, VM execution barriers, suspension, save handling, native thread policy and update window.
- **R3:** [OpenPapyrus Papyrus API wiki](https://github.com/Nightfallstorm/OpenPapyrus/wiki/Papyrus-API) — currently documented stack-oriented public API.
- **R4:** [Wasmtime Rust API](https://docs.wasmtime.dev/api/wasmtime/) — execution and async model.
- **R5:** [Wasmtime Store API](https://docs.wasmtime.dev/api/wasmtime/struct.Store.html) — store ownership, fibers and execution budgeting.
- **R6:** [Wasmtime interruption guide](https://docs.wasmtime.dev/examples-interrupting-wasm.html) — fuel/epoch mechanisms.
- **R7:** [Wasmtime configuration](https://docs.rs/wasmtime/latest/wasmtime/struct.Config.html) — feature support, including Component Model async; verify the exact pinned feature set and guest toolchain.
- **R8:** [CommonLibSSE-NG SKSE interfaces](https://github.com/CharmedBaryon/CommonLibSSE-NG/blob/main/include/SKSE/Interfaces.h) — task and serialization interfaces.
- **R9:** [SKSE serialization interface documentation](https://ng.commonlib.dev/class_s_k_s_e_1_1_serialization_interface.html) — plugin persistence primitives, not proof of VM callback order.
- **R10:** [Champollion](https://github.com/Orvid/Champollion) and [PEX reader](https://github.com/Orvid/Champollion/blob/main/Pex/FileReader.cpp) — decoding/decompilation reference.
- **R11:** [Caprica](https://github.com/Orvid/Caprica) — language/compiler reference; verify Skyrim-specific support in the selected revision.
- **R12:** [wasm-tools](https://github.com/bytecodealliance/wasm-tools) — `wasmparser` and `wasm-encoder`.
- **R13:** [Binaryen](https://github.com/WebAssembly/binaryen) — optional optimization/instrumentation research, not a required early dependency.
- **R14:** [OpenPapyrus VirtualMachine.cpp](https://github.com/Nightfallstorm/OpenPapyrus/blob/main/src/engine/BSScript/Internal/VirtualMachine.cpp) — candidate source integration points, to be inspected at the pinned revision.

**Unresolved at proposal time:** no actual game build, compiler benchmark, external frame implementation, save/load round trip, or upstream acceptance has been demonstrated here. The exact dispatch and wakeup seams are hypotheses supported by the upstream implementation documentation. The roadmap explicitly validates them before dependent features are built. No performance numbers or universal language/persistence guarantees are asserted.
