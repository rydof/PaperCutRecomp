# Paper Cut identity and progress design

**Status:** proposed for review
**Intent:** Make Paper Cut feel like its own project while preserving the useful idea of readable, evidence-backed progress bars.

## Goals

- Give the README and project-facing docs a distinct Paper Cut voice and visual identity: a restrained paper-workbench / field-notes feel, not a replica of another project's layout.
- Keep progress visible, legible, and tied to evidence in `docs/STATUS.md`.
- Make the README accurately distinguish implemented synthetic tooling from unverified live-game milestones.
- Remove the extra external implementation-reference credit and link; retain a concise credit to the original Savage Wind Recomp as inspiration, and preserve Paper Cut's own repository and author credits.

## Non-goals

- Change runtime behavior, milestone criteria, or actual evidence to make progress appear further along.
- Add game imagery, Nintendo assets, or a new visual dependency.
- Remove legitimate third-party license and attribution details for components actually integrated.

## Approaches considered

1. **Scrapbook/craft:** expressive torn-paper and cutout decoration; rejected because it risks becoming too playful and leaning on the game's art identity.
2. **Paper workbench / field notes (selected):** warm paper tones, ink-dark text, one restrained accent, and measured progress marks. It nods to the project name while remaining technical and readable.
3. **Plain engineering docs:** neutral and safe, but would not distinguish Paper Cut enough.

## Design

- Reorder the README around the project's own reader journey: current state and evidence, what Paper Cut is, how the recompilation works, prerequisites/build, and contributing. Use direct, project-specific wording rather than a template-like overview.
- Keep the existing weighted progress concept, but use a bespoke high-contrast SVG treatment with a light paper-colored track, dark ink, and a single accent. Generate bars and summaries from the status source, and make `--check` verify that generated output matches it.
- Keep status claims anchored to tested facts: synthetic tests/builds are not a real game boot; the current live-game blocker remains the absence of extracted files in this checkout.
- Update relevant public docs and project notes for consistent terminology and current status. Remove personal-repository/branch mentions and links throughout tracked project text; preserve only the original project's inspiration credit.

## Constraints and open implementation choices

- Preserve the branch's existing code and user work; make documentation and progress-rendering changes only.
- Follow `CONTRIBUTING.md`, preserve data-safety rules, and run documentation checks plus progress-bar tests.
- The implementer may choose exact accent colors, bar geometry, README wording, and the simplest reliable parser, provided the goals above are met.
