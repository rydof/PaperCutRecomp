# PaperCutRecomp Test Runner

Run all test suites via `./scripts/run_tests.sh` (auto-discovers `tests/suites/*.json` and resolves `tools/venv/bin/python` across worktrees).

## CLI Options
- `--suite <name>`: Run only selected suite(s) (repeatable or comma-separated; exits 2 on unknown suite).
- `--filter <pattern>`: Substring or glob matched against `<suite>::<test>`.
- `--verbose`: Print incremental build info, test stdout/stderr, all test lines, and uncapped failures.
- `--list`: List matching tests without executing them.
- `--self-test-fail`: Run synthetic failure verifier (exits 1).

## Output Contract (Default `--agent` Mode)
- Zero unexpected failures (exit 0), exactly one line:
  `PASS <passed>/<total> (<skipped> skipped, <xfail> xfail) in <time>s`
- One or more failures (exit 1), only failing lines (identical errors capped at 5 + suppression note) and summary:
  `FAIL <suite>::<test> | <file>:<line> | <concise_diff_or_error> | hint=<1-line_cause>`
  `FAIL <failed> failed, <passed>/<total> passed (<skipped> skipped, <xfail> xfail) in <time>s`

## Environment & Known Bugs
- `SNIPPERCLIPS_ROMFS`: Optional path to extracted Snipperclips Plus v1.1.0 RomFS for asset/integration tests (`SNIPPERCLIPS_V100_ROMFS` also accepted; skipped cleanly when unset).
- `PC_XFAIL(suite, name, bug_id, hint)` / `@pc_xfail(bug_id, hint)`: Forked expected-failure markers tracked in `tests/BUGS_AND_GAPS.md`; unexpected passes fail as XPASS.
