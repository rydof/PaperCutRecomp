# Contributing to Paper Cut Recomp

Thanks for wanting to help! Bug reports, testing on different hardware and code
contributions are all welcome.

> [!NOTE]
> This project is developed mostly with AI (see the README). Contributions written by
> hand, with AI assistance or anything in between are equally welcome — what matters is
> that a change works, is tested, and follows the rules below.

## The one hard rule: no Nintendo files

Nothing owned by Nintendo may ever be committed or attached to an issue or pull request:

- no copies of the game in any form, no keys, no firmware;
- no extracted game files (`extracted/`), no generated code (`generated/`), no fonts;
- no game assets of any kind: textures, models, shaders, music, text, level files —
  also not "just one file for testing";
- no links to any of these, and no instructions for dumping or decrypting them;
- no code, headers or documentation copied from decompilation projects. Paper Cut's
  code is written from what we find in our own copy of the game, and the game's code is
  only ever recompiled on the player's machine.

Pull requests that include Nintendo files can't be merged and will be closed.
Screenshots and short clips of the game in bug reports are fine, and so are your own
save files, zipped and attached to the issue — but not committed.

## Which branch to work on

- **`test`** is where development happens. It has every change that is implemented and
  being tested, ahead of the latest release.
- **`main`** only moves for a release.
- **Base your work on `test` and open pull requests against `test`.**

Before you start, read [Status](docs/STATUS.md): it says what is done, in progress and
planned.

## Read the FAQ before opening an issue

The [FAQ](docs/FAQ.md) answers the common questions and lists the known blockers. An
issue about something it already covers is closed right away, with a comment that says
why and links the entry.

## Reporting bugs

Open a GitHub issue with:

- your platform (Windows / Linux), hardware (CPU, GPU) and window size;
- the Paper Cut commit you built and your platform/toolchain;
- the exact command, output, and expected result;
- for current scaffold issues, include `make probe` output (it is layout-only and does
  not read or validate your game files);
- for future live-boot reports, include the full log and the last `[hle]`, `[kernel]`,
  `[nvn]` or guest-fault lines.

Do **not** attach game files, keys, generated code or a decrypted NSP.

## Building

See [Linux](docs/linux.md) and [Windows](docs/BUILD-windows.md). Current scaffold checks:

```
make test
make runtime-objs
make probe
python3 tools/status_bars.py --check
```

`make probe` prints fixed layout-only diagnostics. `make gen` needs your own
`extracted/exefs` and currently writes layout metadata only; it does not yet recompile the
game modules or produce a playable app.

## Pull requests

- Keep each pull request to one change.
- Say what you tested: build, `--probe`, and how far the boot got before and after.
- Update [Status](docs/STATUS.md) when a milestone or a part's evidence changes.
- Don't edit `generated/`; fix the generator, the site table or the patches instead.
- Don't push to `main` or `test`; maintainers integrate pull requests.

## Code and data rules

- Never commit or upload Nintendo files, keys, firmware, game assets, extracted files,
  generated game code, disassembly or decompilation output.
- Preserve unrelated edits and the user's local game files, settings and saves.
- Follow the nearest function's indentation, naming and error handling.
- Keep machine-specific paths and secrets out of commits.
- When adapting an upstream component, verify its license, retain copyright/license
  notices, and add a specific attribution in `docs/third-party.md`. Do not describe a
  codebase as copied or inherited unless that code is actually present.
- For player-facing text, keep the docs and the status page in step.

## Copyright

*Snipperclips* is © Nintendo / SFB Games. This is an unaffiliated fan project. Piracy is
not supported in any way. Follow the copyright laws of your country; dumping a game you
own for personal use is legal in some countries and not in others.
