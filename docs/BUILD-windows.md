# Developing Paper Cut on Windows

[Back to the README](../README.md)

Windows is kept compiling, but Linux is the maintained development target. This guide
covers the current synthetic scaffold, not a playable Windows build. Windows was not
verified in the current Linux session.

## Toolchain

Use the MSYS2 **UCRT64** shell with a C compiler, `make`, Python 3, and Git. The tooling
needs `lz4`, `capstone`, and `unicorn`:

```sh
python -m venv tools/venv
tools/venv/Scripts/python.exe -m pip install lz4 capstone unicorn
```

Run `make` from the UCRT64 shell so the matching compiler is on `PATH`.

## Checks

From the repository root:

```sh
make test
make runtime-objs
make probe
python tools/status_bars.py --check
```

These checks cover synthetic fixtures and a layout-only diagnostic. `make gen` expects
`extracted/exefs` and currently writes layout metadata; it does not produce a complete
`pcgame.dll` or launch Snipperclips.

Keep extracted files and generated game code outside version control. The repository
must not contain Nintendo files, assets, keys, firmware, generated game code, or saves.
See [Contributing](../CONTRIBUTING.md) for the complete data-safety rules.
