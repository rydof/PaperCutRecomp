# Game files

[Back to the README](../README.md)

Paper Cut needs your own copy of *Snipperclips*, dumped from your own Nintendo Switch
and extracted. It does not provide the game, keys, firmware, or dumping and decryption
tools.

## What you need

An extracted game folder containing `exefs/` and `romfs/`:

```
extracted/
├── exefs/
│   ├── main
│   ├── main.npdm
│   ├── sdk
│   ├── subsdk0
│   ├── subsdk1
│   ├── subsdk2
│   ├── subsdk3
│   └── subsdk4
└── romfs/
    └── Data/
        ├── globalgamemanagers
        ├── globalgamemanagers.assets
        ├── level0 … level113
        ├── resources.assets
        ├── sharedassets*.assets
        ├── Managed/
        │   ├── Metadata/global-metadata.dat
        │   └── Resources/
        └── StreamingAssets/
```

The base game and the 1.1.0 update have different module build ids. The app checks the
build id of every module against the generated library and refuses a mismatch, so a
library built from one version is never loaded with another.

## Supported versions

| Version | Title ID | `main` build id | Status |
|---|---|---|---|
| 1.0.0 (base) | `01008E20047DC000` | `93a98177f8bc854f` | first target |
| 1.1.0 (update) | `01008E20047DC800` | to be measured | later target |

The update is applied to the base dump in the usual way before extraction. Do not mix
files from two versions.

## Pointing the app at the files

By default the app reads `extracted/` next to it (in the data root). To use another
folder, pass it as the first argument:

```
./build/papercut /path/to/extracted
```

or set `PAPERCUT_ROOT`:

```
PAPERCUT_ROOT=/path/to/extracted ./build/papercut
```

## Checking the files

`--probe` prints the version, the seven module bases and sizes, and the library id
without starting the guest:

```
./build/papercut --probe
```

A missing module, a wrong build id or a layout outside the module area is reported
before anything is loaded.

## Building the game code

The generated C is made from your files, on your machine:

```
make gen
```

It writes `generated/` (ignored by git) and `layout.txt`/`layout.c`. Then `make -j8`
builds `pcgame` and the app.

## What is never copied or shared

- The game files stay where they are; the runtime reads them in place.
- `generated/` and `build/` are ignored and must not be committed or uploaded.
- Saves are the player's own; they are never committed.

## The 1.1.0 update

The update is a second version target. When it is measured, this page and
[Status](STATUS.md) will list its build ids and any layout difference. Until then, use
the base game.
