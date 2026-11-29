# FAQ

[Back to the README](../README.md)

## The basics

### What is Paper Cut Recomp?

A native PC port of *Snipperclips* made by static recompilation: the game's own Switch
code is translated to C on your machine and run by a small host runtime. It is not an
emulator and does not include the game.

### Is it playable?

Not yet. It is a bring-up. The current goal is to lift every game module, load it, and
boot as far as the Horizon service layer allows. [Status](STATUS.md) says exactly how
far that is, with evidence.

### Why "Paper Cut"?

The project is named after the game's paper-cut theme, to keep the repository name
distinct from the game's trademark while the docs say plainly what it recompiles.

### Is this the same as Savage Wind Recomp?

No. Savage Wind recompiles *Breath of the Wild*; Paper Cut is an independent
*Snipperclips* project. The original [Savage Wind Recomp](https://github.com/Revivedx/SavageWindRecomp)
inspired the approach, and [rydof's fork](https://github.com/rydof/SavageWindRecomp)
is an implementation reference. Paper Cut may adapt individual generic components
where they fit, with their licenses and attribution preserved, but it is not a renamed
copy of either repository.

## Game files

### Which version of the game do I need?

The base game, `01008E20047DC000`, main build `93a98177f8bc854f`, is the first target.
The 1.1.0 update (`01008E20047DC800`) will be added as a second version after the base
dump reaches a stable milestone.

### What do the game files need to look like?

An extracted game folder with `exefs/` and `romfs/` side by side:

```
extracted/
├── exefs/
│   ├── main
│   ├── main.npdm
│   ├── sdk
│   └── subsdk0 … subsdk4
└── romfs/
    └── Data/
        ├── globalgamemanagers
        ├── level0 …
        └── Managed/
```

### Where do I get the game files?

From your own legally obtained copy of the game, dumped and extracted with tools of
your choice. This project does not provide game files, keys, firmware, dumping or
decryption tools, or instructions for obtaining them.

### Can I use a downloaded NSP?

No. Piracy is not supported. Use your own dump.

### Does the repository contain any game files or assets?

No. Not in the working tree, not in git history. `extracted/`, `generated/`, `build/`,
`cache/` and `save/` are ignored.

## Running it

### Why does it stop at a blocker?

Because the host runtime has not implemented the service, syscall or NVN call the game
asked for next. That is the expected result of a bring-up. The log names the blocker;
[Status](STATUS.md) tracks which one is current.

### What hardware do I need?

Linux or Windows on x86-64, a Vulkan 1.3 GPU, and enough RAM for the generated code
build. The reference machine is Linux x86-64 with Vulkan.

### How long does the build take?

Generation and compilation scale with the seven modules; the first full build is
expected to take tens of minutes. The game library is built once and reused until the
game files, generator or flags change.

### Can I use mods?

Not yet. Mods are out of scope until the game boots and runs.

### Will it support the 1.1.0 update?

Yes, as a second version target. The layout and build ids are version-checked, so a
library built for one version is never loaded for another.

### Why is there no screenshot?

Because there is no rendered frame yet, and the project does not ship Nintendo
screenshots. When a frame is presented, a screenshot may be added with a clear copyright
note.

## Helping

### How can I help?

Build it, run `--probe`, try to boot, and report the exact log. If you write code, read
[CONTRIBUTING.md](../CONTRIBUTING.md) first. The most useful contributions right now
are service implementations backed by a log that shows the blocker before and after.

### I found a bug. What do I attach?

Your platform, the commit, the build id from `papercut --probe`, and `papercut.log`.
Do not attach game files, keys or generated code.

### Is this legal?

Static recompilation for personal use is in a grey area that varies by country. This
project does not distribute Nintendo code or assets; you supply your own dump and
follow your local law. It is not affiliated with Nintendo or SFB Games.
