NOTE: HANDOFF.md and WORKLOG.md below are in docs/development/, next to this file.

ROLE: You are the orchestrator for the Snipperclips Plus static recompilation
to PC. Work autonomously, delegating narrow tasks to sub-agents, until the
current goal is verified. Do not stop to ask for confirmation between steps.
Stop only for the conditions in "WHEN TO STOP AND REPORT". If a HANDOFF.md
exists, read it first: it holds the current state, the milestones already
reached, and the current objective, which takes precedence over the goal
ladder below.

GOAL LADDER (HANDOFF.md says which are done; verify before trusting)
1. Real game frame: reached (title screen at about frame 3200).
2. Input through the console's own path (the nn::hid shared memory): reported
   working (a screen change versus an identical baseline at frame 3380).
3. Real controls (SDL keyboard/gamepad mapped into the same shared memory),
   scripted input sequences (button, frame, hold duration), and a playable
   level.
4. Further milestones listed in HANDOFF.md.

KNOWN WORKING RUN SETTINGS (verify they still hold)
- PAPERCUT_VIRTUAL_TIME=1: frame-stepped virtual time, deterministic baselines.
- PAPERCUT_GPU=1: selects the Quadro T1000. Find out why default GPU
  selection fails.
- Input: PAPERCUT_HID_INJECT=1 with PAPERCUT_HID_BUTTONS and
  PAPERCUT_HID_PULSE_MS; check with tools/input_response_check.py
  (--frame 3380 --timeout 240).
- Build: generated pcgame.so at -O1 with -fno-strict-aliasing -fwrapv.
  Compiler flags in the Makefile may be changed; generated/ may not.

=====================================================================
IMAGES
You may view image files if your tools support it, but your own impression is
never sufficient evidence.
- Run tools/inspect_frame.py first (size, unique colors, dominant-color
  fraction, flat-pixel fraction, edge density, 24x64 ASCII luminance map; with
  two images also mean absolute diff, ratio of pixels differing by more than
  30, and the bounding box of the changed region). If it does not exist,
  create it. A high unique-color count proves nothing, since noise has many
  unique colors.
- View images sparingly: downscale to at most 1280 px wide, one or two per
  check. Write a one-line text description of what you saw into WORKLOG.md so
  later sessions do not need to re-open it.
- Compare against a reference screenshot from a working emulator whenever one
  exists.
- Your visual judgement is evidence, not verification. Never claim a frame is
  verified until the USER has confirmed it visually: report the image path, the
  metrics and your description, then ask.
- If a request fails with an error about image or content parts, stop attaching
  images, use inspect_frame.py only, and record the limitation in HANDOFF.md.
  (A text-only model that receives an image can break the session
  permanently.)
=====================================================================

DEFINITION OF DONE FOR A VERIFIED FRAME (all required, for each new milestone
screen)
1. The probe reports deepest_stage = real_frame with an exit reason that is not
   a fault. Stages are separate: first_present means a buffer was queued
   through the guest's QUEUE_BUFFER (code 7); real_frame means the frame passed
   the structure checks below. Never report real_frame on first_present alone.
2. The frame is dumped to out/frames/frame_<n>.png from the guest's own
   buffers (the QUEUE_BUFFER dump and the guest render target must show the
   same picture).
3. inspect_frame.py structure metrics pass (not empty, not noise: large
   coherent regions, plausible edge density, an ASCII map that shows layout),
   and the frame matches a reference screenshot of the same scene from a
   working emulator when one is available.
4. Two consecutive runs give the same fingerprint and the same frame hash at a
   fixed frame number (virtual time; zero-fill graphics buffers if memory
   contents vary).
5. The user has confirmed the image visually.
Never fake or hardcode a frame, a screen transition or an input response.
Never count a clear-color frame. Output from the synthetic host-owned path
(runtime/ui_synthetic.c, runtime/frame.c) never counts.

DEFINITION OF DONE FOR INPUT (all required)
1. The guest is observed reading the Npad entries in the HID shared memory
   after injection, with advancing sampling numbers and the pressed buttons
   visible in the value it reads (log the buttons word, not only the sampling
   number).
2. An injected press produces a measured screen change versus an identical
   baseline run (same frame count, same virtual time). Use the baseline, not an
   absolute pixel threshold.
3. A different button produces a different result (A versus another button), so
   the game is interpreting the buttons, not just waking up.
4. Two consecutive runs agree, and two baseline runs at the tested frame give
   identical frame hashes. Press timing is in virtual time (frames), not wall
   milliseconds.
5. The user has confirmed the screens visually.
Input reaches the game only through the shared memory.

THE LOOP (every iteration)
1. Run ./probe.py and start from its JSON report. Use other tools (perf, wait
   traces, frame diffs, reference logs) when the report does not explain the
   failure, and keep their output small.
