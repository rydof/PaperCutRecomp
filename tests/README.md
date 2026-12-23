# Test guide

Run every suite from the repository root:

```sh
./scripts/run_tests.sh
```

The runner reads the suite definitions in `tests/suites/*.json`. `make test` runs the older Makefile targets; the `legacy` suite covers most of the same programs.

| Suite | Covers |
|---|---|
| `core_hle` | Kernel, IPC, loader, and system services |
| `gfx_audio` | NVN, shader translation, texture formats, and audio |
| `input_vfs` | Input, settings, saves, and the file system |
| `integration` | Command-line runs, the boot probe, and checks against local game files |
| `toolchain` | The Python recompiler and repository tools |
| `legacy` | The original Makefile test programs |

## Options

| Option | Effect |
|---|---|
| `--suite <name>` | Run only the named suites (repeat it or separate names with commas) |
| `--filter <pattern>` | Run tests whose `<suite>::<test>` name matches a substring or glob |
| `--list` | List matching tests without running them |
| `--jobs <n>` | Set the number of parallel workers |
| `--verbose` | Show build output, test output, and every failure |
| `--self-test-fail` | Check that the runner reports failures |

## Tests that need game files

Some tests read the extracted game and are skipped unless you set its path:

```sh
SNIPPERCLIPS_ROMFS="$PWD/extracted/romfs" ./scripts/run_tests.sh
```

CI has no game files, so it runs without them.

## Output

By default the runner prints one line on success and exits with 0:

```text
PASS <passed>/<total> (<skipped> skipped, <xfail> xfail) in <time>s
```

On failure it prints one line per failing test and a summary, and exits with 1:

```text
FAIL <suite>::<test> | <file>:<line> | <error> | hint=<cause>
FAIL <failed> failed, <passed>/<total> passed (<skipped> skipped, <xfail> xfail) in <time>s
```

## Known failures

Mark a known bug with `PC_XFAIL(suite, name, bug_id, hint)` in C or `@pc_xfail(bug_id, hint)` in Python, and add it to [Bugs and gaps](BUGS_AND_GAPS.md). A marked test that starts passing is reported as a failure, so the marker is removed when the bug is fixed.
