# Local game files

[Back to the README](../README.md)

Paper Cut does not include game data. Its eventual input is an extracted copy of
*Snipperclips* that you are legally entitled to use. This project provides no game files,
keys, firmware, dumping/decryption tools, or instructions for obtaining them.

## Target version

| Version | Title ID | `main` build id | Project state |
|---|---|---|---|
| 1.0.0 (base) | `01008E20047DC000` | `93a98177f8bc854f` | First target; live generation has not been verified in this checkout |
| 1.1.0 (update) | `01008E20047DC800` | To be measured | Future target |

The current layout tool recognizes the base game's main build id and expected module
set. It does not yet load a generated library or verify a live game boot.

## Expected input shape

The layout tool reads executable modules from an `exefs/` directory. Future runtime work
will also need `romfs/` data, but the current app scaffold does not read or boot it.

```text
extracted/
├── exefs/
│   ├── main
│   ├── sdk
│   └── subsdk0 … subsdk4
└── romfs/
    └── Data/
```

Keep files from different versions separate. Input files remain local and must never be
committed or attached to issues or pull requests.

## What the current tools do

`python3 tools/layout.py <your-exefs-directory>` prints the layout for recognized modules.
`make gen` uses `extracted/exefs` by default and currently writes `layout.txt` and
`layout.c` under the ignored `generated/` directory. It does not translate every game
instruction or produce a complete game library.

`make probe` does not inspect these files. It prints fixed layout-only scaffold
information; it is not evidence that the game version or generated library was checked.

## Keeping data local

- Never commit or upload game files, assets, fonts, keys, firmware, extracted data, or
  generated game code.
- `generated/` and `build/` are local build outputs and must not be shared.
- Saves are the player's own and are never committed.

See [Contributing](../CONTRIBUTING.md) for all repository data-safety rules.
