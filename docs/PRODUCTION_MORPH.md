# Production Morph

Create a numeric linked knob or slider in Macro Strip with up to four
followers. Open **Tools → Timeline Production Morph**, choose that
control, a destination position (0–100%), duration (250–30000 ms), and
Linear, Ease in, Ease out, or Ease in/out. Select Morph. Reopening the
Tools action while running stops the transition and leaves current
values intact. Opening or canceling the idle dialog performs no writes.

The chosen linked mapping defines the endpoint for every lane; actual
current readbacks define each start independently. One monotonic GUI
clock samples all ramps at 80 ms intervals, with final quantized
endpoint and unchanged-value suppression using the existing numeric
parameter writer. No new provider API or saved parameter format.

Before any sample all destinations must retain their exact live schemas
and previous readbacks, and the selected control record must remain
unchanged. Missing or edited targets, manual changes, Studio Mode,
collection changes, active Timeline playback/recording or armed Crowd
Conductor stop/refuse the morph. Existing control selection and duplicate
ID checks are shared with Crowd Conductor. Native writes are sequential,
not transactional; failure during a sample can leave some lanes at their
new value. Abort does not undo successfully applied values.

This is a session-only operator action, not a stored A/B snapshot
library or scheduled multi-lane cue. The common GUI control clock is not
frame-locked or sample-accurate. Providers still own smoothing and
application to the render/audio path. Headless automation can change
parameters independently; readback fences stop the morph on detected
external edits. No resource-heavy shader swap, browser geometry or
overlay morph is implemented in this slice.

## Verification

Native OBS32 fixture in tests/native/run-linked-macro-companions.sh loads
real HyperDSP Stereo, HyperShader Ripple Glass and Framerot filters,
drives the actual Tools dialog, intentionally diverges one follower
before the morph, verifies intermediate values, endpoints, processed
audio response, external/manual abort, lost target abort, recovery and
explicit operator stop. Original linked mapping regression retained.
24/24 on built, staged and installed modules. Installed codec worker
247/247 frames completed with zero dropped/errors in this fixture.
Crowd Conductor and Chatterino scoped bridge regression 28/28 on staged
module. Strict CTest 5/5, including 151 Qt/libobs cases, no skips.
First native RED lacked the menu. First GREEN passed all new assertions
but left the dial in an unexpected state for legacy rename/detach checks;
fixture now restores the initial endpoint before the legacy checks.
A test wrapper quoting mistake was also fixed. Software OpenGL; no
hardware throughput or exhaustive provider/schema qualification.

## Browser layer and shared progress

The optional Browser layer selection addresses a single OBS Browser
Source by UUID, with a fixed destination opacity. The existing
obs-browser javascript_event procedure delivers only the fixed
synapseProductionMorphV1 event to the selected source. No new network
listener. The shared native morph_progress_v1.hpp observation publishes
running/completed/aborted state and original timestamp, raw and eased
progress, session and duration; 750 ms freshness, no action authority.
Overlay Kit's top-level page or stage applies opacity from current
presentation, ignores stale or invalid samples and holds on abort.
Existing HTML must be re-exported, or hosted assets updated. Browser
delivery is not acknowledged; opacity is session-local, not persisted
across reloads. No frame-locked guarantee or geometry morph yet.

Actual OBS32/CEF portable wall qualification 35/35, staged and
installed. Selected browser alpha 255 to 185 to 102, unrelated
browser 255 throughout; abort holds. Installed codec 251/251, no
drops/errors. Overlay Kit 1167 tests/237 files and build passed.
