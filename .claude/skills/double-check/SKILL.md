---
name: double-check
description: Do a general audit of the Matute codebase (or the area the user names), find critical bugs, flaws and things that could be simplified, and fix them. Use when the user asks to double-check, audit, or sanity-sweep the code.
---

# Double-check

Do a general audit of the code and fix what you find.

## Scope

- If the user names files, a feature or a recent change, audit that.
- Otherwise audit the whole project, starting with the most recently changed areas (`git log`, `git diff`) and the riskiest code: socket/frame decoding, PTY handling, fork/exec, signal handling, the daemon event loop, and the `VtTerminal` wrapper.
- Read `CODEBASE_MAP.txt` first to find your way around.
- For a full-project audit done in passes, follow `check_plan.txt` (next to this file): ten areas by risk, with the files to read and what to check in each. The user names which areas to do ("do 1 and 2").

## What to look for

1. **Critical bugs**: crashes, use-after-free, dangling references, leaks, out-of-bounds reads on socket/PTY data, unchecked `std::expected` results, races between GUI and daemon state, off-by-one errors, wrong protocol handling, broken edge cases (empty, max size, reconnect, close-while-busy).
2. **Flaws**: violations of `AGENTS.md` rules (raw `new`/`delete`, bare fds, exceptions for normal errors, C-style casts, non-async-signal-safe calls after `fork`, libghostty-vt calls outside `VtTerminal`), missing bounds checks, inconsistent behavior between the GUI, daemon and `matutectl`, docs or `CODEBASE_MAP.txt` out of sync with the code.
3. **Simplifications**: dead code, duplicated logic that could share a helper, needless indirection, overly complex control flow, stale comments.

## How to work

- Fix what you find directly. Keep fixes focused; don't rewrite working code just for taste.
- If a fix would be large, risky, or change behavior/protocol in a user-visible way, stop and describe it to the user instead of doing it.
- Follow all project conventions in `AGENTS.md` (naming, blank-line rules, comments, SPDX headers on new files).
- Update tests, docs and `CODEBASE_MAP.txt` when a fix affects them.
- **Do not run tests, linters, fuzzers or `./check.sh`.** The user will do that later. Use `./run.sh --build` to confirm the code compiles.

## Report

End with a short list of what you found and fixed (file:line, one line each), anything you found but left alone and why, then the usual vibe check and suggested follow-ups.
