# Repository instructions

## User control over behavior

**Only the user may authorize a change to requested behavior, established functionality, or the introduction of a workaround.** Implement exactly what the user asked for. Preserve all existing behavior outside explicitly requested changes, including undocumented behavior, defaults, errors, side effects, timing guarantees and save compatibility. This applies even when the agent considers existing behavior a bug.

1. Before editing, identify the requested outcome and the existing contract from callers, tests, documentation and observed behavior. Record what must remain unchanged.
2. If the request conflicts with that contract, is ambiguous in a way that affects behavior, or appears to need a workaround, stop the affected work before making the change. Raise the concern directly with the user. Describe the evidence, impact and viable options, then ask for a specific decision.
3. Wait for explicit user direction. Silence, urgency, a passing test, a proposal or an agent recommendation never constitute approval. A tracker entry alone is insufficient. Continue only independent work that leaves the decision open.
4. Record the decision and its scope in the task. Resume only within that scope. An explicit request already authorizes the exact change requested. Routine implementation choices that preserve the contract and introduce no workaround need no further approval.

Never add an unrequested fallback, retry, bypass, compatibility shim, substituted result or temporary fix, even behind a flag. Never weaken a test, change a specification or suppress an error to conceal a discrepancy. If your edits introduce a regression, remove the unintended change from your own work and recheck the baseline. Raise any unresolved conflict.

**Example.** A requested optimization cannot handle a supported script. Keep the existing path intact and ask “This optimization would exclude scripts that suspend. Should I keep investigating full support or limit the optimization to scripts that cannot suspend?” Do not silently skip scripts or add a fallback.

Stay within the requested scope. Treat proposals as context until their implementation is requested.

## Documentation

Write the root README.md for developers using Skyrim-Wasm. Keep it concise and factual. Include only current capabilities, prerequisites, setup, basic usage, and links to relevant guides as they become available. Omit fluff, implementation details, agent instructions, and task history.

Store all project documentation in topic-specific subfolders of `docs/`. Reuse the closest relevant folder or create one when needed. Keep individual guides out of the root of `docs/`. For example, the [coding guide](docs/development/coding-guide.md) belongs under development. Update affected guides and inbound links whenever behavior or paths change.

Use `docs/proposals/` for proposed direction, `docs/research/upstream/` for pinned source findings and `docs/research/experiments/` for reproducible trials. Put approved decisions in numbered records under `docs/architecture/decisions/` with status, context, evidence, options, user decision and consequences. Use `docs/specifications/` for contracts, `docs/compatibility/` for tested combinations, `docs/benchmarks/` for measurements and `docs/reference/` for shared terminology. Create guides when there is material to document.

## Engineering discipline

Verify upstream symbols and signatures against a pinned revision. Separate observations, hypotheses and proposals. Document failed experiments and verification limits. Never present placeholders as working features or claim speedups without measurements.

Keep changes small and upstream edits isolated. Avoid speculative abstractions and unrelated refactors. Preserve Papyrus semantics, VM ownership, thread affinity and save compatibility. Define ownership across native boundaries. Propagate failures according to the existing contract. Never commit proprietary game assets.

## Task tracking

Agents must proactively maintain [.agents/tasks/](.agents/tasks/) without waiting for reminders. Use one Markdown file per task with a stable descriptive filename. Its folder determines its status.

1. Before editing, review ongoing, blocked and pending records. Resume a matching task or create one in `ongoing/` for the current request using the [task template](.agents/tasks/template.md). Record the goal, completion criteria, date, and next step.
2. Keep agreed work awaiting a start in `pending/`. Move its file to `ongoing/` when work begins. Move files instead of copying them to avoid duplicate status records.
3. Update the active record after each milestone, scope change, or blocker and before any handoff. Include progress, remaining work, blockers, and the next action. Move blocked work to `blocked/` with the open question or dependency. Return it to `ongoing/` only once resolved.
4. After verification, record the result, checks, and completion date. Move the file to `completed/`. Preserve previous records and include task changes with the work.
5. Before replying, reconcile the tracker with actual progress. Leave unfinished work visible and preserve unrelated tasks.

## Skills

- Apply [readable-code](.agents/skills/readable-code/SKILL.md) whenever writing or reviewing code, including examples and tests.
- Apply [maintainable-code](.agents/skills/maintainable-code/SKILL.md) when designing, changing, or reviewing behavior and during refactoring.

- Apply [research-first](.agents/skills/research-first/SKILL.md) when investigating upstream behavior.
- Apply [architecture](.agents/skills/architecture/SKILL.md) when designing module boundaries.
- Apply [incremental-development](.agents/skills/incremental-development/SKILL.md) when planning or implementing a change.
- Apply [testing](.agents/skills/testing/SKILL.md) when writing or running tests.
- Apply [code-review](.agents/skills/code-review/SKILL.md) when reviewing a diff before delivery.
- Apply [documentation](.agents/skills/documentation/SKILL.md) when writing or moving documentation.
- Apply [native-interop](.agents/skills/native-interop/SKILL.md) when changing C++, Rust or WASM interfaces.
- Apply [concurrency](.agents/skills/concurrency/SKILL.md) when changing scheduling or asynchronous execution.
- Apply [performance](.agents/skills/performance/SKILL.md) when optimizing or claiming a speedup.
- Apply [backward-compatibility](.agents/skills/backward-compatibility/SKILL.md) when changing observable behavior or persisted data.

Use all applicable skills. Never compress, minify or obfuscate code, including tests and examples. Use descriptive names, explicit control flow and one statement per line. Explain non-obvious constraints in comments.

## Definition of done

- [ ] The requested outcome and acceptance criteria are met.
- [ ] Every behavioral change and workaround has explicit user authorization. No unresolved decision affects delivery.
- [ ] The diff follows conventions and contains no unrelated edits.
- [ ] Relevant tests pass, including failure paths. Report skipped checks and limitations. Keep work blocked if required verification is unavailable.
- [ ] Affected documentation, links and examples are verified.
- [ ] The tracker reflects the result and verification evidence.
