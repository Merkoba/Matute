#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba
#
# Build and run Matute for development. Works from a plain shell: it enters
# the flake devShell by itself. Uses a separate dev daemon
# (MATUTE_RUNTIME_DIR=$XDG_RUNTIME_DIR/matute-dev) so it never touches an
# installed Matute.
#
#   ./run.sh               build (Debug) and start the GUI against the dev daemon
#   ./run.sh --release     build and run the Release configuration
#   ./run.sh --fresh       stop the dev daemon first, so all sessions start clean
#   ./run.sh --gdb         run the GUI under gdb
#   ./run.sh --gdb-daemon  stop the dev daemon and run a new one under gdb (foreground)
#   ./run.sh --daemon      run only the daemon in the foreground, logging to the terminal
#   ./run.sh --ctl ARGS    build and run matutectl with ARGS against the dev daemon
#   ./run.sh --build       build only (Debug, or Release with --release), run nothing
#   ./run.sh --test [NAME] build and run the test suite (ASan/UBSan); with NAME,
#                          only the tests whose name matches it (a ctest regex)
#   ./run.sh --screenshots render the offscreen UI screenshots into build/screenshots/
#   ./run.sh --lint        run clang-tidy on sources changed since main (and their includers)
#   ./run.sh --lint-all    run clang-tidy over all our sources
#   ./run.sh --fuzz [SECS] build and run the fuzzers (default 60s each)
#   ./run.sh --bench       build Release and run the screen update benchmark

set -euo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Re-enter through the devShell unless we're already inside it. The outer
# environment is saved first so the dev daemon (and so every pane shell) can
# start without the devShell's variables (IN_NIX_SHELL, its PATH, ...).
if [[ -z "${MATUTE_GHOSTTY_SRC:-}" ]]; then
    mkdir -p "$repo/build"
    env -0 > "$repo/build/outer-env"
    export MATUTE_DEV_OUTER_ENV="$repo/build/outer-env"
    exec nix develop "$repo" --command "$repo/run.sh" "$@"
fi

cd "$repo"

config="Debug"
action="gui"
fresh=0
fuzz_seconds=60
test_filter=""
ctl_args=()

while [[ $# -gt 0 ]]; do
    case "$1" in
        --release) config="Release" ;;
        --fresh) fresh=1 ;;
        --gdb) action="gdb" ;;
        --gdb-daemon) action="gdb-daemon" ;;
        --daemon) action="daemon" ;;
        --build) action="build" ;;
        --test)
            action="test"

            if [[ $# -gt 1 && "$2" != -* ]]; then
                test_filter="$2"
                shift
            fi
            ;;
        --screenshots) action="screenshots" ;;
        --lint) action="lint" ;;
        --lint-all) action="lint-all" ;;
        --bench) action="bench" ;;
        --fuzz)
            action="fuzz"

            if [[ $# -gt 1 && "$2" =~ ^[0-9]+$ ]]; then
                fuzz_seconds="$2"
                shift
            fi
            ;;
        --ctl)
            action="ctl"
            shift
            ctl_args=("$@")
            break
            ;;
        -h|--help)
            sed -n '5,24p' "$0" | sed 's/^# \{0,1\}//'
            exit 0
            ;;
        *)
            echo "run.sh: unknown option $1 (see --help)" >&2
            exit 2
            ;;
    esac

    shift
done

build_dir="build/$(tr '[:upper:]' '[:lower:]' <<< "$config")"
bin="$build_dir/src"

export MATUTE_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/matute-dev"
export MATUTE_LOG_FILE="$repo/build/matuted.log"
# GUI preferences (QSettings) and config.toml for development runs, away from
# the installed app's, unless MATUTE_CONFIG_DIR is set already (e.g. to
# ~/.config to try the real settings file).
export MATUTE_CONFIG_DIR="${MATUTE_CONFIG_DIR:-$repo/build/config}"
# The dev daemon's saved tabs (session.json), kept across reboots like the
# installed daemon's but never in its place.
export MATUTE_STATE_DIR="${MATUTE_STATE_DIR:-$repo/build/state}"
export LSAN_OPTIONS="suppressions=$repo/tests/lsan.supp:print_suppressions=0"
export UBSAN_OPTIONS="print_stacktrace=1:halt_on_error=1"
export ASAN_OPTIONS="detect_leaks=1:abort_on_error=1"

