#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
# Copyright (C) 2026 Merkoba
#
# Full project check, meant to be run by hand once in a while (agents don't
# run it unasked). Runs every step even if an earlier one fails, then prints
# a summary and exits non-zero if anything failed.
#
#   ./check.sh               test suite (ASan/UBSan) + clang-tidy over all sources
#   ./check.sh --fuzz [SECS] also run the fuzzers (default 60s each)

set -uo pipefail

repo="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Enter the devShell once here so each run.sh step doesn't re-enter it.
if [[ -z "${MATUTE_GHOSTTY_SRC:-}" ]]; then
    exec nix develop "$repo" --command "$repo/check.sh" "$@"
fi

steps=("--test" "--lint-all")

case "${1:-}" in
    "") ;;
    --fuzz)
        if [[ -n "${2:-}" ]]; then
            steps+=("--fuzz $2")
        else
            steps+=("--fuzz")
        fi
        ;;
    -h|--help)
        sed -n '5,10p' "$0" | sed 's/^# \{0,1\}//'
        exit 0
        ;;
    *)
        echo "check.sh: unknown option $1 (see --help)" >&2
        exit 2
        ;;
esac

failed=()

for step in "${steps[@]}"; do
    echo
    echo "==> ./run.sh $step"

    # Word splitting is intended: "--fuzz SECS" is two arguments.
    # shellcheck disable=SC2086
    if ! "$repo/run.sh" $step; then
        failed+=("$step")
    fi
done

echo

if [[ ${#failed[@]} -eq 0 ]]; then
    echo "check.sh: all passed (${steps[*]})"
else
    echo "check.sh: FAILED: ${failed[*]}"
    exit 1
fi
