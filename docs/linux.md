# Developing Paper Cut on Linux

[Back to the README](../README.md)

Linux is the maintained development target. The current repository is a synthetic
bring-up scaffold; it does not produce a playable game build or render a frame.

## Toolchain

For the checks available today, use a C compiler, `make`, and Python 3. The parsing and
generation tools use `lz4`, `capstone`, and `unicorn`:

```sh
python3 -m venv tools/venv
tools/venv/bin/pip install lz4 capstone unicorn
```

A Vulkan 1.3 development environment is a future graphics requirement, not needed by
the current layout-only probe.

## Checks

From the repository root:

```sh
make test
make runtime-objs
make probe
python3 tools/status_bars.py --check
```

`make test` uses synthetic fixtures. `make probe` builds the small diagnostic app and
prints fixed layout-only information; it does not read or boot a game. `make gen` expects
`extracted/exefs` and currently writes layout metadata only—it does not lift all modules
or build a game library.

## Data handling

Keep extracted files and generated game code local. The repository must not contain
Nintendo files, assets, keys, firmware, generated game code, or saves. See
[Game files](game-files.md) and [Contributing](../CONTRIBUTING.md) for the project's
safety rules.

## When a command fails

- If `make gen` cannot find `extracted/exefs/main`, the expected local input is absent;
  no game data is supplied by this repository.
- If a synthetic test fails, report the test name and output. A synthetic pass does not
  establish compatibility with the actual game.
- A Vulkan device or game-service troubleshooting guide will be useful after those paths
  exist and are tested; the current scaffold has neither.