# Configures (first time) and builds a build directory incrementally.
build() {
    local dir="$1"
    local type="$2"
    shift 2

    if [[ ! -f "$dir/build.ninja" ]]; then
        cmake -S . -B "$dir" -G Ninja -DCMAKE_BUILD_TYPE="$type" "$@"
    fi

    cmake --build "$dir"
}

# Asks the dev daemon to kill its sessions and exit; fine if none is running.
stop_daemon() {
    if [[ -S "$MATUTE_RUNTIME_DIR/matuted.sock" ]]; then
        echo "run.sh: stopping the dev daemon"
        "$bin/ctl/matutectl" shutdown 2>/dev/null || true

        for _ in $(seq 50); do
            [[ -S "$MATUTE_RUNTIME_DIR/matuted.sock" ]] || break
            sleep 0.1
        done
    fi

    # A daemon from an older protocol refuses this matutectl's hello: stop it
    # by pid (only processes named matuted serving this runtime dir).
    local pids=()

    for dir in /proc/[0-9]*; do
        [[ "$(cat "$dir/comm" 2>/dev/null)" == "matuted" ]] || continue

        if tr '\0' '\n' < "$dir/environ" 2>/dev/null | grep -qxF "MATUTE_RUNTIME_DIR=$MATUTE_RUNTIME_DIR"; then
            pids+=("${dir#/proc/}")
        fi
    done

    if [[ ${#pids[@]} -gt 0 ]]; then
        echo "run.sh: stopping an incompatible dev daemon (pid ${pids[*]})"
        kill -TERM "${pids[@]}" 2>/dev/null || true

        for _ in $(seq 50); do
            kill -0 "${pids[@]}" 2>/dev/null || break
            sleep 0.1
        done
    fi
}

# Reconstructs the environment from before `nix develop` when run.sh was
# started from a shell that was already inside the devShell (so nothing was
# saved): asks nix which variables the devShell sets and takes them back out.
# Writes it to build/outer-env-derived and points MATUTE_DEV_OUTER_ENV at it;
# on failure leaves MATUTE_DEV_OUTER_ENV unset (panes then get the devShell).
derive_outer_env() {
    local out="$repo/build/outer-env-derived"
    local dev_json="$repo/build/devshell-env.json"

    if ! nix print-dev-env --json "$repo" > "$dev_json" 2>/dev/null; then
        echo "run.sh: couldn't query the devShell (nix print-dev-env); panes will inherit it" >&2
        return 0
    fi

    # Rules, mirroring what nix develop does on entry:
    # - PATH and XDG_DATA_DIRS are the devShell's value followed by the outer
    #   one, so the devShell's entries are stripped.
    # - QT_PLUGIN_PATH gets the shellHook's entries, stripped the same way.
    # - Every other variable the devShell exports is dropped, except the few
    #   nix develop keeps from outside (HOME, TERM, ...) when they differ from
    #   the devShell's value. TMPDIR and friends point at nix develop's own
    #   temp dir, so they're dropped too.
    python3 -c '
import json, os, re, sys

with open(sys.argv[1]) as file:
    dev = json.load(file)["variables"]

env = dict(os.environ)
kept = {"HOME", "SHELL", "TERM", "TZ"}

# Removes every occurrence of the run of entries in `added` from the
# colon-separated list `name`. Usually a prefix, but something outside nix
# develop may have prepended entries of its own after entering it.
def strip_run(name, added):
    if name not in env or not added:
        return

    entries = env[name].split(":")
    drop = added.split(":")
    index = 0

    while index + len(drop) <= len(entries):
        if entries[index:index + len(drop)] == drop:
            del entries[index:index + len(drop)]
        else:
            index += 1

    if entries:
        env[name] = ":".join(entries)
    else:
        del env[name]

for name in ("PATH", "XDG_DATA_DIRS"):
    strip_run(name, dev.get(name, {}).get("value", ""))

hook = dev.get("shellHook", {}).get("value", "")
match = re.search(r"export QT_PLUGIN_PATH=\"([^\"$]*)", hook)

if match:
    strip_run("QT_PLUGIN_PATH", match.group(1))

for name, var in dev.items():
    if var.get("type") != "exported" or name in ("PATH", "XDG_DATA_DIRS"):
        continue

    if name in kept and env.get(name) != var.get("value"):
        continue

    env.pop(name, None)

for name in ("MATUTE_DEV_OUTER_ENV", "IN_NIX_SHELL", "NIX_GCROOT", "name"):
    env.pop(name, None)

with open(sys.argv[2], "wb") as file:
    for name, value in env.items():
        file.write(os.fsencode(name) + b"=" + os.fsencode(value) + b"\0")
' "$dev_json" "$out" || return 0

    export MATUTE_DEV_OUTER_ENV="$out"
}

# Runs a command with the environment run.sh was started from (saved before
# entering the devShell, or derived when run.sh started inside it) plus the dev
# variables, so the daemon's panes don't inherit the devShell. Falls back to
# the current environment when neither is available.
with_outer_env() {
    if [[ -z "${MATUTE_DEV_OUTER_ENV:-}" && -n "${IN_NIX_SHELL:-}" ]]; then
        derive_outer_env
    fi

    if [[ -z "${MATUTE_DEV_OUTER_ENV:-}" || ! -f "$MATUTE_DEV_OUTER_ENV" ]]; then
        "$@"
        return
    fi

    local outer=()
    mapfile -d '' outer < "$MATUTE_DEV_OUTER_ENV"

    env -i "${outer[@]}" \
        MATUTE_RUNTIME_DIR="$MATUTE_RUNTIME_DIR" \
        MATUTE_STATE_DIR="$MATUTE_STATE_DIR" \
        ${MATUTE_LOG_FILE:+MATUTE_LOG_FILE="$MATUTE_LOG_FILE"} \
        LSAN_OPTIONS="$LSAN_OPTIONS" \
        UBSAN_OPTIONS="$UBSAN_OPTIONS" \
        ASAN_OPTIONS="$ASAN_OPTIONS" \
        "$@"
}

# Starts the dev daemon in the background unless one is running already
# (matuted --detach returns immediately in that case).
ensure_daemon() {
    with_outer_env "$bin/daemon/matuted" --detach
}

# Warns when the running dev daemon is from an older build: the linker
# replaced its binary since it started, so /proc/<pid>/exe says "(deleted)".
# The GUI then talks to old code (or refuses it after a protocol change).
warn_stale_daemon() {
    local daemon
    daemon="$(realpath "$bin/daemon/matuted" 2>/dev/null)" || return 0

    for exe in /proc/[0-9]*/exe; do
        if [[ "$(readlink "$exe" 2>/dev/null)" == "$daemon (deleted)" ]]; then
            echo "run.sh: the dev daemon was started from an older build; use --fresh to restart it (ends the dev sessions)" >&2
            return 0
        fi
    done
}

# Prints the .cpp files under src/ and tests/ that changed since the branch
# point with main (committed, staged, unstaged and untracked), plus every .cpp
# that includes a changed header, directly or through other headers. Prints
# "ALL" when the lint config itself changed or there is no main to compare to.
lint_changed_files() {
    local base

    if ! base="$(git merge-base HEAD main 2>/dev/null || git merge-base HEAD origin/main 2>/dev/null)"; then
        echo ALL
        return
    fi

    local changed
    changed="$({ git diff --name-only --diff-filter=d "$base"; git ls-files --others --exclude-standard; } | sort -u)"

    if grep -qE '(^|/)\.clang-tidy$' <<< "$changed"; then
        echo ALL
        return
    fi

    local -A seen=()
    local -a pending=()
    local -a files=()
    local path

    while IFS= read -r path; do
        case "$path" in
            src/*.cpp|tests/*.cpp) files+=("$path") ;;
            src/*.h|tests/*.h) pending+=("$path") ;;
        esac
    done <<< "$changed"

    # Walk the include graph upwards from each changed header. Headers under
    # src/ are included by their path below src/, test headers by file name.
    while [[ ${#pending[@]} -gt 0 ]]; do
        local header="${pending[0]}"
        pending=("${pending[@]:1}")
        [[ -n "${seen[$header]:-}" ]] && continue
        seen[$header]=1

        local include="${header#src/}"
        [[ "$header" == tests/* ]] && include="${header#tests/}"

        while IFS= read -r path; do
            case "$path" in
                *.cpp) files+=("$path") ;;
                *.h) pending+=("$path") ;;
            esac
        done < <(grep -rlF --include='*.cpp' --include='*.h' "#include \"$include\"" src tests || true)
    done

    if [[ ${#files[@]} -gt 0 ]]; then
        printf '%s\n' "${files[@]}" | sort -u
    fi
}

# Runs clang-tidy over the sources whose paths match an anchored regex.
# Only our sources: generated moc files are in the compile database too.
run_lint() {
    build build/debug Debug
    run-clang-tidy -quiet -p build/debug "$1"
}

gui_binary() {
    local path="$bin/client/matute"

    if [[ ! -x "$path" ]]; then
        echo "run.sh: the GUI ($path) is not built yet" >&2
        exit 1
    fi

    echo "$path"
}

case "$action" in
    build)
        build "$build_dir" "$config"
        ;;

    test)
        build build/debug Debug

        # A filter that matches nothing is an error, so a typo doesn't pass silently.
        if [[ -n "$test_filter" ]]; then
            ctest --test-dir build/debug --output-on-failure --no-tests=error -R "$test_filter"
        else
            ctest --test-dir build/debug --output-on-failure
        fi
        ;;

    bench)
        build build/release Release
        build/release/tests/bench_screen
        ;;

    lint)
        files="$(lint_changed_files)"

        if [[ "$files" == ALL ]]; then
            echo "run.sh: lint config changed or no main branch found; linting everything"
            run_lint "^$repo/(src|tests)/.*\\.cpp\$"
        elif [[ -z "$files" ]]; then
            echo "run.sh: no sources changed since main; nothing to lint (--lint-all checks everything)"
        else
            echo "run.sh: linting $(wc -l <<< "$files") changed file(s) (--lint-all checks everything)"
            # Escape regex metacharacters (dots, mostly) in the paths.
            pattern="$(sed 's/[][\\.^$*+?(){}|]/\\&/g' <<< "$files" | paste -sd '|')"
            run_lint "^$repo/($pattern)\$"
        fi
        ;;

    lint-all)
        run_lint "^$repo/(src|tests)/.*\\.cpp\$"
        ;;

    fuzz)
        CC=clang CXX=clang++ build build/fuzz Debug -DMATUTE_BUILD_FUZZERS=ON -DMATUTE_BUILD_TESTS=OFF -DMATUTE_BUILD_GUI=OFF

        for target in protocol vt json config web; do
            work="build/fuzz/corpus-$target"
            mkdir -p "$work" "build/fuzz/artifacts-$target"
            echo "run.sh: fuzzing $target for ${fuzz_seconds}s"

            "build/fuzz/tests/fuzz/fuzz_$target" \
                -max_total_time="$fuzz_seconds" \
                -max_len=65536 \
                -rss_limit_mb=2048 \
                -timeout=10 \
                -print_final_stats=1 \
                -artifact_prefix="build/fuzz/artifacts-$target/" \
                "$work" "tests/fuzz/corpus/$target"
        done
        ;;

    ctl)
        build "$build_dir" "$config"
        [[ $fresh -eq 1 ]] && stop_daemon
        warn_stale_daemon
        ensure_daemon
        exec "$bin/ctl/matutectl" "${ctl_args[@]}"
        ;;

    daemon)
        build "$build_dir" "$config"
        [[ $fresh -eq 1 ]] && stop_daemon
        unset MATUTE_LOG_FILE
        with_outer_env "$bin/daemon/matuted"
        ;;

    gdb-daemon)
        build "$build_dir" "$config"
        stop_daemon
        unset MATUTE_LOG_FILE
        exec gdb --args "$bin/daemon/matuted"
        ;;

    screenshots)
        build "$build_dir" "$config"
        mkdir -p build/screenshots
        QT_QPA_PLATFORM=offscreen "$(gui_binary)" --screenshots "$repo/build/screenshots"
        echo "run.sh: screenshots in build/screenshots/"
        ;;

    gui|gdb)
        build "$build_dir" "$config"
        [[ $fresh -eq 1 ]] && stop_daemon
        warn_stale_daemon

        # Start the daemon here rather than letting the GUI spawn it: the GUI
        # runs inside the devShell, and a daemon it starts (and so every pane
        # shell) would inherit IN_NIX_SHELL, its PATH, and the rest.
        ensure_daemon

        gui="$(gui_binary)"

        if [[ "$action" == "gdb" ]]; then
            exec gdb --args "$gui"
        fi

        exec "$gui"
        ;;
esac
