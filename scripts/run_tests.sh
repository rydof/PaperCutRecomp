#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"

PYTHON_BIN=""
if [ -x "$REPO_ROOT/tools/venv/bin/python" ]; then
    PYTHON_BIN="$REPO_ROOT/tools/venv/bin/python"
else
    GIT_COMMON="$(git -C "$REPO_ROOT" rev-parse --git-common-dir 2>/dev/null || true)"
    if [ -n "$GIT_COMMON" ]; then
        case "$GIT_COMMON" in
            /*) ;;
            *) GIT_COMMON="$REPO_ROOT/$GIT_COMMON" ;;
        esac
        WORKTREE_VENV="$GIT_COMMON/../tools/venv/bin/python"
        if [ -x "$WORKTREE_VENV" ]; then
            PYTHON_BIN="$WORKTREE_VENV"
        fi
    fi
fi

if [ -z "$PYTHON_BIN" ]; then
    PYTHON_BIN="python3"
fi

exec "$PYTHON_BIN" "$REPO_ROOT/scripts/run_tests.py" "$@"
