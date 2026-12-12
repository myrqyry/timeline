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

The running transition is a session-only operator action; saved A/B looks
are described below. Scheduled multi-lane cues are not implemented. The common GUI control clock is not
frame-locked or sample-accurate. Providers still own smoothing and
application to the render/audio path. Headless automation can change
parameters independently; readback fences stop the morph on detected
external edits. No resource-heavy shader swap or internal browser stage geometry morph
is implemented.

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

## Reusable A/B looks

Select a linked Macro Strip control in the Production Morph dialog,
leave Destination at Linked position, and arrange the live values.
Optionally select a browser and author its destination opacity.
Capture / replace A or B saves each native parameter independently,
quantized to its current declared increment; capture never changes
live settings. To recall, select Saved look A or Saved look B and
Morph. The current live values become the starting points. Browser
opacity is the explicitly authored endpoint, not a captured DOM value.

Two JSON slots per linked control are stored under the writable OBS
module config production-morph-snapshots directory, keyed by collection
name and control ID. Atomic saves preserve unreadable files; invalid
version, fingerprint, range, missing target, or changed browser
identity prevents recall. Browser location is fingerprinted, not stored
as a URL. Renaming the collection or changing its control ID makes the
old slot inaccessible; incompatible bindings can be explicitly
recaptured. No automatic recall at startup. Files are read afresh in
each dialog, rather than relying on an in-memory cache.

Real OBS32/CEF fixture captures and recalls independently diverged
DSP stereo width (2 / .7), shader opacity (.57 / .31), codec mix
(0 / 25), browser scene-item X (120 / -60 px), and authored browser
opacity (30 / 80%). Tests confirm no capture writes, native geometry,
unselected-browser isolation, saved files, lost-target and corrupt-file
refusal and corrupt-file preservation. 50/50 on built, staged and
installed modules; installed codec 296/296, zero drops/errors.
Strict CTest 5/5. Process restart persistence is not separately
qualified. Internal stage-region geometry, arbitrary whole-scene
snapshots, named preset banks, and scheduled multi-parameter cues
remain open.


## Direct Macro Strip A/B control

After capturing A and B in the Tools dialog, add **A/B morph control…**
from the strip menu. Choose a linked knob/slider by stable ID, label,
duration and curve. A and B initiate the same validated snapshot recall
as the dialog; actual current values are the starting points. Missing
linked controls or looks, incompatible schemas and browser identities,
and competing operations refuse the request. A different saved look on the same exact linked control can retarget a
running native-only morph without a write at handoff. Every new ramp
starts at the actual verified readback, and progress starts at zero
under a new session ID without an aborted frame. Repeating the current
destination is a no-op (does not reset the clock). Different instruments,
changed bindings or schemas, external edits, and browser-bound
transitions retain the busy/ownership guards. The Tools action stops it. Widget
configuration is persisted and can be edited or duplicated independently
of the linked control's saved look files. Capture still uses Tools.

Current Linux OBS32 native companion fixture: 50/50 including direct A/B
recall of four independent destinations and real filter hold/latch
behavior; codec worker completed 341/341 frames with no dropped/errors.
Native layout probe 53/53, strict Qt/libobs suite 156 passed, no skips,
CTest 5/5. The optional CEF fixture was not rerun for this checkpoint.
