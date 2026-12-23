# Contributing

Bug reports, testing on different hardware, and code contributions are all welcome. This project is developed largely with AI assistance under human direction. Contributions are judged by whether they work, are tested, and follow the rules below, however they were written.

## No Nintendo files

Nothing owned by Nintendo may be committed or attached to an issue or pull request. This includes:

- the game in any form, keys, and firmware;
- extracted files (`extracted/`), generated code (`generated/`), and builds that contain it;
- game assets of any kind, such as textures, models, shaders, music, text, fonts, or level files, even a single file for testing;
- disassembly or decompilation output, and code, headers, or documentation copied from decompilation projects;
- links to any of the above, and instructions for dumping or decrypting them.

Pull requests that include such files are closed. Screenshots, short clips, and your own save files are fine in bug reports, but saves must not be committed.

## Reporting bugs

Read the [FAQ](docs/FAQ.md) and the known issues in [Status](docs/STATUS.md) first. Then open a GitHub issue with:

- your operating system, CPU, GPU, and GPU driver version;
- the release version or commit;
- your render scale, upscaler, and window size;
- what you did, what you expected, and what happened, with a screenshot for visual problems;
- the log, or the JSON report from `probe.py` for startup problems.

## Submitting changes

- Base your work on the `test` branch and open pull requests against it. `main` moves only for releases.
- Keep each pull request to one change.
- Add a regression test for each bug fix.
- State what you tested: the build, the test suites, and any live run.
- Fix the generator, the site table, or the patches rather than editing `generated/`.
- Maintainers merge pull requests; do not push to `main` or `test` directly.

Build instructions: [Linux](docs/linux.md), [Windows](docs/BUILD-windows.md), [macOS](docs/macos.md). Before you submit, run:

```sh
make -j$(nproc) papercut
./scripts/run_tests.sh
python3 tools/status_bars.py --check
```

`make gen` and `make pcgame` need your own `extracted/exefs` folder.

## Code and documentation

- Follow the indentation, naming, and error handling of the surrounding code.
- Preserve unrelated edits and the user's game files, settings, and saves.
- Keep machine-specific paths and secrets out of commits.
- When adapting third-party code, check its license, keep its notices, and credit it in [Third-party code](docs/third-party.md).
- When behavior changes, update the matching documents: [Status](docs/STATUS.md), [Changelog](CHANGELOG.md), [Stubs](STUBS.md), and [Bugs and gaps](tests/BUGS_AND_GAPS.md). After changing a percentage in Status, run `python3 tools/status_bars.py`.

## Copyright

*Snipperclips* is © Nintendo / SFB Games. Paper Cut Recomp is an unaffiliated fan project. Piracy is not supported. The legality of extracting a game you own varies by country; follow your local law.
