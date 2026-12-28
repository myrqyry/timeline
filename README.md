# Timeline for OBS

**Compose your stream on a timeline. Control it live with Macro Strip.**

Timeline is a native OBS Studio plugin with two complementary ways to control
your production: arrange scenes, effects, media and automation into timed
sequences, or build your own live control surface with Macro Strip.

- **Timeline:** sequence cues visually, animate parameters, and reuse complete timelines.
- **Macro Strip:** create named control banks or independent OBS docks with action grids, sliders, knobs, toggles, XY pads, text entry and A/B morph controls.
- **Record automation:** turn live Macro Strip adjustments into editable timeline cues and ramps.

![Timeline dock with a duration ramp, Freeze Time and scene changes](docs/screenshots/synthwave84/timeline.png)

*Timeline with centered controls, using the Colorway Synthwave 84 theme.*

![Timeline compact mode](docs/screenshots/synthwave84/timeline-compact.png)

[**Interactive user guide and native screenshots →**](https://myrqyry.github.io/timeline/)

[Getting started](#getting-started) · [Installation](#installation) · [Timeline](#timeline) · [Macro Strip](#macro-strip) ·
[Saving and recovery](#compatibility-and-saved-state) · [Shortcuts](#keyboard-shortcuts) · [Documentation](#documentation)

> [!NOTE]
> Early development preview. Source builds and version-specific CI test
> packages are available from successful workflow runs. These are not tagged
> releases. Back up your OBS scene collections and plugin configuration before
> trying a preview in a live production.

## Getting started

[Install](#installation) a package matching your OBS version or build from
source. Enable **Timeline** and **Macro Strip** in the Docks menu.
Use Timeline for scheduled cues and Macro Strip for immediate control;
both share the same action executor.

For unattended collection-local rules, open **Tools > Timeline Automation
Triggers**. The native Trigger → Condition → Action editor supports chat
commands, OBS hotkeys, interval timers, channel reward redemptions and OBS
output lifecycle events. Rules can set visibility, update integer variables
or run a validated saved sequence. Optional local Streamer.bot input can replace Chatterino12 for one configured room. See [native automation triggers](docs/CHAT_TRIGGERS.md)
for setup, event authorization, limits and tested behavior, and the
[versioned native action API](docs/NATIVE_ACTION_API.md) for integrations.
Real recording start/stop and controlled chat/reward events are qualified;
authenticated reward delivery and live streaming/replay lifecycle events
remain separately unqualified.

Timeline also supports [native media playback triggers](docs/MEDIA_EVENTS.md),
[production morphs](docs/PRODUCTION_MORPH.md), and persistent
[viewer counters and leaderboards](docs/VIEWER_COUNTERS.md).
Open **Tools → Timeline Automation Inspector** to inspect session counters
and recent rule outcomes without pausing automation. See the
[inspector guide](docs/AUTOMATION_INSPECTOR.md) for the privacy boundary,
readiness and event/completion distinctions.

## Timeline

Build reusable sequences without leaving OBS.

- Place, drag and edit events directly on the timeline.
- Snap to time intervals or musical beats using BPM and note subdivisions.
- Scrub, play, pause, stop, restart or loop at a defined end marker.
- Customize event colors, labels, SVG icons and durations.
- Copy, paste, delete and nudge selections; undo or redo the last 100 edits.
- Zoom around the cursor, fit the timeline, or scroll stacked lanes beneath a pinned ruler.
- Marquee-select cues, move groups together, resize duration handles and see parameter ramp curves and adaptive duration labels.
- Mute cues without deleting them; test individual actions while paused and see warnings for unavailable local targets.
- Insert or remove time from the ruler context menu with one undo step.
- Save automatically, import/export JSON and trigger nested timelines.

### Available actions

| Action | What it does |
| --- | --- |
| Scene Switch | Switch scenes, optionally with a named transition. |
| Conditional Scene Switch | Switch at a scheduled time only when a fresh shared Data Source value passes a condition (optional integration). |
| Native Source Action | Schedule a compatible source’s advertised action, such as playlist advancement or an opt-in data refresh. |
| Source Visibility | Show or hide a scene item, including nested sources and groups. |
| Media Playback | Restart, stop, pause, resume or seek a media source. |
| Filter Visibility | Enable or disable a source filter. |
| Set Parameter Value | Set a source/filter property or ease between numeric values over time. |
| Hotkey Trigger | Run an OBS or third-party plugin hotkey. |
| Trigger Timeline | Play another saved timeline. |
| Freeze Time | Hold the timeline clock without adding empty ruler space. |
| Downstream Keyer Scene | Select or hide an overlay scene in a named keyer (optional integration). |
| Aitum production actions | Explicit output and group stream/record operations, replay, workspace and additional canvas scene selection through the optional in-process vendor API. |

Visibility, filter, compatible media and Downstream Keyer actions can have a duration, with
an explicit ending state or the original inverse at the end. Numeric
parameter cues can also interpolate over a duration; seek, boolean and text
parameter cues remain instantaneous.
See [action behavior](docs/USAGE.md#action-behavior) for the details.

Aitum actions are optional and validate their target against the current
vendor catalog; they never activate outputs automatically. The 148-test
native suite exercised the request boundary with a controlled test double.
Real installed Aitum interoperability is not yet qualified.

**Shared musical clock:** compatible local plugins (HyperDSP and hypershader)
can opt in to the main Timeline dock's BPM and playhead phase, including pause,
seek, loop and Freeze Time. This is not a sample-accurate or MIDI clock.
[Setup and limitations](docs/USAGE.md#shared-musical-clock).

### Create your first sequence

1. Open **View → Docks → Timeline**.
2. Click **Add Event**, or double-click an empty part of the timeline.
3. Choose an action and its target. Set a duration if needed.
4. Drag the event to its desired time, or edit its exact timestamp.
5. Press **Play**.

### Set a parameter at a specific time

Choose **Set Parameter Value → Choose parameter and value**, then select
a source or filter, its property, and the desired value. For scene placement
automation, choose the scene item's **Transform (#item ID)** target instead:
position X/Y, rotation and scale X/Y are available to cues, numeric ramps and
Macro Strip controls. A paired XY write to the same placement preserves the
remaining transform fields. Placements of the same source remain independent.

For example, three cues could control a HyperShaderFX filter's effect opacity:

| Time | Property | Value |
| --- | --- | ---: |
| 0 s | Effect Opacity | 0.00 |
| 2 s | Effect Opacity | 1.00 |
| 6 s | Effect Opacity | 0.25 |

Each cue applies its value when playback reaches it. The value stays set until
another cue or manual adjustment changes it. To animate a numeric property,
enable **Duration**, enter an end value and select Linear, Ease in, Ease out
or Ease in/out. The ramp follows the timeline clock, including Freeze Time.
See [parameter animation](docs/USAGE.md#animating-a-parameter).

Use **Freeze Time** to insert a wait of up to 24 hours without expanding
the ruler. All later cues follow the held timeline clock; OBS itself
continues running. See [clock holds](docs/USAGE.md#freeze-time).

## Macro Strip

Native Source Action is also available for action buttons and grid cells. Select an advertised action in the editor; saved bindings use the source UUID, type, action ID and label, never a fallback name. Attached filter actions are listed as parent / filter and additionally bind the parent UUID, so moving or detaching a filter refuses an old binding. HyperDSP Graph can advertise Recall preset A and Recall preset B. A missing or changed action is refused. Execution is a one-shot request; provider acceptance is not proof of completion. No additional network or shell interface is provided.

Build a small control surface for your OBS setup. Open
**View → Docks → Macro Strip** and use **+** to add an action button or a
parameter control. Right-click empty strip space and choose **Add** for the same control types, or access strip settings directly from that context menu.

![Compact Macro Strip with action, slider, knob, XY, toggle and text controls](docs/screenshots/synthwave84/macro-strip.png)

![Macro Strip with optional bottom captions and live values](docs/screenshots/synthwave84/macro-strip-readouts.png)

| Control | Example use |
| --- | --- |
| Action button | Switch scenes, run a hotkey or apply a parameter preset. |
| 2 × 2 action buttons | Four individually assignable circular actions in an aligned compact cluster, with four theme-derived default colors. Right-click a slot to restore its theme color; explicitly chosen colors are preserved. |
| Slider | Adjust mixer volume, effect opacity or another numeric property. |
| Knob | Adjust shader speed or intensity. |
| Toggle | Turn a boolean on/off or switch between two defined numeric or text values. |
| Text entry | Edit a source caption or another exposed string property. |
| XY controller | Adjust two numeric properties with a single two-axis gesture. |
| A/B morph | Recall either saved production look over a configurable duration and curve. |

### Live action feedback

Scene-switch buttons and exact scene-item visibility/filter enable actions
show a solid theme-aware ring when OBS currently matches their action,
including changes made outside Timeline. A dashed ring indicates a missing
target. The same feedback applies to assigned grid cells. Hover for a
description; the original button color and click behavior are preserved.
Legacy name-only visibility/filter actions and actions without reliable
readback remain neutral. Feedback does not execute actions.

### Momentary and latching actions

For an exact scene-item visibility or attached-filter enable/disable action,
right-click the button or assigned grid cell and select **Action behavior**.
Click preserves the normal one-shot action. Momentary applies the assigned
state on press and restores the previous state on release (including hiding
or disabling the button). Latching toggles the current target state on each
click. Only one held action per exact target is allowed; a missing target
never falls back to a name. Release does not overwrite a distinguishable
external change. Other action types retain click behavior.

### A/B morph widgets

Capture looks A and B for a linked slider or knob in **Tools → Timeline
Production Morph**. Add **A/B morph control…** from the Macro Strip menu,
choose the linked control, duration and curve, and click A or B to recall
the corresponding saved look without reopening Tools. The widget uses the
same guarded morph engine and stored slots. Stop an active transition with
the Tools action or a manual parameter adjustment. See
[Production Morph](docs/PRODUCTION_MORPH.md) for capture, constraints and
browser-layer behavior.

### Link one control to multiple parameters

Right-click an existing knob or slider and select **Linked parameters…**.
Choose up to four additional numeric destinations using the same source/filter
picker as ordinary controls. Each destination has its own start/end percentages
of its available discrete parameter range and response curve (linear, ease in,
ease out or ease in/out). Set start above end for an inverted mapping.

The primary binding still supplies the displayed value and readback. Only
direct user adjustments drive the followers; editing the mapping or changing
the primary elsewhere does not trigger them. The existing coalesced write
path is retained. If any destination is unavailable, the control refuses the
group before its first write. Independent OBS objects are not transactional:
a target disappearing or changing schema during the dispatch can still cause
a partial write. Successful writes are recorded individually by automation
capture.

Linked configurations are saved as explicit linked-knob/linked-slider records.
Older versions that do not understand these records reject them rather than
silently discarding destinations; back up your Macro Strip configuration before
downgrading. This is a generic OBS parameter control, not a dedicated audio-rate
modulation bus. Prefer provider-owned smoothing for audio-sensitive parameters.

### Crowd Conductor

Open **Tools → Timeline Crowd Conductor** after making a linked knob or
slider. Select a Twitch or Kick room already shared through Chatterino12's
native event bridge, choose the linked control, set the number of distinct
emote participants for full response (2–20), and choose the primary control's
low/high positions. Arm for the current session. No new chat connection,
credentials, external network action, or stored audience history is needed.

Only fresh live messages with provider-resolved emote fragments and distinct
provider user IDs count. Repeated messages from a single viewer cannot start
the effect. Two viewers qualify, and the level is capped at full response.
An eight-second rolling window and 200 ms attack/release updates produce
continuous movement; the existing linked parameter curves map this movement
to each destination. Moderation removes the affected contribution and a flood
of unique IDs fails closed until the bounded deduplication cache expires.
No writes happen just by arming. Once participation qualifies, silence returns
toward the configured low position, not the pre-arm values. Choose ranges
appropriate to your live production before arming.

Direct Macro Strip adjustments, detected external target changes, missing or
edited bindings, scene collection changes and Studio Mode disarm the conductor.
Disarming leaves the last applied settings; reopen the Tools dialog to rearm.
The configuration is session-only and does not automatically arm on startup.
This is a 5 Hz control signal, not sample-accurate or transactional automation.
It counts emote participants across emotes, not a same-emote chorus.

### Arrange your strips

Create dedicated control banks for scenes, audio, effects or any other part
of your production. Each strip remembers its controls, order, spacing and
orientation.

| In the **+** menu | What happens |
| --- | --- |
| **Compact mode** | Shrink controls and the strip footprint without changing actions, values, custom colors, or saved spacing. Remembered separately for each strip. |
| **New strip…** | Add a named tab to the main Macro Strip. Tabs are hidden when only one exists. |
| **New individual dock…** | Create a separate native OBS dock that can be placed anywhere in the OBS dock layout. |
| **Move current strip to individual dock** | Move an existing tab into its own dock without duplicating its controls; keep at least one main tab. |
| **Move strip back to tabs** | Return an individual dock to the main strip. |
| **Vertical strip** | Stack controls vertically instead of horizontally. |
| **2 × 2 action buttons** | Add four compact circular action slots; assign each one independently. |

| Rosé Pine | Rosé Pine Dawn |
| :---: | :---: |
| ![Aligned miniature 2 × 2 action grid and Back button](docs/screenshots/native/aligned-grid-dark.png) | ![The same controls in a light theme](docs/screenshots/native/aligned-grid-light.png) |

*Native OBS captures, cropped to the controls in a synthetic Scenes strip.*

The miniature grid occupies a 40 × 40 logical-pixel control band in normal
mode or 32 × 32 in compact mode (20px or 16px cells). Standalone knobs
and buttons keep their own sizes. Captions share a baseline and controls
share a centerline; compact mode preserves explicit XY sizes, custom colors,
spacing and unsubmitted text.

Closing an individual dock hides it without deleting its controls. Reopen it
through OBS's Docks menu or **+ → Show individual dock** in the main strip.
All strips share the same OBS action executor and can contribute to Timeline
automation recording.

### Edit layout

Choose **+ → Edit layout** to expose drag grips while disabling live
controls. Drag a grip to reorder a control or change its gap. Hold **Shift**
while dragging to change spacing without reordering. No spacer widgets are
needed. Press **Escape** to cancel the current drag.

![Scenes strip in layout edit mode with drag grips and extra spacing before Back](docs/screenshots/native/individual-scenes-edit.png)

Right-click a widget to **Duplicate control**, or a grid cell to **Duplicate grid**.
Copies retain the assignments and appearance but get new widget and assigned
cell IDs. Use **Undo control edit** and **Redo control edit** for the last 32
configuration edits per strip, including additions, deletions, duplication,
assignments, appearance, order and spacing. This does not undo live OBS actions
or copy saved Production Morph slots. Reordering uses brief, interruptible paint-only animation;
it respects the Qt style's animation-duration setting. Choose **Finish
editing layout** to resume live operation.

Choose **+ → Wrap controls into rows** on a horizontal strip to create a
responsive multi-row control surface. Controls reflow as the dock width
changes; the grid and its spacing grip stay together. Drag across rows to
reorder, or Shift-drag to adjust spacing. Wrapping is saved independently
per strip, and overflow scrolls. Existing strips default to single-row
layout; vertical strips remain single-column. This is not unrestricted
two-dimensional positioning.

Sliders can follow the strip orientation or override it under **Labels and
appearance**. The same workspace can have horizontal scene controls and a
vertical audio dock.

<details>
<summary>Vertical Macro Strip example</summary>

![Independent vertical Audio strip with a volume slider](docs/screenshots/native/individual-audio.png)

</details>

### Record Macro Strip automation

With Timeline **paused or stopped**, move its playhead to the desired starting
position and press **Record** in the Timeline toolbar. Adjust sliders, knobs,
XY pads, or numeric toggles on Macro Strip. Press **Record** again to finish.
The Record icon matches the playback buttons; disable **Show Record button**
in Timeline settings to hide it when not recording. The icon uses the
shared IconaMoon Bold rendering style and switches to a filled indicator
while capturing; visibility is locked until recording finishes.

| Record visible | Record hidden |
| :---: | :---: |
| ![Timeline toolbar with record icon](docs/screenshots/native/record-visible.png) | ![Timeline toolbar with record hidden](docs/screenshots/native/record-hidden.png) |

*Actual native OBS toolbar crops, with the same settings and empty test timeline.*

The recorded adjustments appear as editable parameter cues, with successive
numeric movements converted into short linear ramps. **Undo** removes the
entire recorded take in one operation.

Capture observes only successfully applied Macro Strip changes, not OBS
readback, text edits, or parameters modified by normal timeline playback.
Recording runs for at most two minutes or 1,200 captured samples, whichever
comes first; reaching either limit saves the take automatically. Playback is
disabled while recording to avoid fighting a live control. Recorded takes are
saved in the normal timeline document, not a second automation format.

### Assign a live control

1. Click **+ → Parameter control**.
2. Choose Slider, Knob, Toggle or Text entry.
3. Select a source or filter, then a compatible parameter and give it a label.
4. Adjust it directly in the dock. Right-click to edit, reorder or remove it.

The parameter picker discovers compatible OBS properties dynamically, including
those exposed by third-party plugins. Controls inherit the declared range,
step and units and reflect changes made elsewhere in OBS, including scheduled
Timeline cues. Saved bindings follow source/filter identities through renames.

Knobs use a compact, themed progress arc and vertical dragging, with no
value jump on click. Captions reserve fixed space, so live values never
shift neighboring controls. Right-click **Labels and appearance** to rename
the top tag, add a bottom caption or enable a live value readout. Hold **Shift** for 10× finer movement, or focus a knob and use the wheel or arrow keys.

Use **+ → XY controller** to assign two separate numeric properties to
a compact crosshair pad (40 px by default; 48 or 64 px optional). Both values follow OBS readback, and each axis
uses its own range and step.

Audio sources also expose **Mixer / Volume** and **Mixer / Mute**. Volume
uses OBS’s logarithmic fader curve with a dB readout; both can be scheduled
with Set Parameter Value.

For non-boolean toggles, choose State A and State B in the binding editor.
The checkbox follows the actual property, using an indeterminate state for
values outside the presets. The next click from that state selects A.

Numeric, boolean and editable text properties are supported. Text entries
apply changes explicitly; multiline fields open a larger editor without
growing the dock. Password and informational fields are excluded. Color,
list controls, custom ranges and scene-item transforms are not yet supported.
See [live control details](docs/USAGE.md#live-parameter-controls).

## Installation

Download the package matching your platform, architecture and OBS major
version from a successful [GitHub Actions run](https://github.com/myrqyry/timeline/actions),
or build from source below. Do not mix plugin variants.

The existing package workflow covers OBS31/32 and selected OBS33 platforms.
The additive shared OBS qualification workflow targets OBS 32.2.0 and 33.0.3
on Linux x86_64, Windows x64, and macOS Apple Silicon/Intel. Test artifacts
are distinct from release installers.

| OBS version | Availability |
| --- | --- |
| 31 | Linux, Windows and macOS builds (macOS 12+). |
| 32 | Linux, Windows and macOS builds (macOS 13+). |
| 33 | Windows x64 and macOS ARM64/Intel latest shared jobs passed. Linux x86_64 has a current test timeout; older successful OBS33 packages and historical Flatpak smoke are documented below. Native runtime acceptance remains separate. |

Choose a successful run and download its matching artifact; an unsuccessful
job is not a qualified package. Windows and macOS runtime installation and
interactive testing remain outstanding. For exact install locations and
Flatpak-specific requirements, see [PACKAGING.md](PACKAGING.md).

### Build from source (Linux)

Requirements: CMake 3.28+, C++17, Qt6 development packages, Ninja and matching
libobs and OBS frontend API development headers/libraries. Close OBS before
installing.

```bash
cmake --preset ubuntu-x86_64 -DTIMELINE_OBS_COMPATIBILITY=obs32
cmake --build --preset ubuntu-x86_64
cmake --install build_x86_64
```

Use `obs31` for OBS 31 or `obs33` with the matching OBS33/Qt toolchain.
Always use a separate build directory when switching SDKs. OBS33 Linux user
modules install under `$XDG_DATA_HOME/obs-studio/plugins` (default
`~/.local/share/obs-studio/plugins`), with the binary next to `data/`.
See [PACKAGING.md](PACKAGING.md) for dependencies, other targets, custom install
paths and optional WebSocket support.

Restart OBS and enable the Timeline and Macro Strip docks.

## Keyboard shortcuts

| Shortcut | Action |
| --- | --- |
| Space | Play / pause |
| Home | Seek to start |
| Delete | Delete selected events |
| Left / Right | Nudge selected events by 1 second |
| Shift + Left / Right | Nudge by 100 ms |
| Ctrl + C / V | Copy / paste events |
| Ctrl + Z | Undo |
| Ctrl + Shift + Z (platform redo) | Redo |
| Ctrl + mouse wheel | Zoom timeline |
| Shift + mouse wheel | Scroll vertically when event lanes overflow |

Use **Settings → Compact mode** to shrink the Timeline toolbar and events
together. Undo and Redo are also at the top of the Timeline menu.
History is session-only, edits event data rather than live OBS
state, and is disabled during playback.

## Compatibility and saved state

Timeline saves named timelines in each OBS scene collection. Use the
Timeline settings menu → **Timelines** to create, select, rename or remove
a timeline. Switching collections stops playback and restores that
collection's selected timeline. The former global `timeline.json` is
not overwritten: select the intended collection and timeline, then choose
**Import legacy global timeline…** to copy it into the bank.
Manual import/export continues to use individual JSON timeline documents,
including legacy bare event arrays. Individual document saves use schemaVersion 1
and preserve unknown root and settings JSON values through bank edits. This
is not a guarantee of support for unknown event types. Unknown or unreadable banks are retained
unchanged with editing disabled; restore a known-good scene collection backup.

Macro Strip still saves automatically to OBS's plugin configuration
directory (`~/.config/obs-studio/plugin_config/timeline/` on Linux).

Macro Strip saves all tabbed and individual strips in one workspace.
Scene-collection copies are recovery backups, not replacements for newer
local configuration or unsaved edits. See [saving and recovery](docs/USAGE.md#saving-and-recovery).

New explicit target bindings survive renames and do not silently redirect
missing targets. Older name-based actions keep their existing behavior.
Back up saved timelines and macros before downgrading: older versions may
skip new actions or controls and discard them when saving.

Only play timeline files you trust; they can change your OBS state.

## Development status

| Evidence | Result |
| --- | --- |
| Local Linux OBS32, checkpoint `380d9ed` | 141/141 strict Qt/libobs checks, no failures or skips; 41/41 native OBS checks including Record visibility, real menu clicks and restart. |
| Macro Strip layout, checkpoint `00c0547` | 34/34 native checks each in dark and light Colorway styles, including aligned captions, miniature grids, normal/compact modes and restart. |
| [Shared workflow 49516019208](https://github.com/myrqyry/timeline/actions/runs/49516019208), `33ed10d` | Both Linux and both Windows SDK legs passed; all four macOS jobs failed on a Qt JSON range-loop warning. |
| [December 24 shared run 51715972627](https://github.com/myrqyry/timeline/actions/runs/51715972627), `ca7edff` | Seven of eight caller jobs passed, including all macOS and both Linux; Windows OBS33 caller verification failed. |
| [Linux Build](https://github.com/myrqyry/timeline/actions/runs/51715972157), [sanitizer](https://github.com/myrqyry/timeline/actions/runs/51715972218) and [template build](https://github.com/myrqyry/timeline/actions/runs/51715972200), `ca7edff` | All Linux OBS31/32/33 declaration/build gates and hosted ASan/UBSan passed; the separate template jobs passed, with release creation skipped. |
| Local strict regression, December 15 | 171 Qt passes and six CTest groups at 33ed10d; no failures or skips. |
| [Earlier successful package run](https://github.com/myrqyry/timeline/actions/runs/46099089314), `9d657eb` | All eight OBS32/33 platform/SDK jobs passed. These packages predate the latest Macro Strip and toolbar changes. |

Windows/macOS compilation and packaging do not establish interactive runtime
support. Native runtime acceptance, frame-time profiling and clean-upgrade
gates remain open. The blank-area menu regression completes locally and
the later shared Linux OBS33 job passed. Earlier legacy Linux and
sanitizer workflow failures are superseded by the December 24 passing runs
above; the shared Windows OBS33 failure remains open. See
[shared CI](.github/scripts/SHARED-CI.md).

The Synthwave 84 examples are earlier production-widget captures using
synthetic sources; the latest Scenes and Record crops come from isolated
native OBS. See [capture provenance](docs/screenshots/README.md) and the
[release checklist](docs/RELEASE_CHECKLIST.md).

## Documentation

| Guide | Contents |
| --- | --- |
| [Usage guide](docs/USAGE.md) | Detailed action behavior, live controls, hotkeys, integrations and saved state. |
| [Build and packaging](PACKAGING.md) | SDKs, dependencies, artifacts and install paths. |
| [Architecture](docs/ARCHITECTURE.md) | Runtime boundaries, event formats, scheduling and persistence. |
| [Release checklist](docs/RELEASE_CHECKLIST.md) | Verification evidence, test commands and remaining release gates. |
| [Contributor instructions](AGENTS.md) | Repository conventions and development workflow. |

## License

GPL-2.0-or-later.


### Optional rhythm-game triggers

With JKPS Rhythm Scene Director installed, open **Tools → Timeline Rhythm
Triggers**. Enable the scene-collection-specific table and choose
**Start from beginning** or **Stop and rewind** for a game state and
ruleset. For example, start on Gameplay and stop on Results. A specific
mode takes precedence over Any mode. JKPS can publish its stable
game-state events in monitoring-only mode, without changing OBS scenes.

The integration is disabled by default and has no hard dependency on
JKPS. Repeated observations and reconnects to the same state do not
retrigger playback. A start never restarts a running timeline, and a
stop only acts while playback is running. Triggers are skipped in
Studio Mode, while editing the trigger table, during timeline loading,
direct manipulation or automation recording. They use the existing
Timeline scheduler (not song-position synchronization). Rules are OBS
scene-collection preferences, not part of an exported timeline.


Rhythm trigger usability: mode-specific cells now explicitly distinguish
**Inherit any-mode action** from **Do nothing (override)**. Existing
missing/empty cells retain their inheritance behavior. The table shows
the latest received connection/state and a non-executing preview of the
selected effective action. Missing actions are labeled unavailable.


### Synapse Browser Link

Add the Overlay Kit or Hitumote page as an OBS Browser Source (hosted URL,
local server, or portable HTML). Open **Tools → Synapse Browser Link**, check
the sources you want to react, and Save. The list uses actual Browser Source
names, and the dialog reports whether Crowd Conductor and authored music
intent currently supply observations. There is no separate service, port,
token, or browser configuration. A link stays with its source across renames
and scene-collection saves; replacing its URL or local file requires checking
it again. Uncheck a source to retire the link. Hidden sources receive nothing
and resume automatically when shown. Choose only trusted overlay pages.

The fixed source-local event `synapseBrowserSignalV1` carries normalized
audience level/count and eight authored cue levels, with their original
freshness deadline. Audience is the local Crowd Conductor aggregate, not
room-specific chat evidence. It contains no usernames, room IDs, credentials,
commands, music files, or arbitrary JavaScript. The observer expires audience
after 750 ms, music after 100 ms, and the link heartbeat after one second.
A missing provider is null, while a valid zero means a quiet or paused signal.
The linked page decides its own presentation; Timeline never edits browser
render settings or claims a browser acknowledgment. Timeline itself hosts this
Synapse transport, so Synapse/Renderloom installation is not required.

### Droplette music cues

For a local Droplette recording, add its `audio.wav` or `audio.mp3` as a
normal OBS Media Source. In Timeline's Settings → Music intent cues →
Musical clock source, select that source, then choose **Import Droplette
analysis beside bound media**. Timeline reads the adjacent
`audio.analysis.json`; no conversion, analysis process or extra service is
needed. For analysis stored elsewhere, choose **Import music cues or
Droplette analysis…** and select the file manually.

The cue track follows the selected Media Source and feeds Synapse-aware
plugins and linked overlays. The importer preserves original timing, uses
beat/downbeat cues only when the current Droplette clock lattice matches,
and refuses unqualified beat clocks.
Use current, verified analysis for cues. Import does not play audio,
change scheduler BPM, fire OBS actions or authenticate the recording.
See [Music cue setup](docs/USAGE.md#music-intent-cues).
