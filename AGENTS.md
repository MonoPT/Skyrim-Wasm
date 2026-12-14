# Repository instructions

Stay within the requested scope. Treat proposals as context until their implementation is requested.

## Documentation

Write the root README.md for developers using Skyrim-Wasm. Keep it concise and factual. Include only current capabilities, prerequisites, setup, basic usage, and links to relevant guides as they become available. Omit fluff, implementation details, agent instructions, and task history.

Store all project documentation in topic-specific subfolders of `docs/`. Reuse the closest relevant folder or create one when needed. Keep individual guides out of the root of `docs/`. For example, the [coding guide](docs/development/coding-guide.md) belongs under development. Update affected guides and inbound links whenever behavior or paths change.

## Task tracking

Agents must proactively maintain [.agents/tasks/](.agents/tasks/) without waiting for reminders. Use one Markdown file per task with a stable descriptive filename. Its folder determines its status.

1. Before editing, review ongoing and pending records. Resume a matching task or create one in `ongoing/` for the current request. Record the goal, completion criteria, date, and next step.
2. Keep agreed work awaiting a start in `pending/`. Move its file to `ongoing/` when work begins. Move files instead of copying them to avoid duplicate status records.
3. Update the active record after each milestone, scope change, or blocker and before any handoff. Include progress, remaining work, blockers, and the next action. Keep interrupted or blocked work in `ongoing/`.
4. After verification, record the result, checks, and completion date. Move the file to `completed/`. Preserve previous records and include task changes with the work.
5. Before replying, reconcile the tracker with actual progress. Leave unfinished work visible and preserve unrelated tasks.

## Skills

- Apply [readable-code](.agents/skills/readable-code/SKILL.md) whenever writing or reviewing code, including examples and tests.
- Apply [maintainable-code](.agents/skills/maintainable-code/SKILL.md) when designing, changing, or reviewing behavior and during refactoring.

Use both skills when both apply. Never compress, minify, or obfuscate code. Use descriptive names, explicit control flow, and one statement per line.

## Before finishing

Review the diff, check documentation links, and verify any changed examples. Run relevant tests when available. Report what you checked and any checks you could not run.
