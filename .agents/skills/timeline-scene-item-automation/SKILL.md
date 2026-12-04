---
name: timeline-scene-item-automation
description: Use for Timeline or Macro Strip scene-item transform parameters, placement identity, grouped updates, transform ramps, preset morphing, and stale-target failures. Not for source-wide filter settings, external action discovery, or UI-only styling.
---

# Timeline scene-item automation

Work from the repository root. Read AGENTS.md, the relevant sections of docs/ARCHITECTURE.md and the current test contracts before editing.

1. Resolve an exact placement through src/scene-item-target.h: owning scene/group identity plus scene-item ID, not display name or source UUID alone. A source may occur more than once. Use the existing withExact scope; hold acquired owner/item references for the entire callback and release on normal return and exception. Reject deleted or mismatched placements.
2. Reuse src/macro-parameter.cpp and src/macro-serialization.cpp for transform targets, property specs, serialization and existing eased cue execution. Do not add a parallel animation scheduler or mutate the source transform globally. Respect OBS version-specific coordinate precision (ordinary OBS 32.2 scene placements snap to half pixels); test readback, not invented subpixel precision.
3. For paired XY or future preset morphs, validate all proposed values before mutation; read the live transform once and preserve unrelated fields. Write a single info update where possible. For mixed info/crop operations, respect OBS deferred-update ownership; do not describe this as cross-thread atomic. Define easing, interruption and stale target handling before implementing additional fields.
4. Add real-libobs regressions in tests/main_test.cpp for duplicate placements, nested groups, deleted targets, invalid pair/no partial mutation, unrelated-field preservation, save/load and actual cue progress. Retain the exceptional callback regression testExactSceneItemCallbackReleasesOwnerOnException and testSceneItemTransformParameters.
5. Use docs/RELEASE_CHECKLIST.md for the matching SDK, build and strict isolated test invocation: TIMELINE_REQUIRE_OBS_RUNTIME=1 QT_QPA_PLATFORM=xcb LIBGL_ALWAYS_SOFTWARE=1 xvfb-run -a ctest --test-dir build_x86_64 --output-on-failure (for the documented Linux OBS32 build). Never count runtime skips as passes. Exercise the changed native editor/playback path if making a UI claim.

Done: the exact placement changes through real Timeline execution without reference leaks or collateral changes; report untested host/UI/platform boundaries. Complete preset morphing and responsive layout automation only when implemented and verified, not merely because scalar ramps exist.

For provenance and designed behavioral cases see SOURCES.md and EVALS.md.
