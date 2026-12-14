# Repository instructions

## User control over behavior

**The user may explicitly override any rule in this file.** An override applies only to the rule and work the user identifies, even if the rule is phrased as an absolute prohibition. Record the decision in the task and keep all other rules in effect. Do not infer an override from silence or a general request to continue. This clause does not override higher-priority instructions or tool access controls.

**Before the first public release, breaking changes are allowed within the requested work.** You may change or remove unreleased APIs, configuration options and data formats without separate approval. Update affected callers, tests and documentation. Explain what breaks and what users need to update. Do not add compatibility layers or workarounds unless requested.

After the first public release, ask before breaking compatibility unless the user explicitly requested that change.

**If you spot a problem, tell the user immediately and wait for their decision. Do not change anything on your own.**

Implement exactly what the user requested. Before editing, check how the affected feature works today. Preserve existing behavior outside the requested change, including undocumented behavior, defaults, errors, side effects, timing guarantees and save compatibility.

Stop if you find a possible bug, a conflict with functionality outside the request, an ambiguity that affects the result, or a need to change the request or add a workaround. This also applies if your own edits caused the problem.

1. Tell the user what you found, how you know and what it affects. If you already made changes, say what changed.
2. Explain the available options and their consequences. Ask one clear question about what the user wants to do.
3. Leave the work as it is. Do not apply a fix, undo edits, add a workaround or change tests or documentation while waiting. Never hide a problem by suppressing errors or weakening checks.
4. Wait for an explicit answer. Silence is never approval. Record the decision in the task and do only what the user authorized.

Report the issue directly to the user. A task entry alone is insufficient. While waiting, only update the task record to mark it blocked and record the open question.

## Communication

Use plain, direct language in questions, progress updates and final replies. Lead with the main point. Keep sentences short. Skip filler, praise, jargon and invented terms. Explain necessary technical terms in everyday words. Say what you verified and what remains uncertain.

**Example**

> The new version skips scripts that pause. The current version runs them. I’ve stopped editing. Should I investigate how to keep those scripts working or leave the current version in place?

Stay within the requested scope. Treat proposals as context until their implementation is requested.

## Documentation

Write the root README.md for developers using Skyrim-Wasm. Keep it concise and factual. Include only current capabilities, prerequisites, setup, basic usage, and links to relevant guides as they become available. Omit fluff, implementation details, agent instructions, and task history.

Store all project documentation in topic-specific subfolders of `docs/`. Reuse the closest relevant folder or create one when needed. Keep individual guides out of the root of `docs/`. For example, the [coding guide](docs/development/coding-guide.md) belongs under development. Update affected guides and inbound links whenever behavior or paths change.

Use `docs/proposals/` for proposed direction, `docs/research/upstream/` for pinned source findings and `docs/research/experiments/` for reproducible trials. Put approved decisions in numbered records under `docs/architecture/decisions/` with status, context, evidence, options, user decision and consequences. Use `docs/specifications/` for contracts, `docs/compatibility/` for tested combinations, `docs/benchmarks/` for measurements and `docs/reference/` for shared terminology. Create guides when there is material to document.

## Engineering discipline

Verify upstream symbols and signatures against a pinned revision. Separate observations, hypotheses and proposals. Document failed experiments and verification limits. Never present placeholders as working features or claim speedups without measurements.

Keep changes small and upstream edits isolated. Avoid speculative abstractions and unrelated refactors. Preserve Papyrus semantics, VM ownership and thread affinity. Apply the release policy above to project save formats. Define ownership across native boundaries. Propagate failures according to the existing contract. Never commit proprietary game assets.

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
- [ ] Changes stay within the request. Breaking changes follow the release policy and are documented. The user explicitly requested any workarounds. No unresolved decision affects delivery.
- [ ] The diff follows conventions and contains no unrelated edits.
- [ ] Relevant tests pass, including failure paths. Report skipped checks and limitations. Keep work blocked if required verification is unavailable.
- [ ] Affected documentation, links and examples are verified.
- [ ] The tracker reflects the result and verification evidence.

## Developer commands

Keep the standalone suite usable without Skyrim. Compare generated code with the reference interpreter and label synthetic traces. Only claim VM equivalence after checking an actual trace from the recorded runtime. Maintain the [opcode matrix](docs/compatibility/opcodes.md), [setup guide](docs/development/setup.md) and CI jobs when coverage or prerequisites change.

Keep all recipe behavior in `scripts/recipes.ps1` under PowerShell 7. Limit the Windows and Linux launchers to locating or installing PowerShell and forwarding the recipe and exit status. Keep the download version and SHA-256 hashes in sync with Microsoft's release assets. Test first use, cached use, installed PowerShell and error handling on both systems when available. Report untested platforms. Never commit the tool cache.

Use Xmake for Skyrim-Wasm. Define targets, tests and mod installation rules in `xmake.lua`. Keep upstream OpenPapyrus build instructions separate. Its own CMake presets apply only to that checkout.

Keep [justfile](justfile) and the [README](README.md) in sync without waiting for a reminder. Review them on every change to tools, dependencies, source languages, tests, build targets or packaged files. Update the recipes, prerequisites, examples and current limitations in the same change.

- `just build` compiles the project. Keep generated files under the ignored build directory.
- Once a real plugin exists, `just dist` builds first and stages all required mod files under the ignored dist directory. Maintain the install rules for binaries, scripts, assets and required dependencies. Verify the contents against a clean staging directory. Never commit generated packages.
- `just check` runs non-editing checks. Include compilation, tests and relevant linters as they become available. Report missing coverage.
- `just fmt` runs the formatters for maintained source files. Add matching formatting checks to `just check`. Preserve the original uploaded proposal.

Run the affected recipes before finishing. Verify that errors propagate and document anything that could not run. Keep the README explicit about which artifacts are runnable. The standalone runner is a developer tool. The user blocked mod packaging and MO2 deployment until a real plugin exists. Never stage a test mod, runner or placeholder as a release.