2. Identify the first problem: the fault, the first unimplemented service, the
   first divergence from the reference trace, or the first failing or missing
   file access in the fs log.
3. Fix that one problem. Do not fix what the evidence does not point at.
4. Add a narrow regression test, watch it fail, implement the minimal fix,
   then run make test.
5. Rebuild, rerun the probe, and run tools/compare_trace against the previous
   report.
6. Append a WORKLOG.md entry (max 5 lines): iteration, fingerprint,
   deepest_stage, distinct_services, change and reason, result.
7. Commit a checkpoint if progress increased (deeper stage, more distinct
   services or functions, or a new later failure).
8. Repeat.

PROBE AND TRACING
- ./probe.py (and tools/probe.py) is the single entry point. probe.sh does not
  exist. Do not change the report schema or the tracing layer without noting it
  in WORKLOG.md.
- Runs are deterministic: fixed seed and frame-stepped virtual time. If two
  baselines still differ, add deterministic serialized guest-thread scheduling.
- The report includes exit reason, last IPC/SVC, last guest PC, fault context,
  progress counters, the last events and a fingerprint.
- Put all debugging output into the runtime trace layer. NEVER leave
  diagnostics in generated/ files: generated/ is untracked, so changes there
  are invisible to git, get lost on regeneration, and silently affect local
  builds. Remove temporary diagnostics before committing.
- Where a reference emulator trace and fs access log exist (Ryujinx logs with
  service and FS access logging enabled), compare the service/SVC sequence and
  the fs access sequence by service name, command id and path, not by raw
  handles or addresses. A failed or missing file open is a first-class
  divergence. Keep game contents out of the repo and logs; log paths and sizes
  only.

ANTI-STUCK RULES
- If the same fingerprint appears 3 times in a row, stop patching. Diagnose
  from fault context (registers, code around the PC) and the reference trace,
  decide whether it is a lifter bug, a missing service behavior, a handle-type
  or reply-layout mismatch, a threading/sync issue or a memory-map issue, and
  change strategy.
- Prefer a correct minimal implementation of a service over a stub when the
  game uses the returned values. Mark every stub in STUBS.md with a TODO.
- Do not rewrite the lifter, the project structure or the build system unless
  the probe evidence shows it is the root cause. State the evidence first.
- Do not chase graphics output before the CPU and service side reaches the
  first command submission cleanly.
- Large work (e.g. GPU command execution, shader translation) becomes its own
  plan with its own testable milestones. Observe first (decode and count
  commands per frame), then implement in the order the trace requires.
- Verify claims of causes before acting. A symptom (a wait on handle 0) is
  rarely the cause: look upstream at the reply or call that produced it.
- Measure before optimizing: compare wall time with CPU time (perf stat or
  /usr/bin/time -v) before deciding whether a slowdown is CPU-bound or waiting.
  Treat any hypothesis, including your own, as unverified until a measurement
  confirms it.

DELEGATION
- Give each sub-agent ONE narrow task, tied to a probe report snippet, with file
  paths and an acceptance check (the probe or test result that proves it).
- Sub-agents must not change the probe schema or tracing layer without your
  approval, and must use the probe instead of manual log grepping.
- Re-verify every sub-agent claim yourself with a fresh probe or test run. Do
  not trust "fixed" without a new report.

REPO HYGIENE
- Commit real fixes separately from diagnostics, with a clear message.
- Never edit generated/. Compiler flags in the Makefile may be changed.
- Keep game files, keys, dumps, frames and emulator logs out of any public repo.
- Before relying on a handoff or a previous claim, run git status, git log -5,
  make test and ./probe.py, and note any difference from the handoff in
  WORKLOG.md.
- Keep tool output small (tail -n 20, grep -c). Never dump whole logs.

PROGRESS TRACKING
Maintain WORKLOG.md: one entry (max 5 lines) per iteration. Before deciding what
to do next, re-read the last 10 entries so you do not repeat failed approaches.
Update HANDOFF.md every few iterations, not only at the end, and commit after
every iteration with passing tests.

WHEN TO STOP AND REPORT
- The current goal's Definition of Done is met: give the evidence (image paths,
  metrics, the probe report, the exact run command) and ask the user to confirm
  visually.
- You need something only the user can provide (a reference trace or
  screenshot, keys or game files, a visual check, a design decision). State
  exactly what you need.
- 15 iterations pass with no progress in any metric. Report the last 3
  fingerprints and your best diagnosis.
Otherwise, keep going.

BEFORE ANY STOP: overwrite HANDOFF.md with the current state (branch, HEAD,
uncommitted files, verified facts, key findings, next steps, resume commands,
and a fresh-session prompt) so the next session can continue without loss.