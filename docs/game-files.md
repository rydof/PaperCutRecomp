# Local game files

[Back to the README](../README.md)

Paper Cut does not include game data. Its input is an extracted copy of *Snipperclips Plus – Cut it out, together!* that you are legally entitled to use. This project provides no game files, keys, firmware, dumping/decryption tools, or instructions for obtaining them.

## Target version

| Version | Title ID | `main` build id | Project state |
|---|---|---|---|
| 1.1.0 (Snipperclips Plus) | `01008E20047DC000` + update `01008E20047DC800` | `93a98177f8bc854f` | Verified and playable |
| Other versions (e.g. base 1.0.0 / original `0100704000B3A000`) | `0100704000B3A000` | To be measured | Not yet supported |

> Note: `01008E20047DC000` is the standalone *Snipperclips Plus* release (including Cosmic Comics, Toybox Tools, Stamp Mode, and Random Shapes), not the original 2017 non-Plus release (`0100704000B3A000`).

## Expected input shape

Place your extracted `exefs/` and `romfs/` directories under `extracted/` (or choose a custom directory in the Launcher or via CLI argument):

```text
extracted/
├── exefs/
│   ├── main
│   ├── sdk
│   └── subsdk0 … subsdk4
└── romfs/
    └── Data/
```

Keep files from different versions separate. Input files remain local and must never be committed or attached to issues or pull requests.

## Generating the local game library

- `python3 tools/layout.py <your-exefs-directory>` prints the layout for recognized modules.
- `make gen` reads `extracted/exefs` by default and writes the lifted C sources into `generated/`. You can also trigger code generation directly from the Paper Cut Launcher.
- `make pcgame` compiles `generated/` into `build/pcgame.so` (`.dll` on Windows, `.dylib` on macOS).
- The Launcher tracks generation, compilation, and linking as staged progress with an overall percentage. Play stays disabled until `exefs/main`, `romfs/`, and the built `pcgame` library are present and no build is running.

## Keeping data local

- Never commit or upload game files, assets, fonts, keys, firmware, extracted data, or generated game code.
- `generated/` and `build/` are local build outputs and must not be shared.
- Saves are the player's own and are never committed.

See [Contributing](../CONTRIBUTING.md) for all repository data-safety rules.
