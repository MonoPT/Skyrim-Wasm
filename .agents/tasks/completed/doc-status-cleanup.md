# Documentation status sync (post-D12 / F08–F09 / R22)

- **Priority:** Housekeeping (tiny, independent)
- **Started / last updated:** 2026-12-15 (pending)
- **Requested outcome and acceptance criteria:**
  - Update stale status notes in [integration.md](../../../docs/proposals/integration.md) (line 21 still says the hook needs in-game verification and packaging/MO2 deployment are blocked).
  - Update stale status notes in [phase-f/README.md](../../../docs/research/phase-f/README.md) (line 18 still says F08–F09 are deferred; line 31 still marks R22 open without noting the verified live 2,326-case capture).
  - Verify all markdown links and whitespace checks (`git diff --check`).
- **Established behavior to preserve:**
  - Preserve historical observations accurately (keep pre-D12 context clearly dated while reflecting current verified state on OpenPapyrus AE 1.1.0).
  - Follow `docs/` layout and `AGENTS.md` documentation rules.
- **Explicit exclusions and dependencies:**
  - Prerequisites: None.
  - **Parallelism:** **Completely independent** — can run simultaneously with any task (`P1`–`P5`) with zero code or Skyrim conflicts.
- **Relevant files and evidence:**
  - [Integration plan](../../../docs/proposals/integration.md#L21)
  - [Phase F notes](../../../docs/research/phase-f/README.md#L18-L31)
  - Completed records: `D12-wasm-return.md`, `F08.md`, `F09.md`, `R22.md`, `G07-probe-affine.md`

## Work

- [x] Move task to `ongoing/` when started.
- [x] Update `docs/proposals/integration.md` and `docs/research/phase-f/README.md` to reflect verified D10–D12, F08–F09 (`just dist` / `just deploy`), and R22 (2,326 live cases) status.
- [x] Verify affected inbound/outbound links and run `git diff --check docs/ .agents/`.
- [x] Complete and move to `completed/`.

## Decisions and handoff

- Open questions: none.
- User decision, date and exact scope authorized: User authorized 2026-12-15.
- Progress, blockers, remaining work and next action: Completed.

## Completion

- Checks, results and limitations: `git diff --check docs/` passed with exit code 0.
- Outcome and completion date: Updated `docs/proposals/integration.md` and `docs/research/phase-f/README.md` on 2026-12-15.
