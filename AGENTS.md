Paper Cut Recomp

Read CONTRIBUTING.md before making changes.

━━ Project map

Paper Cut statically recompiles Switch Snipperclips (Unity 5.5 IL2CPP) into a locally
generated pcgame library loaded by the host runtime. Linux/Vulkan is the maintained
target; Windows is kept compiling, macOS is not a target.

• tools/: NSO loading, module layout, code generation, instruction lifting, imports
  reporting, and guest patches.
• runtime/: host OS replacement, HLE, Horizon services, NVN→Vulkan, platform code.
• runtime/nvn/: graphics objects, Maxwell shader translation, and Vulkan rendering.
• tools/test_*, tests/, and Makefile test-* targets: subsystem tests.
• docs/STATUS.md: the single source of truth for progress. docs/architecture.md: the
  pipeline. docs/PAPERCUT-RECOMP.md: debugging details.

━━ Code and data rules

• Never commit or upload Nintendo files, keys, firmware, game assets/fonts, extracted
  files, generated game code, or disassembly/decompilation output. Never commit saves;
  players may attach their own to issues. Do not copy from decompilation projects. Use
  synthetic test fixtures.

• Preserve unrelated edits and the user's local game files, settings, and saves. If
  unsure whether an operation could overwrite, delete, or expose game data, keys, or
  extracted files, stop and ask before proceeding. Keep machine-specific paths and
  secrets out of commits.

• Follow the nearest function's indentation, naming, and error handling.

• Keep changes focused; fix generator/patch sources rather than editing generated/.

• When adapting upstream code, verify its license, preserve its copyright/license
  notices, and record the actual component in docs/third-party.md. Do not imply code is
  present before it has been integrated.

• Add version-aware patterns in tools/game_sites.py and assert replaced instructions in
  tools/patches.py. Primary target: Snipperclips 1.0.0, main build 93a98177f8bc854f.

• Preserve guest FP/SIMD semantics and calling conventions. Do not change optimization
  or floating-point flags incidentally.

• Reset per-boot state with RT_ON_RESET (runtime/hle.h); do not retain guest pointers
  across reboots.

• Timing fixes must use the appropriate time step. Distinguish game updates, presented
  frames, and generated frames.

• For Vulkan changes, read the synchronization model in runtime/nvn/vulkan/vk.h.
  Deferred destruction is implemented in runtime/nvn/vulkan/textures.c. Use
  vk_defer_image/vk_defer_view for in-flight resources; do not destroy them while
  submissions can reference them.

━━ Build and verify

Use the existing Python environment when available (tools/venv needs lz4, capstone,
and unicorn). From the repository root:

    make -j8             # if OOM-killed, retry with make -j4
    make runtime-objs    # compile runtime/backend/UI objects without linking
    make gen             # regenerate from the user's own extracted files

After generator, lifter, patch, or site changes, regenerate and rebuild before testing
gameplay. Without generated sources, make builds only the app.

Run checks relevant to the change:

    tools/venv/bin/python tools/test_layout.py          # generator/layout
    tools/venv/bin/python tools/imports.py <exefs>      # import/HLE coverage
    python3 tools/status_bars.py                        # progress bars

Record the game version, build id, milestone reached, and observed result. Separate
hypotheses, synthetic checks, builds, and verified boot.

For documentation-only changes, check paths and links, run `git diff --check`, and skip
the build.

━━ Commits and PRs

• Base focused topic branches and PRs on current `test`; `main` is for releases.

• Review the staged diff before publishing. Keep unrelated work out and preserve
  attribution.

• Describe the change and actual validation. Link resolved issues with Fixes #N.

• Keep each PR to one change. For performance or memory changes, include before/after
  numbers. Anything that changes behaviour for every player goes behind an option, off
  by default.

• Opening a PR does not authorize merging it, closing PRs or issues, or publishing a
  release.

━━ Status honesty

A boot that stops at a named blocker is a result; a stub that returns 0 is not a
feature. Update docs/STATUS.md with evidence (log line, probe output, commit) and never
mark playability before a human has played it.
