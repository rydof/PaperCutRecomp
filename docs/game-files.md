# Game files

[Back to the README](../README.md)

Paper Cut does not include game data. It needs an extracted copy of *Snipperclips Plus – Cut it out, together!* that you are legally entitled to use. This project does not provide game files, keys, firmware, or dumping or decryption tools, and does not explain how to obtain them.

## Supported version

| Release | Title ID | `main` build ID | Support |
|---|---|---|---|
| Snipperclips Plus v1.1.0 | `01008E20047DC000` + update `01008E20047DC800` | `93a98177f8bc854f` | Supported; full playthrough pending |
| Snipperclips Plus v1.0.0 | `01008E20047DC000` | Not measured | Not supported |
| *Snipperclips* (original release) | `0100704000B3A000` | Not measured | Not supported |

## Folder layout

Place `exefs/` and `romfs/` under `extracted/`, or choose another folder in the launcher:

```text
extracted/
├── exefs/
│   ├── main
│   ├── sdk
│   └── subsdk0 … subsdk4
└── romfs/
    └── Data/
```

Keep files from different game versions in separate folders.

## Generating the game library

The launcher can do this for you and shows its progress. **Play** stays disabled until `exefs/main`, `romfs/`, and the game library are present and no build is running.

From the command line:

| Command | Result |
|---|---|
| `python3 tools/layout.py <exefs folder>` | Prints the module layout and build IDs |
| `make gen` | Translates `extracted/exefs/` into C under `generated/` |
| `make pcgame` | Compiles `generated/` into `build/pcgame.so` (`.dll` on Windows, `.dylib` on macOS) |

## Data safety

- Never commit or upload game files, assets, fonts, keys, firmware, extracted data, or generated game code.
- Do not share `generated/` or a `build/` folder that contains the game library.
- Do not commit saves.

See [Contributing](../CONTRIBUTING.md) for the complete rules.
