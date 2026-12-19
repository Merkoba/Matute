# Agent Guidelines

**Read `CODEBASE_MAP.txt` first; keep it updated.** It is a routing table: which file owns what, and where every protocol method, command, action and cross-process flow lives. Update it in the same commit as any change that adds, removes, renames or moves a file, RPC method, CLI command, action or cross-process flow.

Keep the map small. One or two lines per file saying what it owns; no function or member lists, no descriptions of behaviour, no constants or timings. A change inside a file (a new function, a new option, a tweak) does not touch the map. Explanations of why something is done belong in a comment next to the code.

## Project Rules

- Matute is C++23 + Qt 6 Widgets (6.8+) + libghostty-vt, Linux/Wayland only, built with CMake inside the Nix flake. Three binaries: `matuted` (daemon), `matute` (GUI), `matutectl` (CLI). See `docs/architecture.md` and `docs/protocol.md`.
- Build, run, test and debug through `./run.sh` (see README for options). It enters `nix develop` itself and uses a separate dev daemon (`MATUTE_RUNTIME_DIR=$XDG_RUNTIME_DIR/matute-dev`), so it never touches an installed Matute.
- **Do not run tests, lint or fuzzers on your own**: no `./run.sh --test`, `--lint`, `--lint-all` or `--fuzz`, and no `./check.sh`. They are slow; the user runs `./check.sh` themselves once in a while. Run them only when the user explicitly asks; when asked to run specific tests, use `./run.sh --test <name>` (a ctest regex, e.g. `vt_terminal`). To confirm a change compiles, use `./run.sh --build`. For UI changes, render `./run.sh --screenshots` and look at the result. Still write or update tests for new behavior; just don't run them unasked.
- Never modify the user's real `~/.claude/settings.json`.
- Every new source file starts with:
  ```cpp
  // SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
  // Copyright (C) 2026 Merkoba
  ```
- Licensing is dual (GPLv3 + commercial), so every dependency must be permissive (MIT/BSD/Apache/zlib/ISC) or LGPL linked dynamically. No GPL-only code or libraries, no GPL-only Qt modules. Ask before adding any dependency.
- Wrap libghostty-vt only inside `VtTerminal`; nothing else calls its C API.
- The daemon is single-threaded on one Qt event loop. No second event loop and no worker threads without discussing it first.

## C++ Conventions

- No raw `new`/`delete` except Qt objects created with a parent. Use values, `std::unique_ptr`, `std::make_unique`.
- OS resources go in RAII types (`UniqueFd` for file descriptors). No bare `int fd` that outlives a function.
- Fallible operations return `std::expected`; no exceptions for normal error paths.
- No C-style casts, no manual pointer arithmetic; use `std::span`, `std::string_view`, containers. `reinterpret_cast` only in `VtTerminal` and the frame decoder, with a comment.
- Bounds-check everything decoded from the socket or read from a PTY.
- Only async-signal-safe calls between `fork` and `exec`, and nothing but the self-pipe write inside signal handlers.
- Warnings are errors. Fix them properly; a local suppression needs a comment explaining why.

## Naming Style

- Do **not** prefix private or internal names with a leading underscore: functions, variables, constants, members. (In C++, `_Uppercase` and `__double` names are also reserved by the standard.)
- Member variables use the `m_` prefix (`m_socket`, `m_paneId`). Types are `PascalCase`, functions and variables `camelCase`, constants `kPascalCase`, files `snake_case.cpp`/`.h`. Follow Qt naming for Qt overrides and signals/slots.

## Vertical Spacing (Blank Lines)

Follow a strict structural rule for blank lines rather than grouping statements by logical relatedness:

- **Keep consecutive single-line statements together** with no blank lines between them, even when they are logically unrelated.
- **Separate anything that spans multiple lines** from adjacent single-line statements and from other multi-line blocks with a blank line, even when they are logically related (do not add blank lines immediately after a block's opening brace or before its closing brace).
- This applies to **both** compound blocks (`if`/`else`, `for`, `while`, `switch`, `try`/`catch`, lambdas with a body) **and** single statements wrapped across multiple lines (multi-line function calls, assignments, initializer lists). If a statement spans more than one line, treat it as a block.
- **Treat a leading comment and the code it describes as a block**: keep the comment directly attached to the code it describes (no blank line after the comment), and surround the whole comment + code unit with blank lines like any other multi-line block:
  - A comment followed by a single-line statement forms a multi-line unit, so place a blank line before the comment and after the statement.
  - When a comment describes several consecutive single-line statements, keep them grouped directly under the comment, then add a blank line before the unrelated statements that follow.
- **Exception for collection literals (initializer lists, arrays, tables)**: do **not** add blank lines before comments or between multi-line items inside them; keep elements and their comments compact.

Example:

```cpp
someAction();
int a = 5;
auto x = std::string_view{"something"}.size();

if (a < 4) {
    doSomething();
}

int b = 49;
otherAction();

// Leading comments belong to the block, so the blank line goes before the comment.
auto result = compute(
    a,
    b,
    true
);

int c = result + 1;

// A commented single line is also treated as a block.
int limit = 10;

int d = c + limit;

// Group consecutive lines together when the comment describes all of them.
prepareInput();
runStep();
saveOutput();

unrelatedAction();

for (auto& item : items) {
    item.count += 1;

    if (item.count > 4) {
        std::println("ok");
    } else {
        std::println("what");
    }

    item.count += 2;
    std::println("{}", item.count);
}

const std::array keybindings = {
    // Tabs
    Binding{
        .action = Action::NewTab,
        .keys = "Ctrl+Shift+T",
    },
    // Splits (no blank line between items inside a collection)
    Binding{
        .action = Action::SplitRight,
        .keys = "Ctrl+Shift+D",
    },
};

int something = 45;
auto m = QStringLiteral("another line");
```

## Comments

- Add clear, helpful comments whenever logic is complex, non-obvious, or hard to follow, explaining the intent or why an approach is used.
- When implementing new functions, include a brief comment describing what the function does (on the declaration in the header for public API, on the definition for file-local helpers).
- Avoid redundant comments that just restate obvious code; focus on making non-trivial behavior easy to understand at a glance.

## Sanity Checks & Pushback

- If a request seems excessive, questionable, or would require a large refactor, heavy new dependencies, breaking changes, or anything otherwise drastic, **stop and warn the user first** instead of going straight ahead with it. Explain the tradeoffs, propose simpler alternatives if applicable, or ask clarifying questions to confirm before proceeding.

## End-of-Task Summary

At the end of a task, after summarizing what was done:

- **Vibe check**: Add a short, honest note on how the changes felt — e.g. whether they came out clean, proper, useful, and well-fitted to the codebase, or if anything felt awkward, hacky, fragile, or odd.
- **Suggested follow-ups**: If something obvious was left out of the request, or an adjacent, useful piece can be done right away to round out the work, briefly suggest it at the end so nothing important gets missed.

## Dependencies

When adding or removing dependencies, update every place that declares them: `CMakeLists.txt`, `flake.nix` (devShell and package), `THIRD_PARTY.md` (name + license), and the About dialog's license list if it ships with the app.

## Readme

If something changed and the README must be updated, do that. Same for `CODEBASE_MAP.txt` and the docs in `docs/`.
