# Restore standalone GitHub Actions

Started 2026-12-15. Both jobs in run 49544739472 failed at Ruff formatting for tests/test_lab.py. Apply the pinned formatter, verify the checks, and publish the fix.

Applied Ruff 0.11.12 formatting. Ruff format and lint, just formatting, clang-format, clang-tidy and all 13 Python tests passed locally. The formatter change preserves the trace test assertions.
