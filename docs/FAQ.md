# Questions from the workbench

[Back to the README](../README.md)

## Project state

### What is Paper Cut Recomp?

A research-and-development project for statically recompiling *Snipperclips* into a
native application. The repository currently contains synthetic parser/layout tests,
a narrow lifter/generator scaffold, and a few runtime primitives. It is not an emulator
or a playable PC port.

### Can I play it now?

No. The project has not generated the complete game library or booted Snipperclips. The
[Status page](STATUS.md) separates synthetic test results from target-file measurements
and live-game milestones.

### What is being built first?

A repeatable, version-aware path from executable modules to locally generated native
code, with each subsystem tested on synthetic fixtures before it is exercised against
the game. Later steps depend on evidence from real generation and boot logs.

### Why the name “Paper Cut”?

It nods to the paper-craft theme of Snipperclips while giving the project its own name.

## Game files and safety

### Which version is the first target?

The base game, title id `01008E20047DC000`, main build id `93a98177f8bc854f`. The 1.1.0
update is a future target, not a verified build.

### What files does the toolchain expect?

The planned input is an extracted game folder with `exefs/` and `romfs/` side by side.
No current full-generation workflow has been verified against those files.

### Where do I get game files?

Use only a copy you are legally entitled to use. This project does not provide game
files, keys, firmware, dumping/decryption tools, or instructions for obtaining them.

### Can I use a downloaded NSP?

Paper Cut does not provide or support pirated copies. Follow the laws where you live.

### What must never be shared?

Do not commit or attach game files, assets, fonts, keys, firmware, extracted data,
generated game code, or saves. The data-safety rules are in
[CONTRIBUTING.md](../CONTRIBUTING.md).

## Building and helping

### What can I run today?

From the repository root, `make test` runs synthetic subsystem tests, `make probe` builds
the diagnostic scaffold, and `make runtime-objs` compiles the small runtime objects.
`make gen` currently emits layout metadata only; it is not a game-code generator.

### Why does `--probe` not start the game?

It is a layout-only diagnostic. The complete generated-library loader, guest entry path,
service layer, and renderer have not been implemented. A service blocker can only be
reported after a real boot reaches one.

### What hardware is required?

There is no playable build to run yet. Linux with Vulkan is the primary development
target; Windows is kept compiling. See the [build notes](linux.md) and
[Windows instructions](BUILD-windows.md) for the current toolchain setup.

### How can I help?

Read [CONTRIBUTING.md](../CONTRIBUTING.md), run the synthetic tests, or improve a
subsystem with synthetic fixtures. Once a real boot is possible, its first named blocker
will guide service work.

### Why are there no screenshots?

No game frame has been rendered by Paper Cut. Synthetic test output is not a game
screenshot.

## Copyright

*Snipperclips* is © Nintendo / SFB Games. Paper Cut is an unaffiliated fan project. It
does not distribute Nintendo code or assets. The legality of private game extraction
varies by location; follow local law. Piracy is not supported.
