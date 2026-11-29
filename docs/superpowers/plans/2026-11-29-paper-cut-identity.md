# Paper Cut Identity and Progress Bars Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Give Paper Cut a distinct paper-workbench identity and maintain readable, evidence-driven progress bars without overstating bring-up progress.

**Architecture:** Keep `docs/STATUS.md` as the sole progress source. Extend `tools/status_bars.py` to parse its weighted tables, generate deterministic paper-workbench SVGs, and verify generated files in `--check` mode. Rework the README and align related docs/credits to the current synthetic-only evidence, without changing runtime behavior.

**Tech Stack:** Python 3 standard library, Markdown, deterministic SVG; existing `unittest` test style.

**Spec:** `docs/superpowers/specs/2026-11-29-paper-cut-identity-design.md`

## Global Constraints

- Give the README and project-facing docs a distinct Paper Cut voice and visual identity: a restrained paper-workbench / field-notes feel, not a replica of another project's layout.
- Keep progress visible, legible, and tied to evidence in `docs/STATUS.md`.
- Make the README accurately distinguish implemented synthetic tooling from unverified live-game milestones.
- Remove the extra external implementation-reference credit and link; retain a concise credit to the original Savage Wind Recomp as inspiration, and preserve Paper Cut's own repository and author credits.
- Do not change runtime behavior, milestone criteria, or actual evidence to make progress appear further along.
- Do not add game imagery, Nintendo assets, or a new visual dependency.
- Preserve legitimate third-party license and attribution details for components actually integrated.
- Preserve the branch's existing code and user work; make documentation and progress-rendering changes only.
- Follow `CONTRIBUTING.md`, preserve data-safety rules, and run documentation checks plus progress-bar tests.

## Review Focus

- Malformed or missing status headings/tables must fail clearly instead of silently reporting zero; test parser errors with line context.
- Percentages outside 0–100 or non-positive weights must be rejected; test both invalid values.
- Area shares must be included in the global weighted mean; test unequal area shares and unequal part weights.
- `--check` must detect a missing or stale generated SVG without writing files; test both cases in a temporary directory.
- Documentation edits must remove the extra external implementation-reference link without removing Paper Cut's own repository links, the retained original-project inspiration credit, or the author's copyright notice; verify with targeted repository searches.

---

### Task 1: Evidence-driven progress rendering

**Files:**
- Modify: `tools/status_bars.py`
- Modify: `tools/test_status_bars.py`
- Modify/generated: `docs/media/progress/*.svg`
- Modify: `README.md` (add one stable overall-bar image reference)

**Interfaces:**
- Consumes: Current `docs/STATUS.md` section headings (`### Name (share%)`) and detail rows with an alt percentage, a matching `media/progress/<percentage>.svg` path, and an `xN` weight.
- Produces: `parse_status_progress(text: str) -> tuple[dict[str, int], int, set[int]]`, returning area percentages, overall percentage, and the set of detail percentages; retains `weighted_mean(parts)` and `write_progress_svg(path, progress)`; default CLI generation and `--check` operate against the repository's `docs/STATUS.md` and `docs/media/progress/`.

- [ ] **Step 1: Add failing parser, aggregation, SVG-style, and check-mode tests.** Cover weighted area summaries, stable overall output, invalid/missing table input with a useful error, bounds/weights, deterministic SVG output using a light paper track, ink text, and one accent, and stale/missing output detection with no writes in check mode.
- [ ] **Step 2: Run `python3 -m unittest tools.test_status_bars -v` and confirm the new cases fail for missing behavior.**
- [ ] **Step 3: Implement status parsing and validation.** Parse each heading share and each detail percentage/weight, validate shares sum to 100 and percentages are 0–100 with positive weights, compute each area and the overall weighted percentage using integer floor rounding, and provide line-aware errors for malformed entries.
- [ ] **Step 4: Implement deterministic SVG output and CLI synchronization.** Generate each percentage file referenced by status, plus `overall.svg`; use a warm paper-colored track, dark ink, and a single restrained accent. Make `--check` compare expected bytes and report missing/stale paths without writing or deleting anything. Add a stable `overall.svg` image reference in the README.
- [ ] **Step 5: Run `python3 -m unittest tools.test_status_bars -v`, `python3 tools/status_bars.py`, and `python3 tools/status_bars.py --check`; confirm all tests pass and a second generation leaves files unchanged.**

### Task 2: Distinct project voice and truthful status docs

**Files:**
- Modify: `README.md`
- Modify: `docs/STATUS.md`
- Modify: `docs/FAQ.md`, `docs/third-party.md`, `docs/architecture.md`
- Modify as needed to remove the extra external implementation-reference credit and keep provenance neutral: `docs/linux.md`, `docs/BUILD-windows.md`, `docs/research/2026-11-29-bringup.md`, `docs/superpowers/specs/2026-11-29-papercut-recomp-design.md`, `docs/superpowers/plans/2026-11-29-snipperclips-bringup.md`
- Preserve: `LICENSE` author/copyright text and the original Savage Wind Recomp inspiration credit

**Interfaces:**
- Consumes: Task 1's `overall.svg` asset and current implementation/evidence recorded in the repository.
- Produces: README organized around current state/evidence, Paper Cut's own purpose and recompilation model, build requirements, and contribution; consistent status wording; no extra external implementation-reference attribution/link in tracked project text, while preserving Paper Cut's own repository links and author credits.

- [ ] **Step 1: Rewrite the README in the field-notes voice.** Lead with what Paper Cut is and its current verified state; link the generated overall bar and evidence log; explain the project-specific recompilation pipeline; distinguish synthetic checks from an unverified game boot; then provide build/contribution links. Remove the repeated weighted-area overview format and keep copyright/data-safety guidance.
- [ ] **Step 2: Correct status and architecture wording without changing progress values or milestone criteria.** Replace the obsolete “documentation only/no implementation” claim with the verified synthetic scaffold state; state that no live game boot has been verified in this checkout; clarify that the percentages describe milestone deliverables rather than lines of code; mark the architecture page as target architecture where pieces are not implemented.
- [ ] **Step 3: Align FAQ and technical/credit docs.** Keep one concise inspiration credit to the original Savage Wind Recomp, keep actual code/license attribution rules, remove the extra external implementation-reference link, and replace comparison-based descriptions with Paper Cut-specific descriptions.
- [ ] **Step 4: Search tracked project text for the extra external implementation-reference link, comparison-based wording, stale “docs-only” claims, and unsupported playability claims.** Confirm none remain, while the original inspiration credit, Paper Cut's own links, and `LICENSE` author notice remain.
- [ ] **Step 5: Run `python3 tools/status_bars.py --check`, `python3 -m unittest tools.test_status_bars -v`, and `git diff --check`; check Markdown links touched by the README/doc edits and review the complete diff for unintended changes.**
