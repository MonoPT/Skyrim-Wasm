# Allow explicit overrides of repository rules

Started 2026-12-14. The user expressly requested a way to override any project rule in `AGENTS.md`. Add a scoped clause without changing defaults or authorizing other work in this turn.

## Work

- Added the clause under user control over behavior. It applies only to explicit, scoped user decisions and cannot override higher-priority instructions or tool access controls.
- Completed 2026-12-14. Reviewed the scoped diff and passed `git diff --check -- AGENTS.md` with fsmonitor disabled. The initial unscoped check timed out. No game, deployment, or code changes.
