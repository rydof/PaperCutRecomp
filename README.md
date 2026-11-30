# Paper Cut Recomp

**A Snipperclips recompilation project, currently at the synthetic bring-up stage.**
Paper Cut is exploring a native Linux-first recompile of *Snipperclips – Cut it out,
together!* / *Snipperclips Plus* (Nintendo Switch, Unity 5.5 IL2CPP). The goal is to
translate the game's own code into a local native library and build the host support it
expects.

> [!NOTE]
> **Prototype, not a playable port.** This checkout has NSO parsing, layout and import
> tools, a narrow lift/generation scaffold, and small runtime primitives covered by
> synthetic tests. It has now captured a first verified real game frame (1920x1080)
> via `PAPERCUT_RT_SHOT`, but it is not yet interactive or playable. See the
> [evidence log](docs/STATUS.md#evidence-log) for what has actually been checked.

> [!IMPORTANT]
> **No game files are included.** The game must come from your own legally obtained copy.
> This project does not provide game files, keys, firmware, dumping/decryption tools, or
> instructions for obtaining them. Game code is generated locally from files you supply;
> generated game code and builds must not be shared.

## On the workbench

![Overall milestone progress](docs/media/progress/overall.svg)

The bar tracks completion of the milestone evidence in [Status](docs/STATUS.md), not the
amount of code in the repository. Synthetic tests prove individual pieces in isolation;
they do not count as a full game generation or boot. A first verified real game frame
has now been captured against local game files; interactive play is not yet verified.

## What Paper Cut is building

Snipperclips runs Unity 5.5 with IL2CPP in its Switch executable. The project is working
toward a toolchain that reads the executable modules, assigns their guest addresses,
translates AArch64 code to C, and links that generated code to a small host runtime.
The runtime will eventually supply the OS services and NVN-to-Vulkan path the game
expects. This is a staged engineering effort, not a reimplementation of Unity.

Today, the parser, layout, and import tools have synthetic coverage. The lifter and
generator handle only a small scaffold-sized slice; they do not recompile all modules.
Runtime dispatch, relocation, kernel handles, and IPC validation have synthetic tests,
but there is no complete guest loader or service layer yet.

## Try the current checks

These commands exercise the repository's synthetic development scaffold:

```sh
make test
make probe
make runtime-objs
```

`make probe` prints fixed layout-only diagnostics. `make gen` currently writes layout
metadata from `extracted/exefs`; it is not yet a full game-code generator. No release or
playable build is available. See [Linux build notes](docs/linux.md) and
[Windows build notes](docs/BUILD-windows.md) for the maintained development targets.

## Help with the bring-up

Read [CONTRIBUTING.md](CONTRIBUTING.md), then check [Status](docs/STATUS.md) for the
current evidence and the next useful step. Synthetic fixtures are used for tests; never
commit or attach Nintendo files, extracted data, generated game code, assets, keys,
firmware, or saves. Development is AI-assisted under human direction and review; see the
contribution guide for details.

## Credits and copyright

The original [Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp) by
Revivedx inspired the project's interest in static recompilation. Paper Cut's target
analysis, Snipperclips-specific bring-up, tests, and runtime work are developed for this
project. See [third-party credits](docs/third-party.md) for references and license notes.

*Snipperclips* is © Nintendo / SFB Games. Paper Cut Recomp is an unaffiliated fan
project, not endorsed by Nintendo. The [MIT License](LICENSE) covers Paper Cut's own
code only; it grants no rights to Nintendo's game or assets. Follow the laws where you
live. Piracy is not supported.
