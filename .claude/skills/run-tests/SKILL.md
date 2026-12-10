---
name: run-tests
description: Run the full Matute test suite, linters (clang-tidy) and fuzzers, then fix any failures or warnings that come up. Use when the user asks to run all the tests, lints and fuzzers, run the checks, or make the suite pass.
---

# Run tests

Run all the tests, lints and fuzzers, and fix the problems they find. Invoking this skill is the user's explicit request to run them, which `AGENTS.md` otherwise forbids doing unasked.

## Steps

1. Run the test suite: `./run.sh --test` (ASan/UBSan build, all ctest tests).
2. Run clang-tidy over everything: `./run.sh --lint-all`.
3. Run the fuzzers: `./run.sh --fuzz` (60s per target by default; pass `SECS` only if the user gives a duration). Any crash, leak or timeout input lands in `build/fuzz/artifacts-<target>/`; reproduce it by running `build/fuzz/tests/fuzz/fuzz_<target> <artifact>`.

Run each step even if an earlier one failed, so you see every problem before fixing. These are slow: run them in the background and wait for completion rather than polling.

## Fixing

- Read `CODEBASE_MAP.txt` to find your way around.
- Fix the root cause in the code. Do not weaken, skip or delete tests, loosen assertions, or add lint suppressions just to get green. If a test itself is wrong (stale expectation after an intended behavior change), fix the test and say so.
- A lint suppression is only acceptable when the warning is a genuine false positive, with a comment explaining why (per `AGENTS.md`).
- For a single failing test, iterate with `./run.sh --test <name>` (ctest regex) instead of rerunning the whole suite.
- Follow all project conventions in `AGENTS.md` (naming, blank-line rules, comments, SPDX headers on new files).
- If a fix would be large, risky, or change protocol/user-visible behavior, stop and describe it to the user instead of doing it.
- Flaky or environment-dependent failures (timing, missing display, sandbox limits): don't paper over them; report them.
- After fixing, rerun the affected step(s) to confirm they pass. Finish with one last full `./run.sh --test`, `./run.sh --lint-all` and `./run.sh --fuzz` if anything was changed.

## Report

End with: which steps passed/failed initially, what you fixed (file:line, one line each), anything left failing and why, then the usual vibe check and suggested follow-ups.
