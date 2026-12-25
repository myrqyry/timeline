<!-- meristem-template:v1 -->
# Active Work — Timeline runtime improvements and preview readiness

## Outcome

Implement the accepted 100-item improvement program in [the roadmap](.meristem/TIMELINE_ROADMAP.md), preserve verified checkpoints, and qualify a specific candidate against [the release checklist](docs/RELEASE_CHECKLIST.md).

## 2026-12-24 — Pinned WebSocket SDK declaration gate
- Hosted Linux OBS31/32/33 qualification at db423ca failed on four existing obs-websocket static inline calls; the dedicated check scanned only libobs headers. Reproduced all four errors against the actual local SDK with its pinned WebSocket header moved into a disposable separate header root. Linux CI provisions the same SHA-256-pinned upstream header used by shared CI, passes it to CMake and the declaration gate, and does not whitelist missing calls. Missing/empty roots and unknown calls fail.
- Split SDK RED→GREEN, four Python CLI tests, OBS33 configuration/runner/install readiness, explicit configured plugin compile command with vendor integration enabled and the separate header, local existing build and 7/7 strict Xvfb OBS32 CTest groups pass. No C++ runtime or data changed; hosted exact-candidate rerun pending. Apple Silicon runner acquisition cancellations are independent of this source fix.

## Current state — 2026-11-27

- Branch `feat/timeline-runtime-improvements` at prior runtime checkpoint `a30efab` plus the individual-dock follow-up (see HEAD), based on shared CI checkpoint `f7503ce`. Local `main` and local tracking ref `origin/main` were both `b8adbda` when inspected; no new remote fetch is implied.
- Roadmap: 19 implemented, 7 partial, 74 remaining. The nine implementation batches are recorded in the roadmap and Git history.
- Current code checkpoint built with the matching local OBS32 SDK; strict Xvfb Qt/libobs suite: 127 passed, 0 failed, 0 skipped (39.22 s). This is not interactive OBS or hosted cross-platform qualification.
- Earlier documentation reconciliation has been reviewed and updated to reflect the current branch. Historical handoff remains available via `git show b8adbda:ACTIVE_WORK.md`; machine-specific evidence remains under ignored `.meristem/local/`.

- Follow-up interaction polish: shared paint-only motion for cue and macro action feedback and passive knob/XY readback; direct input and OBS execution remain exact. Current strict suite: 131 passed, zero failures/skips (40.61 s). No change to numbered roadmap counts. Native frame-time profiling remains open.

- Macro Strip layout batch: #32/#33 completed, 2×2 action grids, bank tabs, independent strip/slider orientation and layout-edit drag grips with per-widget spacing. Strict suite: 133 passed, zero failures/skips (40.82 s). Native OBS visual verification and unrestricted canvas layout remain open.

- Individual Macro Strip follow-up: separate OBS docks, stable layout restoration, shared workspace persistence and automation, per-strip layout undo/redo (#35 partial), interruptible reorder overlay, caption fit. Latest strict suite: 136 passed, zero failures/skips (41.15 s). Native isolated OBS32.2.0 probe passed 20 checks across two launches; screenshots and logs at /tmp/timeline-macro-native.ewxuE8. General control history/duplication, arbitrary 2D layout and cross-platform qualification remain open.

## Locked decisions and constraints

- The timeline and scheduled cue sequencing remain central. Keep exact targets fail-closed, edits undoable, and playback clocks independent of visual refresh.
- Recording inserts editable cues as one take; conditional Data Source cues read a fresh opt-in snapshot at dispatch.
- Build separately for matching OBS majors and preserve the maintainer's normal profile, plugin installation and configuration. Installation, push, merge, tagging and release are distinct actions.

## Next work

- Continue the accepted roadmap: named bookmarks (#9), timed cue audition (#6 remaining), target-health coverage (#7 remaining), and playback lifecycle.
- Before release, obtain exact-candidate CI and artifact evidence for legacy and shared workflows. The historical Windows OBS33 SDK and formatting failures have local candidate fixes (`047f31f`, `e372395`, `8b5b7f2`); do not claim hosted resolution without a matching rerun.
- Complete native interactive and clean upgrade gates, and settle release tag naming before publication.

## Historical evidence and open uncertainty

- `0a74550`: isolated OBS32.2.0 recorded a real Color Source Width ramp. `b8adbda`: 105 strict Qt/libobs passes; isolated Data Source condition probe verified matching and safe skipping. Hosted Linux jobs passed, with formatting and Windows OBS33 failures on the push run.
- Earlier OBS33 Flatpak native scene/action smoke and package evidence are recorded in the release checklist. Shared CI extends the matrix with OBS32.2.0/33.0.3 Linux, Windows x64, macOS ARM64 and macOS Intel; the current exact candidate is not hosted-qualified.
- The installed normal-profile plugin version was not rechecked. Current changes have not been installed or pushed in the roadmap implementation sequence. Full native interactive playback, cross-platform loading, performance and upgrade gates remain open.
- The draft-release workflow does not accept the milestone label `v0.1.0-preview.1` as a tag.

- PR #10 review follow-up: recovery import validates before mutation, copies unreadable canonical configuration to a unique sibling backup before re-enabling persistence, and refuses recovery if preservation fails. Regression verifies original bytes, subsequent edits and restart, invalid import and backup failure. Macro Strip drag/undo/redo actual widget geometry verified; existing synchronous model-change rebuild retained. Encapsulated individual dock definition synchronization, captured weak dock identity, named ID byte arrays, and kept the post-removal QPointer guard for possible synchronous OBS deletion. Fixed C++17 captured structured binding and Qt JSON iterator temporary warnings, and gersemi 0.21.0 formatting. Full strict OBS32 Qt/libobs suite: 137 passes, zero failures/skips. Strict local Clang checks for both reported macOS diagnostics, OBS33 readiness tests and formatting pass. Fresh hosted matrix and actual native macOS runtime unverified. No production installation or release.

- Macro Strip visual consistency: 30px action circles for standalone/grid, 36px square grid cells and knobs, shared horizontal caption/control/bottom bands, compact fixed action columns, larger native input hit targets, retained user spacing and XY size. Four palette-derived hue offsets for empty/new automatic grid slots, custom saved colors preserved, live palette refresh and per-slot Use theme color reset. Native RED on installed prior module reproduced unequal bands and non-distinct defaults. GREEN strict Qt/libobs suite 138 passes, no failures/skips (40.86s); corrected new test's 16-bit QColor versus 8-bit raster comparison. Exact staged module native OBS32 probes 22/22 each on Colorway Rose Pine Love and Dawn Pine, including restart persistence, live fader, grid action, spacing and undo/redo. Captures /tmp/timeline-macro-native.LEqLFF and /tmp/timeline-macro-native.J4dAWP; copies in Pictures/OBS-Colorway-20261128-191025/images. Exact staged module installed atomically; prior binary backed up at /home/myrqyry/loam/timeline/build_x86_64/macro-visual-backup.XWXihv. Existing runtime data matches staged data except legacy user macro file intentionally preserved; no normal profile edits, restart or push. Other platforms unverified.

- Macro Strip compact mode: independent persisted setting per strip/tab or individual dock; 22px action bubbles, 28px grid cells/knobs, shorter sliders/text fields and reduced spacing; keeps captions, explicit large XY sizes, user gaps and custom colors. In-place geometry update preserves unsent text and does not fire actions. Older documents remain normal density by default. Native RED reproduced absent compact option/geometry; GREEN strict Qt/libobs 139 passes, zero failures/skips (41.15s). Staged module passed 31/31 native checks per Colorway Rose Pine Love/Dawn Pine, including actual scene switching from compact grid, reversibility, independent dock density and restart restoration. Evidence /tmp/timeline-macro-native.lV8Klg and /tmp/timeline-macro-native.wnAYEq; screenshots in Pictures/OBS-Colorway-20261128-191025/images. Exact staged module installed atomically; prior binary backed up at /home/myrqyry/loam/timeline/build_x86_64/macro-compact-backup.TJyY0d. No normal profile edits, restart or push. Other platforms unverified.

- Miniature Macro Strip action grid: separate knob dimensions from grid hit targets; 20px normal and 16px compact cells, with 14px/12px circles and scaled icon, border and hover geometry. Entire cluster fits the existing 40px/32px ordinary control band; standalone controls and larger explicitly sized pads unchanged. Native RED reproduced oversized grid on prior installed module. GREEN 139 Qt/libobs tests (including correcting legacy test helper's fixed click coordinate to actual control center); exact staged module 32/32 native OBS checks each in Rose Pine Love and Dawn Pine, including color, live scene switching and restart. Captures /home/myrqyry/Pictures/OBS-Colorway-20261128-191025/images/timeline-mini-grid-{dark,light}.png. Exact staged binary atomically installed; prior binary backed up at /home/myrqyry/loam/timeline/build_x86_64/macro-mini-grid-backup.vSUQCc. No production restart or push. Other platforms unverified.

- Macro Strip caption alignment: one caption painter shared by actions, parameter controls, XY and grids, with consistent font, centered row and pill appearance; theme QLabel padding cannot shift their painted text. Grid reserves width for captions without enlarging the miniature cells. Existing shared control band retained, mixed-control regression checks actual input centers and rasterized caption ink bounds under asymmetric theme padding, normal/compact and custom XY sizes. Separate add-menu button retains its existing position. Full Qt/libobs 139 passes, zero failures/skips; staged native OBS 34/34 checks each in Rose Pine Love/Dawn Pine including normal and compact center alignment and persistence. Screenshots /home/myrqyry/Pictures/OBS-Colorway-20261128-191025/images/timeline-aligned-grid-{dark,light}.png. Exact staged binary installed atomically, backup /home/myrqyry/loam/timeline/build_x86_64/macro-alignment-backup.1nq8E9. No production restart or push; other platforms unverified.

- Macro Strip blank-area context menu: existing add/settings dispatcher reused at cursor position; Add submenu exposes action, parameter, XY and 2x2 grid choices. Existing control context menus and layout-edit handles retain their behavior. RED missing blank context menu; GREEN regression selects grid from blank menu, verifies cancel and per-control menu; 140/140 Qt/libobs checks and 35/35 staged native OBS checks including blank-menu availability and restart. Installed exact staged binary atomically, backup /home/myrqyry/loam/timeline/build_x86_64/macro-context-add-backup.h6bFuw. No production restart or push. Native blank-area check used horizontal strip; other platforms not verified.

- Timeline Record toolbar: same 32px/28px button and icon sizing as Play/Stop, Colorway's existing record glyph adapted to the shared IconaMoon Bold SVG wrapper (not claimed as upstream IconaMoon asset), palette-aware outline/filled active state, accessible labels and tooltip. Show Record button preference defaults true for existing documents, serializes with timeline settings, disabled during active capture to keep Finish accessible. RED text-only toolbar regression; GREEN 141/141 Qt/libobs checks including recording, hide/restore and compact geometry. Native OBS 41/41 checks in Rose Pine Love, including actual menu checkbox click and restart persistence; first native probe clicked outside checkbox indicator, corrected click location. Exact staged binary and locale atomically installed individually, backup /home/myrqyry/loam/timeline/build_x86_64/record-toolbar-backup.GQxlSa. Captures /home/myrqyry/Pictures/OBS-Colorway-20261128-191025/images/timeline-record-{visible,hidden}.png. No production restart or push; other platforms not verified.

- Native source actions (2026-11-30): optional bounded source procedure discovery, persistent UUID/type/action ID/label binding, one-shot dispatch with current manifest validation and no name fallback, target health, timeline cue and Macro Strip serialization/editor support. Existing enum IDs preserved. RED missing source-action API. GREEN strict Qt/libobs 142 passes, zero failures/skips; adjusted existing action-category count for the new category. Exact staged native Timeline and URLSource modules passed 6/6 isolated OBS checks (real scheduled HTTP refresh across source rename, changed descriptor refused, removal refused), /tmp/timeline-source-native.QoGMFN/obs.log. Macro Strip serialization/editor covered by unit suite; live native Macro Strip action not separately qualified. No production install, restart or push. Provider acceptance is not completion. Other platforms and typed action arguments remain open.


- Lobster-inspired native scene automation (2026-11-30): exceptional scoped
  visitor ownership regression fixed at 28387a6. Transform parameters target
  exact scene/item/source identity, with disambiguating item IDs in display
  labels. Position X/Y (half-pixel steps matching OBS 32.2), rotation and scale
  X/Y reuse typed cue ramps and Macro Strip controls; same-placement paired
  writes preserve other fields and reject invalid inputs before mutation.
  Regression exercises actual libobs duplicate placements, missing target,
  readback, serialization and executor ramp progress. Full strict Linux
  Qt/libobs CTest passed in 40.95s; see
  /tmp/lobster-transform-suite.log and build_x86_64/Testing/Temporary/LastTest.log.
  No production installation, push or hosted matrix; actual interactive OBS
  transform control behavior remains a separate qualification gate.

- Attached filter native actions (2026-11-30): public parent inventory, private attached filter UUID + parent UUID scoped lookup, bounded discovery outside filter-list lock, legacy input bindings unchanged. Rename works; detachment/reparent refuses old cue. RED missing filter discovery, GREEN strict Qt/libobs suite 146 passes, zero failures/skips. Actual HyperDSP provider with production Timeline consumer and Aftermarket catalog verified captured RMS endpoints and serialized source/filter recreation; optional HyperDSP interop test. No new hosted CI or full desktop action scheduling probe in this pass.

- Optional Aitum production actions (2026-11-30, ef3628d): native in-process
  vendor requests, explicit output starts/stops, group stream/record
  operations, replay, workspace and extra canvas scene selection. Exact
  catalog revalidation; no empty canvas/broad fallback, no network client,
  no automatic output activation. New enum appended, event and Macro Strip
  serialization/editor extended. GREEN strict Qt/libobs suite 148 passes,
  zero failures/skips (including unrelated musical transport worktree test).
  Aitum request boundary is mocked; actual installed Aitum integration and
  every vendor operation remain unqualified. No installation/push. Preserve
  independent concurrent musical-transport changes. Remaining: real vendor
  interoperability matrix and native production controls; recording chapter
  actions and more complete output coordination.

- Native OBS action endpoint (2026-12-03): first independently implemented
  Streamer.bot parity slice, optional in-process v1 ABI for scene-item visibility,
  rotation/position/scale and attached-filter enablement reads/writes. Reuses
  exact target and transform machinery; bounded caller-owned JSON buffers,
  GUI-thread admission, frontend/collection lifecycle and reentrancy gates.
  RED isolated OBS probe confirmed missing export, then missing filter actions.
  GREEN exact staged module passed 21/21 native checks, including pre-frontend
  refusal, duplicate placements, wrong collection, invalid requests, filter
  reparenting and observed state. Strict Qt/libobs suite 149 passed, no skips,
  plus rhythm-trigger CTest; final adjustment to plugin-main lifecycle was
  separately covered by the 21-check native module probe. See
  docs/NATIVE_ACTION_API.md. No production install, push or general workflow
  engine; no other production consumer yet. Next: typed property and mixer
  actions, native event-to-action consumer, then general queues and editor.

- Native action API typed property/mixer extension (2026-12-03): live
  property discovery with bounded pagination, describe/get/set for supported
  scalar source and attached-filter properties, mute and native logarithmic
  fader get/set. Reuses MacroParameter with strict JSON types, integer/range
  validation, bounded text, exact targets and synchronous readback. RED
  isolated OBS probes confirmed absent property/mixer operations and then
  missing property discovery. GREEN exact module passed 48/48 native checks
  on OBS32.2.0, including actual color source width, text source settings,
  filter contrast, stale reparented binding rejection, mixer gain and mute.
  Strict Qt/libobs CTest and rhythm-trigger both passed (41.17s). Evidence:
  /tmp/timeline-action-registry.JF9kvO/obs.log. No production consumer, install,
  push or generalized workflow runtime. List pagination is live; path/color/
  list controls and arbitrary scripts are not exposed by this slice.

- Native chat command trigger (2026-12-03): production Timeline Tools dialog
  and opt-in per-collection rule consuming Chatterino12's versioned signal;
  one exact command and explicit provider/channel/user ID to an exact
  scene-item show/hide action through the native action API. Queued GUI
  dispatch, generation cancellation on edit/collection switch, cooldown,
  bounded dedupe and live-message freshness checks; no chat-supplied
  executable values. RED actual OBS probe found no Tools action. GREEN
  12/12 native UI/signal/action checks plus 2/2 restart checks (saved rule
  loaded and changed real scene-item visibility); existing action registry
  48/48 and strict Qt/libobs 149 passed, rhythm-trigger passed. Evidence
  /tmp/timeline-chat-trigger.ws6jmo/{obs,restart}.log,
  /tmp/timeline-chat-action-regression.log and /tmp/timeline-chat-ctest.log.
  Synthetic native producer exercised the actual consumer; authenticated
  provider delivery, Studio Mode and collection-switch edge cases not
  separately probed. No production install or push. See docs/CHAT_TRIGGERS.md.

- Multi-rule native chat triggers (2026-12-03): expanded the single-rule
  editor to 32 per-collection rules with add/select/remove, staged edits,
  unique provider/channel/user/command matching and independent cooldown
  and pending dispatch per rule. Generation-checked queued work, scoped
  event dedupe, fail-closed invalid document retention. Previous v1 saved
  rule migrates into the v2 rule list at the same storage key. RED isolated
  OBS showed missing multi-rule editor and independent command dispatch.
  GREEN 20/20 native checks across three OBS launches, including two rules
  firing independently, restart persistence and actual v1 migration.
  Existing native action regression 48/48, strict Qt/libobs 149 passes,
  rhythm-trigger passed. Evidence /tmp/timeline-multirule-{red,final,ctest,action}.log
  and /tmp/timeline-chat-trigger.8b8rpU. Still one show/hide action per
  rule; synthetic producer, no live authenticated provider qualification.
  No production installation or push. Next: reusable action sequences and
  general event execution rather than expanding bespoke command handlers.

- Reusable saved sequences for chat automation (2026-12-03): existing
  HeadlessTimeline scheduler/executor plays a locally configured saved
  Timeline document from multiple command rules, no second scheduler.
  Bounded non-looping exact scene-item visibility and attached-filter
  enable/disable cues only (128 cues, 60 s, 256 KiB). File revalidated
  at admission and same snapshot played; one active sequence globally.
  Editor, collection change, Studio Mode and exit cancel playback;
  already executed effects are not undone. Admission is not completion.
  RED missing sequence editor/dispatch; GREEN 31/31 native checks across
  three isolated OBS launches, including ordered visibility cues, edit
  cancellation, modified looping/name-target file rejection, restart
  persistence and legacy migration. Existing native actions 48/48,
  Qt/libobs 149 passed plus rhythm-trigger. Evidence:
  /tmp/timeline-sequence-{red,final,ctest,action}.log and
  /tmp/timeline-chat-trigger.ZG4AHd. Synthetic chat producer; filter cue
  acceptance is implemented but not separately exercised in this probe.
  Other sequence types, generic event queue and live provider qualification
  remain open. No production install or push.

- Typed point cues in unattended sequences (2026-12-03): reuse existing
  MacroParameter value serialization and OBS executor, with bounded payloads,
  exact identity, live schema and range validation at file admission and
  again at execution. Accept transform, mixer and supported scalar/text
  source or attached-filter settings; reject parameter ramps for now.
  RED native chat probe rejected new transform cue. GREEN 36/36 native
  chat/sequence checks across three isolated OBS launches, including real
  exact-placement rotation, actual color source width and rejection of a
  modified out-of-range sequence before other cues fired. Native action
  regression 48/48; strict Qt/libobs 149/149 plus rhythm-trigger.
  Evidence /tmp/timeline-param-sequence-{red,final,ctest,action}.log,
  /tmp/timeline-chat-trigger.06vS2P. Mixer/text/filter point cues are
  supported but not independently qualified through sequence playback.
  No production install or push. Next: bounded ramp support and explicit
  conditional/queue semantics; no full Streamer.bot parity claim.

- Numeric ramps in unattended sequences (2026-12-03): existing Timeline
  scheduler samples eased ramps; unattended playback validates both endpoints
  against the live schema and permanently suppresses a ramp cue after a
  validation or write failure. Bounded to eight ramps per document. RED
  native probe refused ramp sequences; GREEN 47/47 native chat/sequence
  checks over three isolated OBS launches, including actual position and
  logarithmic mixer interpolation, endpoint and cancellation readback,
  attached-filter contrast and disable cues, invalid ramp range refusal.
  Native action registry 48/48, strict Qt/libobs 149/149 plus rhythm-trigger.
  Evidence /tmp/timeline-ramp-{red,final,ctest,action}.log and
  /tmp/timeline-chat-trigger.z0h3sc. Live schema changes during an active
  ramp not independently induced in the probe; other easing functions and
  parameter types rely on existing interpolation coverage. No production
  install or push; synthetic provider only. Next: shared action queues,
  variables and condition semantics.

- Shared native automation sequence queue (2026-12-03): extracted
  AutomationSequenceQueue from ChatTriggers, one active headless player,
  opt-in per-rule FIFO vs backward-compatible refuse-if-busy, eight waiting
  requests and 30 s monotonic waiting expiry. Revalidate document and
  collection scope on start; generation-fenced deferred drain; editing,
  collection changes, Studio Mode and shutdown cancel active and waiting
  work. Queue requests are session-only; no new producer API yet.
  RED old module lacked queue editor. GREEN 55/55 native chat/sequence
  checks over three isolated OBS launches: persisted policy, serial
  two-command playback, default busy refusal, pending cancellation, invalid
  file at dequeue, earlier ramp/parameter/persistence regressions.
  Native actions 48/48; strict Qt/libobs 149/149 and rhythm-trigger passed.
  Evidence /tmp/timeline-queue-{red,final,ctest,action}.log and
  /tmp/timeline-chat-trigger.9CCbqw. Queue capacity and expiry not separately
  stress-tested; authenticated producer, external trigger integrations,
  variables/conditions and general workflow orchestration remain open.
  No production install or push.

- Persistent variables and conditional native automation (2026-12-03):
  collection-local integer variables with Set/Add, 128-name capacity,
  +/-1e9 bounds, strict types, missing-value fail-closed comparisons,
  malformed document retention, OBS collection save on successful update.
  Rule editor supports a variable action and one optional comparison for
  direct actions, variable writes and sequences. Conditions are evaluated
  at dispatch or actual sequence start (including dequeue); v3 rule shape
  prevents older builds ignoring new conditions. RED old module lacked
  variable editor and gated dispatch. GREEN 61/61 native chat/sequence
  checks over three isolated OBS launches, including missing gate refusal,
  successful counter-gated action, restart persistence and changed
  condition while waiting preventing queued execution. Twelve variable
  unit checks, 48/48 native action API, strict Qt/libobs 149/149 plus
  rhythm-trigger. Evidence /tmp/timeline-vars-{red,final,unit,ctest,action}.log
  and /tmp/timeline-chat-trigger.QZEz7C. Integer-only collection scope,
  no per-viewer variables, nested branching or independent transaction
  durability; synthetic producer, collection switch not independently
  exercised. No production install or push.

- OBS native automation hotkeys (2026-12-03): eight stable frontend hotkey
  registration slots, explicit per-collection rule association, duplicate
  slot validation, version 4 local-trigger rule format. Shared dispatch,
  variables, conditions and sequence FIFO; atomically fenced GUI-thread
  handoff with at most one callback pending per slot, release ignored.
  RED old module lacked registration/editor and visibility action. GREEN
  70/70 native chat/automation checks over three isolated OBS launches:
  routed hotkey dispatch and persisted slot, unassigned no-op, deferred
  execution, editing cancellation, release rejection, cross-producer
  chat-to-hotkey FIFO, legacy migration. Native action regression 48/48,
  strict Qt/libobs 149/149, rhythm-trigger and 12 variable unit checks.
  Evidence /tmp/timeline-hotkeys-{red,final,ctest,action}.log and
  /tmp/timeline-chat-trigger.A2SLxt. Actual OS key capture, collection switch
  and Studio Mode transitions not independently probed. Synthetic chat
  producer; additional event families remain open. No install or push.

- Interval automation triggers (2026-12-03): version 5 timer rules with
  collection-local unique names, intervals 2–86400 seconds, one GUI-thread
  single-shot timer and monotonic deadlines, no missed-event replay.
  Reuse existing dispatch, conditions, variable updates and sequence FIFO.
  Editor/collection/Studio Mode/exit invalidation suspends timers; resume
  starts a fresh interval. RED old module lacked timer editor and delivery.
  GREEN 10/10 actual OBS timer checks across two isolated launches,
  including repeated visibility actions, editing suspension, no immediate
  catch-up and persisted timer rule; 70/70 existing chat/hotkey automation,
  48/48 native action API, 149/149 strict Qt/libobs, rhythm-trigger and
  12 variable checks. Evidence /tmp/timeline-timer-{red,green,chat,action,ctest}.log
  and /tmp/timeline-chat-trigger.HrI9dZ. Timer-specific queue/variable
  dispatch, late GUI stall, disabled rules and collection/Studio Mode
  transitions not independently probed. No install or push.
  Next reward consumer: inspected Chatterino12 8eaad2f95
  src/obs/{ChatEvent,TwitchRewards,KickEvent,ChatBridge}.hpp. Match
  live reward-redemption by provider/room and data.reward.id, require
  stable matching envelope id/data.redemptionId and freshness, reject
  canceled/ambiguous events, ignore userInput. Twitch broadcaster-owned
  EventSub subscription exists; Kick payload can omit IDs, fail closed.
  No reward consumer or authenticated provider qualification yet.

- Native channel reward automation (2026-12-03): version 6 collection-local
  rules match Chatterino12 reward-redemption by exact provider, channel
  and reward ID, intentionally authorizing any viewer redeeming that
  configured reward. Reject replay/stale/future/ambiguous IDs, canceled or
  unknown status, automatic reward/power-up fields; ignore viewer input.
  Stable event identity includes event type/provider/channel/ID; shared
  deduplication, cooldown, dispatch, conditions and sequence queue.
  RED old module lacked reward editor and delivery. GREEN 10/10 actual OBS
  checks over two isolated launches, Twitch and Kick normalized synthetic
  envelopes with exact placement changes, invalid-event refusal, duplicate
  suppression and persistence. Full regressions: 70/70 chat/hotkey,
  10/10 timers, 48/48 native actions, 149/149 Qt/libobs, rhythm-trigger
  and 12 variable checks. Evidence /tmp/timeline-reward-{red,final,chat,timer,action,ctest}.log,
  /tmp/timeline-chat-trigger.ttoyMO. Provider source inspected at
  Chatterino12 8eaad2f95. Real authenticated delivery, reward-triggered
  sequences/variables, and burst handling beyond existing bounded cooldown
  not independently qualified. No reward creation or fulfillment API,
  production install or push.

- Native OBS lifecycle automation (2026-12-03): version 7 collection-local
  rules for completed stream/recording/replay-buffer start and stop
  notifications. Exact event selector, one rule per event, GUI-thread
  deferred shared dispatch, existing cooldowns/conditions/variables/FIFO,
  no synthetic initial-state replay. RED old module lacked editor and
  actions even though actual local recordings succeeded. GREEN 16/16
  lifecycle checks across two isolated OBS launches; real recording
  start/stop mutations, persistence, suppression during editing, no
  catch-up; three nonempty MKV files verified. Full regressions: 70/70
  chat/hotkey, 10/10 timer, 10/10 reward, 48/48 native action API,
  149/149 strict Qt/libobs, rhythm-trigger and variable tests.
  Evidence /tmp/timeline-lifecycle-{red,final,ctest,chat,action,timer,reward,regression-status}.log
  and /tmp/timeline-chat-trigger.qOyf10. Streaming/replay events mapped
  but not independently exercised; no network stream started. Lifecycle
  sequence/counter paths, collection/Studio Mode transitions and output
  shutdown event order not separately qualified. No install/push.

- Visual automation workflow editor (2026-12-03): native editable
  Trigger → Condition → Action cards, contextual field rows, live
  draft labels, target tooltip, wide horizontal/narrow stacked scrolling
  layout, OBS theme inheritance. Tools menu renamed Timeline Automation
  Triggers; stable object names and existing rule schema/runtime retained.
  RED old module lacked the nodes; subsequent RED live label missing.
  Screenshot inspection revealed wrapped QFormLayout row geometry issue
  after trigger switching despite isVisible() passing; replaced node rows
  with explicit widget containers and inspected corrected wide/narrow
  screenshots. GREEN 14/14 actual OBS editor checks, including resizing
  and saved-rule execution. Full regressions 70/70 chat/hotkey, 10/10 timer,
  10/10 reward, 16/16 recording lifecycle, 48/48 native API, 149/149
  strict Qt/libobs, rhythm-trigger and 12 variable checks.
  Evidence /tmp/timeline-workflow-{editor-red,editor-final,refine-red,ctest,chat,action,timer,reward,lifecycle,regression-status}.log
  and /tmp/timeline-chat-trigger.5VY0rU/home/workflow-editor{,-narrow}.png.
  Fixed three-stage flow, not free-form node wiring or general branching.
  Only current Linux OBS theme visually inspected; other themes/platforms
  and physical keyboard navigation not independently qualified.
  No install or push.

- Conditional alternate actions (2026-12-03): optional false branch for
  visibility, saved sequence or integer update; missing/invalid variable
  is indeterminate, neither branch runs. Version 8 rule with validated
  baseVersion and strict alternate action schema; old builds reject it.
  Existing gate-only sequences retain start-time condition semantics.
  Branch choice is made at dispatch; queued selected sequences recheck
  the original result at start and refuse rather than reroute. Enabled
  branches' targets/files checked at save; reject rule documents above
  the existing 64 KiB load bound. Editor adds contextual If false controls.
  RED editor/branch effects missing; intermediate probe identified Qt
  JSON reference assignment losing baseVersion; fixed scalar extraction.
  GREEN 13/13 actual OBS checks over two launches: missing/false/true,
  alternate visibility/counter/sequence, queued condition-change refusal
  (admission and refusal also observed in logs), persisted branch.
  Regressions 70/70 chat/hotkey, 48/48 native API, 10/10 timer, 10/10
  reward, 16/16 lifecycle, 14/14 workflow editor, 149/149 Qt/libobs,
  rhythm-trigger and 15/15 variable checks. Evidence
  /tmp/timeline-branch-{red,debug,green2,final,ctest,chat,action,timer,reward,lifecycle,editor,regression-status}.log
  and /tmp/timeline-chat-trigger.hMSFID/home/automation-branches.png.
  Fixed topology, single comparison and two action branches, not arbitrary
  graph wiring; branch producer integration exercised via chat fixtures,
  not independently for all producer types. No installation or push.

- Compound automation conditions (2026-12-03): one to four comparisons,
  flat All/Any groups, strict leaf validation, all operands must be
  available even if another term determines the Boolean result.
  Reuse existing tri-state branch and queued-sequence recheck semantics.
  Version 9 with validated baseVersion; existing single and v8 rules
  remain compatible. Contextual condition editor controls and rule labels.
  RED 4 new Boolean result checks failed on old implementation; GREEN
  25/25 variable tests, 21/21 branch/compound OBS checks over two launches,
  including AND false/true, OR true, missing group refusal, restart
  persistence and rendered second comparison. Screenshot inspected.
  All existing integration scripts and CTest passed (149 Qt/libobs,
  rhythm, variables). Evidence /tmp/timeline-compound-{red,unit,final,ctest}.log,
  /tmp/timeline-compound-*.exit and /tmp/timeline-chat-trigger.v60Nnn.
  Flat groups only; no nested/mixed Boolean trees. Compound-specific
  queued sequence behavior shares verified recheck path but not separately
  exercised with a changing second term. No install or push.

- Ordered immediate action chains (2026-12-03): confirmed prior compound
  checkpoint 78df0d9 and database entry; added optional three follow-ups
  per primary/false branch (four total steps per chain). Exact visibility
  and integer Set/Add, ordered variable-store simulation and all-target
  preflight before writes; same-scope generation checks before each actual
  write, stop on refusal, no rollback or asynchronous sequence mixing.
  Native on-face Then editor, v10 wrapper retaining previousVersion;
  prior versions remain compatible. RED old editor/chain effects absent.
  GREEN 11/11 actual OBS checks over two launches: four ordered actions,
  counter order, alternate branch, overflow preflight, persisted chain,
  removed tail target refusing the first mutation. Evidence
  /tmp/timeline-chain-{red,green,final,ctest}.log and
  /tmp/timeline-chain-*.exit, /tmp/timeline-chat-trigger.bxntPB.
  All existing native suites passed (70 chat/hotkey, 48 actions, 10 timer,
  10 reward, 16 lifecycle, 14 editor, 21 branch), 149 Qt/libobs, rhythm,
  25 variable checks. Current editor uses bounded ordered groups rather
  than arbitrary graphs; sequence completion chaining, runtime partial
  failure injection and rollback remain unqualified/not supported.
  No production install or push.

- Sequence completion continuations (2026-12-03): primary or alternate
  saved timeline action may have up to three immediate visibility/counter
  follow-ups. Version 11 wraps existing rule shape, v10 immediate chains
  unchanged. Queue owns deferred natural-end callback, keeps its active
  slot through continuation, generation fences cancellation, preflights
  follow-ups at actual start and completion. Conditions hold at admission
  to playback; no branch switch at completion. Scheduler end is not proof
  all cues succeeded; skipped cues may still permit continuation.
  RED old editor hid follow-ups and no execution. GREEN 19/19 actual OBS
  checks over two launches: no early tail, natural completion, cancellation,
  rerun, FIFO ordering, restart, removed target/replacement refusal and
  start preflight. Intermediate regression caught mutable Qt JSON lookup
  inserting an absent kind for legacy visibility-only chains; corrected
  with non-mutating value lookup. Final corrected build: 19 tail, 11 chain,
  21 branch, 70 chat/hotkey, 48 action, 10 timer, 10 reward, 16 lifecycle,
  14 editor, 149 Qt/libobs, 25 variable checks and rhythm suite passed.
  Evidence /tmp/timeline-tail-{red,final,compat-chain,compat-ctest}.log,
  /tmp/timeline-tail-compat-*.log and *.exit, and isolated OBS evidence
  roots printed by each native script. Tail integration via primary
  visibility follow-up; alternate and variable-specific tails share
  implementation but not independently probed. No arbitrary async chain,
  cue-level completion guarantees, rollback, install or push.

- Verified sequence cue completion (2026-12-03): unattended headless
  playback tracks successful start/ending writes and completed ramp
  endpoints, verifies exact visibility/filter control state and typed
  numeric/text readback, latches failure, and excludes muted cues.
  Superseded/incomplete ramps cannot certify full completion. Queue
  continuations require natural end and all required cue outcomes; failure
  suppresses continuation without blocking subsequent queued sequences.
  Ordinary nested timeline executor unchanged. Existing v11 behavior
  intentionally strengthened without schema migration. RED injected
  removal of a late cue target after admission: prior module incorrectly
  executed the valid follow-up. GREEN 27/27 tail checks across two OBS
  launches, successful typed parameter/rotation ramp, explicit visibility
  and filter ending, muted cue, late missing target suppresses tail,
  stale-tail preflight, FIFO, cancellation and persistence. All native
  regression scripts passed: 70 chat/hotkey, 48 native actions, 10 timer,
  10 reward, 16 lifecycle, 14 editor, 21 branch, 11 immediate chains;
  149 Qt/libobs, 25 variable checks and rhythm. Evidence
  /tmp/timeline-cue-outcome-{red,green,final,ctest}.log,
  /tmp/timeline-cue-outcome-*.exit and /tmp/timeline-chat-trigger.lwxsbK.
  Readback verifies OBS control state, not rendered/audio effects or
  future state. Text-specific continuation, superseded ramp failure,
  detached filter during playback and readback mismatch injection not
  independently probed. Added per-sample readback cost not benchmarked.
  No rollback, production install or push.

- Sequence failure recovery (2026-12-03): optional up to three immediate
  visibility/counter actions on incomplete natural playback, independently
  for primary and alternate sequence branches. Version 12 wraps prior
  schema with outcomeVersion; earlier rule formats unchanged. Queue passes
  verified outcome while retaining slot and generation fencing. Only
  natural-end cue failure selects recovery; admission refusal, expiry,
  cancellation and failed success continuation do not. Recovery preflight
  at use, no rollback. RED missing recovery editor on previous module.
  GREEN 30/30 native recovery-mode checks, including normal success,
  cancellation suppression, late cue removal selecting recovery instead
  of success, persistence and prior FIFO checks. Normal legacy tail
  mode 27/27. All other suites passed (70 chat/hotkey, 48 native actions,
  10 timer, 10 reward on isolated retry, 16 lifecycle, 14 editor, 21 branch,
  11 chain, 149 Qt/libobs, 25 variable checks and rhythm).
  Parallel reward test assertions all passed but restart exit 134 with
  double free/corruption after module unload; isolated retry exit 0 on
  both launches. Cause unassigned, not evidence of a fixed shutdown bug.
  Evidence /tmp/timeline-recovery-{red,green,final,ctest,reward-trigger,reward-retry}.log
  and /tmp/timeline-recovery-*.exit. Alternate-branch and counter-specific
  recovery share implementation, not independently probed; no general
  async chaining, arbitrary failure routing or rollback. No install/push.

- Isolated automation qualification (2026-12-03): recovered actual
  mixed-plugin crash PID 2222351 from systemd coredump; SIGABRT stack
  libc free -> vertical-canvas.so+0xa6a56 -> obs_module_unload
  vertical-canvas.so+0x3ff2f -> obs_shutdown. This locates the detected
  corruption, not necessarily the original corrupting write. All reward
  assertions passed before that abort. Fresh HOME alone did not isolate
  system-wide modules; OBS_PLUGINS_PATH experiment added duplicate
  built-ins without excluding the third-party modules. Reused existing
  macro-layout bwrap pattern with small copies of allowlisted system
  built-ins and verified actual loaded-module inventory for every launch.
  New helper defaults to isolated Linux runtime, fails closed without
  bwrap or required built-ins; explicit mixed-plugin opt-out. No installed
  module modified. First allowlist omitted rtmp-services and OBS timed
  out at startup; corrected before final qualification.
  GREEN all 10 automation/action-registry run modes, 247 behavioral
  assertions across 19 OBS launches, all exits 0 and each reports
  Number of memory leaks: 0 (OBS allocation counter, not sanitizer proof).
  Six inventory-guard checks passed, actual prior contaminated logs
  rejected. Logs /tmp/timeline-isolation-final-*.log and .exit files,
  clean reward root /tmp/timeline-chat-trigger.UksOhM. Captured crash
  root /tmp/timeline-chat-trigger.8fGzU3 and coredump PID 2222351.
  Production mixed-plugin corruption root cause remains unresolved.
  Preexisting frontend callback-removal warnings remain even in clean
  launches. No production runtime changes, installation or push.

- Frontend exit lifecycle (2026-12-03): local OBS upstream inspection
  (obs-ui-augment/build/upstream-inspect/OBSBasic.cpp:2042) confirms EXIT
  precedes frontend API retirement. ChatTriggers, RhythmTriggers,
  TimelineDock, module macro callback and automation native probes now
  distinguish host exit from ordinary early destruction. Removed rhythm
  owner destruction during callback dispatch; synchronous dock stop,
  nested cancellation, recording commit and final save at EXIT; fence
  queued playback hotkeys/collection save and invalidate transport.
  RED actual isolated reward warning guard failed with eight late
  callback-removal errors. Intermediate build reduced errors to one.
  Diagnostic interposer forwarded every call and captured remaining
  caller in OBS executable +0x25a548/+0x25a8a5 during widget destruction,
  not Timeline/probe. Guard allows at most one late event warning and no
  late save warning; warning remains visible. Guard tests 9/9, native
  247/247 across 19 isolated OBS launches; strict CTest 3/3 including
  Qt/libobs 149/149, 25 variable checks and rhythm.
  Evidence /tmp/timeline-shutdown-{red,green,trace,ctest}.log,
  /tmp/timeline-shutdown-final-*.log and .exit, trace root
  /tmp/timeline-chat-trigger.EQW83b, final reward
  /tmp/timeline-chat-trigger.IJRBjo. No claim of original vertical-canvas
  heap corruption fix, no sanitizer qualification, active-playback
  shutdown not separately stress-tested. No production install/push.

- PR #11 P1 rhythm configuration preservation (2026-12-03): actual OBS
  RED malformed payload overwritten on ordinary collection save. Keep
  rejected bytes verbatim, disable all rejected rules, validate entire
  version-1 object before activating, warn in editor and label Save as
  explicit replacement. Cancel preserves payload. Eight isolated OBS
  launches covered malformed, oversized, future version, invalid entry,
  Cancel, explicit replacement and valid round trip (all passed).
  Evidence /tmp/timeline-rhythm-persistence-{red,green}.log.

- PR #11 follow-up: reviewer alleged missing-key null pointer crash.
  Local libobs/Qt probe returned an empty non-null string for missing
  and wrong-type keys; explicit QByteArray(nullptr) also safely produced
  a null/empty array. No reproduced crash; restored single-read explicit
  guard defensively and added missing-key collection regression.
  Nine isolated OBS launches passed all eight persistence cases;
  strict CTest 3/3. Latest prior GitHub CI formatting passed, macOS
  exposed four more QJsonArray iterator warnings in aitum-action.h;
  changed those four to by-value QJsonValue. OBS33 Linux runtime
  timeout still outstanding. Evidence /tmp/timeline-pr11-followup-*.log.

- Shared curve UI (2026-12-06): use HyperDSP's identical Qt-only
  CurveCanvas at 7f760ac in the timed parameter cue editor. Sample
  MacroParameter::rampValue at 65 normalized times; preview tracks
  easing and end value, including descending and constant ramps.
  No schema, scheduler, Macro Strip binding or execution changes.
  Focused native Qt/libobs ramp test covers quarter/three-quarter
  midpoint, constant and descending previews; full local CTest 3/3
  (149 Qt/libobs checks, zero failures/skips). clang-format 18
  check passes; hosted clang-format 19 and native OBS visual
  qualification for Timeline remain open. Built module not installed
  because the current feature branch has concurrent work; no push.

- Creative broadcast feature F-06 (2026-12-06): linked Macro Strip knobs/sliders
  drive their primary plus up to four independent numeric OBS parameters,
  with whole-percent start/end, inversion and four response curves. Reuses
  exact bindings, existing property schema and 80 ms coalescing; passive
  readback does not drive followers. Validates all targets before dispatch;
  independent OBS writes are not transactional. Automation records individual
  successful writes. Explicit linked serialization fails closed in older readers.
  RED reproduced absent linked-knob support; GREEN focused knob and nested
  editor regressions; strict Qt/libobs 151 passes, zero failures/skips, CTest
  3/3. Real isolated OBS32 native Color Source probe 7/7 on build, install
  stage and actual installed module (three parameters, two sources, inversion,
  passive readback and missing follower). Installed matching SHA-256
  dfd5f13f43920b87de9d9440d83ae634ea8f1bd08703be462b99fe65dd148360
  atomically to both existing module paths while OBS was closed; retained
  previous binary in build_x86_64/linked-macro-backup.elH9gg. No ordinary
  profile edits, restart or push. Actual HyperDSP/HyperShader/Framerot provider
  combinations, hardware MIDI/OSC control, audio-rate smoothing and shared
  external modulation remain separate gates. Existing unrelated dirty native
  automation scripts and CHAT_TRIGGERS.md were preserved.

- F-06 companion qualification: real installed Timeline, HyperDSP Stereo,
  HyperShader Ripple Glass and Framerot loaded together under isolated OBS32.
  Added tests/native/run-linked-macro-companions.sh and its native probe.
  Initial fixture exposed a shader path outside the isolated asset root;
  corrected the fixture without relaxing shader security. Two successful
  runs after correction; final 10/10 checks, measured DSP side-energy fraction
  0.001279 to 0.718669, shader compile-ready/render-active, codec worker
  75/75 completed, zero drops/errors. Verified midpoint curves, UUID rename
  persistence, detach refusal and reattach recovery. Codec worker activity
  is not a pixel-level proof of the wet/dry blend. No performance certification
  (software GL fixture), hardware MIDI/OSC or external modulation verification.
  Exact installed binaries unchanged. No ordinary profile changes or push.

- F-17 Crowd Conductor (2026-12-06): added session-armed Tools dialog and
  GUI-thread consumer of the existing chatterino7_chat_event_v1 bridge.
  One scoped room, distinct provider IDs with resolved emote fragments,
  8-second window, 5 Hz smoothed linked-control writes, bounded dedup with
  flood refusal, moderation, manual/external takeover and target/lifecycle
  disarm. No automatic arming, new transport, or credentials. Counts all
  emote participants, not same-emote chorus. Silence returns toward configured
  low; disarm leaves current settings. Independent writes not transactional.
  RED absent activity implementation, GREEN 19 deterministic assertions;
  CTest 4/4 (151 Qt/libobs passes, no failures/skips). Native OBS32 probe
  9/9 on build, staged and installed binary, synthetic bridge events drive
  real linked Color Source parameters, expiry, manual takeover and target loss.
  Removed redundant post-load constructor during review. Installed SHA-256
  e24555a1c450a6b6d2fb538e7da6f101dfaf121fc4efe6d38f1d3a2b704ab220
  in both existing module paths; rollback build_x86_64/crowd-backup.2OVUeg.
  Actual authenticated provider events and audience-to-three-companion
  chain in one run are not yet verified. No profile changes, push, or
  separate Chatbus/Overlay Kit changes. Preserved unrelated pre-existing
  native test cleanup edits.

- F-17 shared audience observation: exports timeline_audience_envelope_v1
  using the canonical Synapse header (byte-identical snapshot in
  src/shared-synapse). 32-byte caller-owned record, 750 ms monotonic
  expiry, bounded participant count and normalized level, per-arm session
  identity, try-lock reader, no private chat fields. Idle/decay heartbeat
  at 5 Hz; manual/lifecycle/target loss clears observation. Native red
  confirmed missing export; green staged and installed OBS32 probes 20/20,
  including worker-thread reader and invalidation/rearm. Installed
  SHA-256 75706d2cf0f2b6a3d6cef53919d638f14dd7aef37a363cea620867664fe7f80e,
  rollback build_x86_64/audience-backup.ULGgQw. No normal profile edits.
  Direct shader/DSP/browser consumer integration and real provider events
  not yet qualified; this is the shared producer/SDK checkpoint.

## Authored music intent bridge (2026-12-06)

Session-only validated Rhythm Fighter intent track under Timeline settings.
Existing transport publishes eight cue envelopes with shared heartbeat,
optional native read ABI. 5/5 CTests; real 1110-cue corrected export
parser probe; real HyperShader 37-check probe passed, authored blue
channel 183 versus 76 baseline at 90 BPM. Remaining: actual audio sample
clock, Sound stems, HyperDSP macro routing, playback identity and other
cue consumers. No install/push. Concurrent chat-trigger docs/scripts
were deliberately excluded.

## Local media clock follow-up

Added session-only source picker for the musical transport and intent
heartbeat. Local ffmpeg_source, 100% speed, UUID and local_file path
binding; missing/stopped/changed sources unavailable, no silent scheduler
fallback. Automation scheduler unchanged. RED real OBS probe against
previous build failed new binding checks. GREEN actual local WAV media
playback + HyperShader transport probe 50/50, including authored beat
pixel 168 versus 76 nominal blue lane, playback, pause, forward/backward
seek, changed file, explicit rebind, speed rejection/recovery, stop,
removal and scheduler isolation. Timeline CTest 5/5. No installation or
push; existing unrelated native test cleanup edits excluded. Media
clock is not hardware sample-accurate; file-to-cue identity is manual.
Next: semantic macro/transition routing and live Sound-derived events.

## 2026-12-06 — Installed local media clock provider

Qualified committed runtime 2a1b8aa in the existing configured build:
5/5 CTest groups (42.56 s), 50/50 real local WAV clock/HyperShader
checks using committed a811581 fixture. Previous installed producer
lacked timeline_music_intent_v1; current build exports it. Updated
both existing Timeline module layouts only, backed up prior bytes,
verified local loader dependencies and repeated installed-pair tests:
50/50 transport (play, pause, seek, speed/file identity, fallback,
scheduler isolation) and 14/14 Crowd Glow audience checks.
Installed SHA-256
66a2c5c1351f8a679b29fa563f8e623c5b4e685e26eb1f8acecd94222e414cde.
Receipts and rollback: Windows AI-Storage wake-probe.Gay4nj/
timeline-clock-deploy-20261206. Test profiles archived and retired,
temporary module/fixture copies removed. No live profile or settings
changes. No new HyperShader binary, hardware sample-accuracy claim,
automatic cue identity binding, branch merge or push. Concurrent
native test cleanup and further shader modulation work excluded.

## Production Morph native checkpoint

Tools action runs a session-only morph from actual current primary and
follower readbacks to a chosen linked position, one 80 ms monotonic
clock, numeric endpoints and existing easing. Shares linked choice
resolution with Crowd Conductor, validates all lanes before each sample,
manual/external/schema/lifecycle abort, refuses competing armed Crowd
Conductor and main Timeline playback/recording. Sequential writes, no
rollback/atomic or frame/sample-sync guarantee. Native 24/24 built,
staged and installed; staged Crowd+Chatterino 28/28; strict CTest 5/5
(151 Qt cases no skips). Installed SHA-256
fa177665a3d9bdf1b9f3cb55ebe8acc864bd801ba71dc6afcd54a93ff32df847
both Timeline module layouts. Rollback and logs archived to Windows
AI-Storage/archives/timeline-production-morph.w7Qx16. Existing normal
profile and unrelated working-tree changes preserved. See
docs/PRODUCTION_MORPH.md. Next: shared progress observation and bounded
overlay presentation integration; persistent look pairs/scheduled cues
remain future work.

## Production Morph A/B checkpoint

Shared browser progress checkpoint committed across Timeline 84a7ca4,
Overlay Kit 52ef2be, Renderloom a50ebd8. Reusable per-linked-control
A/B slots now capture independent numeric readbacks (including scene
item placement), optional explicitly authored browser opacity. Atomic
per-collection/control slot files, schema fingerprint and browser
identity guard, corrupt evidence preserved. Native OBS32/CEF 50/50
built/staged/installed; strict CTest 5/5. Installed SHA-256
33e4b7992104480f5ff614f721815c164e7a0a2c127caaa5faaa6f12a192d7e1
both layouts. See docs/PRODUCTION_MORPH.md. Restart persistence not
separately qualified; next scheduled group cue and internal Overlay
Kit stage geometry morph. No public deployment or push.

## 2026-12-07 — Automation variable inspector

Expandable, read-only collection-local integer snapshot in Condition node.
Automation is suspended while editing; corrupt storage remains disabled
and preserved. RED isolated workflow probe failed on missing inspector;
GREEN workflow 14/14, native chat/restart/legacy 70/70, strict CTest 5/5.
No schema changes or install. Concurrent native runner cleanup excluded.
Next: UUID-scoped native media playback triggers, with lifecycle fencing.

## 2026-12-07 — Native media playback triggers

Added source UUID-scoped playback started/ended rules to existing automation.
Bound native signals, queued GUI dispatch, weak source references, state
validation and editing/collection/Studio Mode fencing. RED native probe
failed missing editor; GREEN 12/12 actual FFmpeg media and restart checks,
including manual stop, unrelated signals, rename, editing and no catch-up.
Strict CTest 5/5, workflow 14/14, output lifecycle 16/16. New runner
rechecked after making scratch cleanup independent of unrelated edits.
See docs/MEDIA_EVENTS.md. Other media providers not independently qualified;
rapid replacements can be conservatively dropped. No installation or push.

## 2026-12-07 — Streaming Media Source interoperability

Isolated actual OBS with Timeline 4398807 and Streaming Media Source
Windows-drive build (f7a31cf checkout), public YouTube video and bundled
extractor runtime: native cross-plugin checks 7/7, process exit 0.
Manual stop never fired completion; replay and near-end seek reached
natural end and Timeline changed the target scene item. Auto-advance
and recovery disabled. Built-in FFmpeg media-event regression 12/12
after extending the probe. No production changes required, no install
or push. Added reproducible network probe and updated MEDIA_EVENTS.md.

## 2026-12-07 — Media automation queue advancement

Extended the existing Streaming Media Source probe with a second public
YouTube URL and auto-advance. Actual OBS checks 8/8: initial start,
manual stop, restart, near-end seek, next item playing with queue
consumed, and prior completion action applied. Exit 0. Existing
production behavior sufficient for this case; no production changes.
Rapid replacement timing remains conservatively fenced, not guaranteed.
Recovery and audio-only integration remain unqualified.

## 2026-12-07 — Viewer counters and local leaderboards

Standalone version-13 chat/reward counter rules, stable provider viewer ID,
collection/provider/channel-login/metric namespaces, integer bounds and
4096-entry capacity; top-50 inspector, 128-event batch, session dedupe and
generation fencing. No wildcard authorization for OBS actions. Existing global
variables unchanged. RED missing store/editor; GREEN eight storage checks,
eight actual OBS event-contract/editor/restart checks, workflow 14/14,
reward 10/10 and strict CTest 5/5. Native test uses generated normalized
events, not a live provider; dedupe not durable exactly-once, no bulk grants,
viewer conditions/chains, chat replies or public overlay. Documented in
docs/VIEWER_COUNTERS.md. No install or push.

## 2026-12-07 — Automation inspector

Added a separate modeless native Tools window with a 500 ms read-only
snapshot, fixed-label session counters and 100 noteworthy outcomes, without
pausing automation or retaining payloads/identities. Existing receipt,
dedupe, gates, viewer batches, action and sequence result paths instrumented;
admission distinct from reported completion, not a full sequence lifecycle
journal. RED existing viewer test fails absent inspector; GREEN native viewer
8/8, chat/restart/legacy 70/70 including inspector assertions. Existing
unrelated runner/doc edits left untouched. No cross-process Overlay Kit or
Synapse bridge, live provider qualification, install or push. See
docs/AUTOMATION_INSPECTOR.md.


## 2026-12-08 — Macro Strip control history and duplication

Reused the existing per-strip history for full control-configuration
snapshots, 32 session-local edits. Duplicate control/grid inserts after the
original and renews assigned cell IDs while retaining targets and appearance.
Undo/redo includes add/delete/rebind/label/grid/order/spacing changes; does
not apply OBS actions or copy separate Production Morph slots. Workspace
imports clear history. RED missing grid duplication menu; GREEN focused
Qt/libobs duplicate/history and layout drag tests, strict CTest 5/5.
Actual isolated OBS32 native layout probe 39/39 + 9/9 restart checks,
including duplicate scene switching without firing on copy, undo/redo and
restart persistence. No ordinary profile changes, installation or push.
Remaining Macro Strip work: action state feedback, momentary controls,
multi-row layout, direct morph controls and other roadmap entries.

## 2026-12-08 — Macro Strip live action feedback

Implemented roadmap #31: theme-aware solid matching-state and dashed
unavailable rings on scene switches and exact scene-item visibility /
attached-filter enabled actions, including assigned grid cells. Read-only
250 ms per visible dock, maximum 16 widgets per tick; hidden docks and
collection lifecycle transitions suspend updates. No configuration writes
or action dispatch from readback; legacy ambiguous bindings and unsupported
actions remain neutral. RED missing active state; GREEN strict CTest 5/5,
including scene changes, exact item/filter changes, missing targets, filter
rename and lifecycle fencing. Isolated OBS32 native layout probe 41/41
plus 9/9 restart checks, including external scene switching and changed
button raster. No ordinary profile edits, installation or push.

## 2026-12-08 — Responsive Macro Strip rows

Implemented roadmap #39 as opt-in responsive horizontal flow. Grip/control
pairs stay together; resizing and toggling wrap retain existing live widget
instances. Vertical overflow scrolls; horizontal overflow remains available
for a single oversized control. Cross-row drag uses nearest row and center,
Shift-drag changes spacing, and existing control history restores order.
Wrap preference persists per strip and follows detached strips. Vertical
strips remain single-column; freeform positioning is not implemented.
RED missing wrap menu; GREEN focused width/scroll/reorder/undo/persistence
regression and strict CTest 5/5, 154 Qt/libobs passes, zero skips. Actual
isolated OBS32 native probe passed 44/44 plus 9/9 restart checks, including
narrow/wide floating dock reflow and existing compact/grid/scene actions.
No production profile edits, install or push. Remaining: momentary/latching
actions and direct A/B morph widgets, plus other accepted roadmap entries.


## 2026-12-08 — Momentary/latching actions and direct A/B controls

Completed the five-feature Macro Strip continuation. Exact visibility /
filter actions and assigned grid slots have persisted Click, Hold and Latch
modes. Hold uses the real initial state, restores on release/hide/disable/
ungrab/lifecycle when the held state remains current, and excludes competing
holds on the same target. Unsupported actions stay click-only; no name fallback.
Direct A/B morph widgets bind a linked control ID with persisted duration/curve
and recall its saved slots through the existing guarded morph engine. Capture
and stop remain in Tools; concurrent starts refuse. New control encodings
reject in older readers rather than becoming legacy actions.

Both feature regressions failed before implementation and passed afterward.
Strict CTest 5/5, 156 Qt/libobs passes, zero failures or skips. Isolated real
OBS32 companion probe 50/50 including direct A/B across HyperDSP, HyperShader,
Framerot and placement, exact filter hold/latch, codec 341/341 zero errors/drops.
Isolated native layout probe 44/44 plus 9/9 restart checks. Optional CEF
fixture and other OS acceptance not rerun for this checkpoint. No normal
profile changes, installation or push. The broader roadmap (custom ranges,
opt-in hotkeys, search, scheduled group cues) remains separate.
## 2026-12-11 — Linked-control hot-path optimization (new audit E-22, partial)

Production Morph and Crowd Conductor now check a single linked control against
its canonical serialized record, scanning live active-strip and saved inactive/
individual definitions rather than serializing the entire workspace. Missing
and duplicate linked IDs still fail closed. No change to live property schema
validation or persisted format. Single-record JSON encoding and linear lookup
remain; a zero-serialization revision registry is not yet implemented.

OBS32 Linux build passed. New lookup regression initially failed to compile
because the API was absent, then passed; strict Xvfb CTest 5/5 (43.33 s),
157 Qt/libobs passes, zero failures/skips. Native morph/crowd timing and
performance measurements not run. No installation or push. E-21 remains
open: dynamic property mutation must remain fail-closed.

### E-22 follow-up — revision-aware linked-control index

Replaced repeated single-control serialization with a GUI-thread-only hash
index of canonical records, rebuilt lazily after workspace mutations. Model
revision includes silent setButtons/clear; detached definition edits,
add/remove/rollback and import invalidate the owner index. Existing exact
record comparison and duplicate-ID refusal are unchanged. No steady-state
serialization or linear lookup in morph/crowd validation; cold index rebuild
still encodes linked controls, and dialog choice enumeration is unchanged.
New revision test failed to compile on prior API; focused revision/lookup
tests passed, including detached edits/removal, silent bulk operations and
reload. OBS32 Linux build, strict Xvfb CTest 5/5 (43.53 s), 158 Qt/libobs
passes, zero failures/skips. E-22 steady-state objective implemented;
native timing/profiling and E-21 remain open. No install or push.

### E-21 — operation-scoped property schema reuse

A provider's get_properties can depend on internal state; OBS video updates
can be deferred and update_properties is explicitly signaled by providers.
Do not use a cross-tick TTL or notification-only cache for arbitrary providers.
Reuse a fresh schema per resolved source in synchronous linked-value mapping
and morph lane preflight; same-source XY validates both axes against one
fresh schema before its single settings patch. Separate writes still resolve
and validate live properties. Morph preflight keeps a stable lane snapshot
and checks the generation after provider calls.

RED: real libobs probe measured two property enumerations for same-source
linked mapping; GREEN: one enumeration for mapping, batch describe, and
same-source XY, and silent property disappearance refused by the next
preflight and by both individual and paired writes. Strict OBS32 Linux Xvfb
CTest 5/5, 159 Qt/libobs passes, zero failures/skips (43.58 s); final morph
generation guard compiled into the plugin. Native morph timing, provider
specific cross-tick cache eligibility, and other platforms remain unverified.
No normal profile changes, installation or push.

### E-41 — typed legacy decoder and action dispatch (checkpoint)

Moved legacy rule validation into automation-rule.cpp and decode versions
1–13 into typed trigger, action, comparison, condition and outcome-chain
structures. Queued dispatch and chain preflight/application now consume
typed actions; unknown action kinds cannot fall through to visibility.
Reject conflicting explicit action kinds in v1 visibility rules. Preserve
the existing JSON storage envelope, invalidSaved_ raw-byte recovery and
editor format; no scene collection migration or new persistence version.
Trigger matching and viewer-counter admission still use the legacy JSON
records; next step is a validated typed rule collection at load/edit
boundaries and typed trigger matching, followed by E-42 action expansion.

RED: missing typed API. GREEN: 20 migration assertions including versions
1–13 and malformed wrappers. OBS32 plugin build; strict Xvfb CTest 6/6,
159 Qt/libobs passes, no failures/skips. Isolated real OBS branch/compound
probe initial+restart 21/21 assertions; tail/recovery probe initial+restart
30/30 assertions. These cover branch selection, missing variables, queue
admission, sequence completion, cancellation, failure recovery and saved
rule restart. Other native trigger families and platforms not rerun yet.
No install or push.

### E-41 — typed rule collection and trigger matching

RuleCollection now validates and decodes all records at the load/edit
boundary, atomically replacing both typed rules and original legacy JSON.
Runtime trigger matching (social, reward, hotkey, timer, lifecycle, media),
viewer admission and dispatch use the typed rules without repeated legacy
decoding. Duplicate identity rules and invalid replacements are refused;
the legacy editor and persistence envelope and invalid raw recovery remain.
RED missing collection API; GREEN 34 migration/collection assertions.
OBS32 build and strict Xvfb CTest 6/6, 159 Qt/libobs passes, zero skips/fails.
Isolated native OBS: chat/hotkey/legacy 70, viewer 8, reward 10, timer 10,
lifecycle 16, media 12, branch 21, tail/recovery 30, Streamer.bot 9:
186 assertions passed in total. Successful scratch directories removed.
E-41 runtime migration complete; new persistence schema not required for
this checkpoint. Next E-42 action vocabulary. No install or push.

### E-42 — direct filter action (first verified slice)

Automation editor, typed decoder and dispatcher now support exact
owner/filter UUID enable/disable in primary and alternate actions,
ordered follow-ups and playback completion/recovery chains. Shared
target pickers restrict the choices to the current action domain.
Dispatch reuses filter.enabled.set in the native action registry; chain
preflight refuses an unavailable filter before touching earlier targets.
Existing rules remain readable. New filter actions extend the accepted
legacy action vocabulary; older builds cannot execute those rule sets.
The E-41 flat on-disk AST remains a separate migration, not completed
by the typed runtime conversion.

RED missing filter action enum; GREEN 42 rule assertions (8 added).
OBS32 Linux build and strict Xvfb CTest 6/6, 159 Qt/libobs passes,
zero skips/fails. Final isolated real OBS filter probe 8/8, chat/legacy
70/70 and branch 21/21. Filter recovery decoding is tested; a dedicated
native filter recovery sequence is not yet qualified. Scene switches,
parameter sets, morph recalls and media actions remain E-42 work.
Successful probe scratch directories removed. No install or push.

### E-42 — direct parameter actions

Added Set parameter value to primary/alternate/follow-up/recovery actions
using the existing defined-parameter picker and canonical cue payload.
The runtime maps configured source/filter properties, transforms and mixer
values to the existing checked native registry; chain preflight verifies
live schema and ranges. No external cue files or chat-supplied values.
Text is capped at 512 UTF-8 bytes; this is a point write, not a ramp.
RED missing action kind/payload; GREEN 49 rule assertions (7 added).
OBS32 build and strict Xvfb CTest 6/6, 159 Qt/libobs passes, zero skips/fails.
Real OBS filter-property editor, primary/followup/alternate/restart/stale
chain probe 9/9; existing filter enable probe 8/8. Dedicated direct mixer,
transform, text and recovery runtime qualification remains outstanding.
Initial probe selected the wrong mode; fixed registration and reran twice.
Success scratch directories removed; initial failed harness evidence retained.
Next E-42 scene/media/morph actions; E-41 flat storage migration remains.
No install or push.

### E-42 — direct scene switching

Added Switch scene to primary/alternate/follow-up/recovery actions.
Exact scene:v1:UUID resolves only frontend-listed scenes in the current
collection. The native action registry exposes scene.switch, refuses
Studio Mode and checks the selected scene identity after the write.
Uses the current OBS transition unchanged, not transition completion or
temporary transition overrides. Name-only and stale UUID targets refused.
RED missing scene action enum; GREEN 56 rule assertions (7 added).
Linux OBS32 build, strict Xvfb CTest 6/6 and 159 Qt/libobs passes.
Native scene editor/primary/alternate/follow-up/rename/restart/stale
10/10; action registry 53/53 including Studio Mode refusal.
Dedicated scene recovery and transition-completion tests not performed.
Native API and automation docs updated; successful scratch removed.
Next E-42 media controls and morph recalls; E-41 flat storage remains.
No install or push.

### E-42 — direct media controls

Added Control media with exact source UUID and restart, pause, resume,
stop or seek (0–86400000 integral ms). All primary/alternate/follow-up/
recovery slots supported. Shared spec validates editor and native registry.
Seek requires positive known duration and position within it at dispatch.
OBS media callbacks return void, so successful media.control explicitly
returns submitted; automation traces distinguish submission from applied
synchronous state. No playback completion guarantee or blocking wait.
RED missing media action enum; GREEN 69 rule assertions (13 added).
OBS32 Linux build, strict Xvfb CTest 6/6 and 159 Qt/libobs passes.
Real FFmpeg fixture playback, pause/resume, seek, stop, chain, conditional
alternate and restart 13/13; native action registry 60/60; existing native
media event regression 12/12. Early test attempts exposed sparse keyframes
and asynchronous stop/restart settling; fixed fixture/readiness, not
weakened seek assertion. Failed test scratch evidence retained.
Direct media-as-follow-up/recovery and companion streaming source not
separately runtime-qualified. Docs updated. Next E-42 morph recalls,
then E-41 flat persistence schema and remaining audit work. No install/push.

### E-42 — Production Morph recall actions

Added Recall production look in primary/alternate/follow-up/recovery slots,
with exact linked-control ID, existing saved A/B slot, duration 250–30000 ms,
and four existing curves. Native morph.recall uses the same checked engine
as Macro Strip A/B buttons, returns submitted rather than completion.
Dry-run preparation revalidates live bindings/schema and saved browser
identity without starting a morph; runtime checks busy/ownership/scope.
At most one morph per immediate chain; follow-ups do not wait for completion.
Added generation checks around startup and final lane readback.
RED missing Morph kind; GREEN 79 rule assertions (10 added). OBS32 Linux
build, strict Xvfb CTest 6/6 and 159 Qt/libobs passes; final native isolated
two-filter A/B capture, intermediate/endpoint, primary/alternate/follow-up,
busy/missing-target, manual widget and native API tests 20/20 across restart.
First native fixture rejected invalid mapping percentages; corrected fixture.
Successful scratch removed; failed evidence retained. Dedicated morph
recovery and companion/browser regressions not rerun. No install or push.
E-42 five requested action families implemented. Next E-41 flat persistence
schema migration, then remaining audit priorities.

### E-41 — flat rule persistence and stable IDs

Version 3 envelope / schema 2 rules now serialize typed trigger, optional
condition, primary/alternate and success/failure chains, stable UUID and
fixed 1000 ms cooldown at unchanged timeline_chat_trigger_v1 key.
Legacy singleton v1–v13 and v2 envelope migrate; unknown root/row/schema
and duplicate identities fail closed. Unknown legacy metadata remains
inert and survives edits. Oversize migration retains the original valid
legacy document and active rules; new saves must fit 64 KiB / 32 rules.
Unreadable documents retained verbatim; replacing them requires explicit
editor confirmation. UUIDs persist across trigger edits. Editor drafts
still use a compatibility projection; full typed widget binding remains
a separate refactor. No new configurable cooldown semantics.
RED missing persistence API and later unknown-schema regression;
GREEN 113 rule assertions, all 13 historical versions, all new actions,
metadata, atomic rejection, near-limit and stable identity cases.
Final OBS32 build and strict Xvfb CTest 6/6, 159 Qt/libobs passed.
Final native chat/hotkey/legacy/edit/unknown 75, tail recovery 30,
viewer 8, reward 10, timer 10, lifecycle 16, media event 12, Streamer.bot 9,
filter 8, scene 10 = 188 passed. Earlier migration build branch 21,
morph 20, media control 13, parameter 9 = 63 more. Native editor preserves
UUID after command change; mixed-schema valid JSON retained byte-for-byte,
no actions executed. Successful scratch removed by runners.
Docs updated. No install/push. Next: typed editor boundary or E-02
collection-bound timeline bank, per audit priorities.

### E-41 — typed rule editor boundary

Editor drafts, follow-up and recovery widgets, target availability checks,
labels and save now operate on typed Rule/Trigger/Action/Condition values.
Removed editorRecord legacy wrapper projection and redundant raw records
cache. RuleCollection atomically validates typed replacements through the
canonical schema; legacy migration remains at load boundary. UUID and
inert metadata survive edits. UI layout and saved schema unchanged.
RED missing typed replacement API; GREEN 120 rule assertions (7 new),
including viewer isolation, alternate/recovery constraints, unknown enum
refusal and stable IDs. Linux OBS32 build, strict Xvfb CTest 6/6,
159 Qt/libobs passes. Native chat/hotkey/legacy/edit/unknown 75, workflow
editor 14, branches 21, tail 27, recovery 30, viewer 8, reward 10, timer
10, lifecycle 16, media event 12, Streamer.bot 9, filter 8, parameter 9,
scene 10, media control 13, morph 20 = 292 assertions across 16 runs.
Final formatting-only build and focused rule tests passed. First plugin
build exposed one remaining legacy event-label lookup; corrected before
native tests. No install/push. E-41 and E-42 implemented. Next E-02
collection-bound timeline storage; inspect legacy global timeline file
and collection save/load lifecycle before changing persistence.

### E-02 — collection-local named timeline banks

Production TimelineDock now stores version-1 timeline_bank_v1 JSON in
OBS scene collection module data: up to 32 unique named timelines,
selected index and existing timeline documents. Settings > Timelines
supports switch/create/rename/remove and explicit legacy global import.
Legacy timeline.json is never automatically written or adopted; operator
chooses destination because its historical collection cannot be inferred.
Standalone explicit-path mode retained for existing file API/tests.
Synchronous outgoing snapshot before OBS saves/clears collection;
incoming load and no-load new-collection readiness handled. Stop
scheduler/executor, commit armed take, cancel gestures, clear clipboard
and session-only music state; reset undo on load. Save snapshots active
recording without stopping it (OBS saves before EXIT). Generation fences
queued hotkeys and relevant modal edits/imports. Unknown/malformed bank
or unknown cue type is retained and disables editing/playback.
RED collection B retained A cue; GREEN isolation and armed-take/unknown
payload tests. OBS32 build, strict Xvfb CTest 6/6, 161 Qt/libobs passes.
Native bank 17/17 over initial/restart/future-schema phases, exact legacy
file preservation and distinct saved collection payloads. URL-data cues
18/18 with installed provider present/absent after explicit import.
Source-action probe imported and played but 2/6 assertions failed:
installed URLSource binary lacks mqr_source_actions_v1 descriptor marker
and all native source actions were refused; provider qualification remains
outstanding, not a verified bank regression. First probe incorrectly
expected enabled Loop on empty timeline; corrected to Play readiness.
Full filesystem caused one staging failure; removed only test-generated
plugin copies from this turn's scratch, retaining evidence.
Docs updated. No install/push. Next E-05 bulk target repair; collection
duplicate UUID remapping and delete/rename edge-case qualification remain.

### E-05 — bulk missing cue target repair

Timeline settings > Repair missing cue targets scans the active timeline
(including offscreen cues), groups by stored identity and action family,
and offers explicit collection-wide compatible replacements. Supports
scene switch/conditional scene destinations (existing name-based format),
scene-item visibility, filters, media and same-key/domain/type parameter
bindings, including numeric ramp endpoint range validation. No implicit
name match; unsupported missing targets require individual editing.
Retains timing, payload values, duration, easing, labels, mute and ending
state. Checked model batch compares original cue snapshots, rejects
duplicate/stale IDs and creates one undo step. Dialog fences collection/
bank generation, playback and recording, and revalidates selected targets.
RED missing repair action; GREEN three Qt/libobs tests covering dialog
cancel/grouping/undo/redo, media seek and parameter point/ramp execution,
exact scene-item execution and stale/duplicate batch refusal. Initial
test harness incorrectly rejected accepted dialog and read async media
seek synchronously; fixed both. Strict OBS32 CTest 6/6, 164 Qt/libobs
passes, no skips. Native isolated OBS probe 15/15 over initial/restart:
filter decoy unaffected, visibility and scene switches execute, one-step
undo/redo, repaired identities persisted. Native fixture staged on
mounted Windows volume, successful scratch removed. No install/push.
Remaining: native conditional-scene/parameter/media repair and very large
catalog performance not separately qualified; scene cues still name-based.
Next E-07 interruptible morphs; inspect existing ownership guards and
continuity before changing the engine.

### E-07 phase 1 — continuous native-only retargeting

Same exact linked control may recall another saved look while running.
Preflight captures actual live values and checks previous binding/schema/
readback, control record and scope. Failed admissions leave the running
morph alone; old timer is stopped without an aborted progress frame,
new session starts at zero; repeated same slot is a no-op. Tick/start
reentrancy and generation fences retained. Different controls and
browser-bound transitions still refuse takeover (browser opacity readback
is not available). No ABI changes. Existing Tools action remains Stop.
RED native retarget refusal; second RED repeated active slot restarted.
GREEN 36 native initial/restart checks including new progress session,
zero immediate native value jump, intermediate motion, endpoints,
same-slot no-op, and actual Macro Strip A/B widget retarget. All existing
automation branches retained; strict CTest 6/6, 164 Qt/libobs passes.
Successful native scratch removed on Windows volume; failed scratch
retained for diagnosis. Docs updated. No install/push.
E-07 named slot capture/rename/delete, selectable multi-slot widget and
inline progress indicator remain next; preserve A/B v1 compatibility.

## 2026-12-12 — Soma visual watcher automation

Typed schema-2 visual trigger binds exact watcher UUID + matched/lost
edge in the active collection. Editor discovers saved watchers from
Soma's GUI-thread soma_visual_watchers_v1 procedure, retains missing
saved identity, permits disabled unavailable rules. No standalone
provider or network dependency. Enabled visual rules poll at 100 ms;
cursor establishes baseline on resume/epoch change, skips gaps/rewinds,
rejects malformed/unknown payloads, ignores edges older than 1500 ms.
Queued dispatch rechecks collection/generation, epoch, watcher armed
state, latest edge sequence and confirmed state before existing
conditions/actions/chain preflight. Editing/Studio Mode suspends and
does not replay. Native source action is an ordinary checked visibility
action; other action families share the existing dispatcher, not
separately qualified for this trigger. RED missing consumer header,
GREEN 139 pure automation assertions, strict final build and six
CTest groups, 164 Qt/libobs passes no skips. Actual loaded Soma at
6d08595 plus Timeline native probe: 27/27 initial/restart, source color
change → saved watcher → actual scene-item hide, baseline/no replay,
editor and Studio Mode pause, fresh edge after resumption. Initial
21/21 probe also passed. Successful Windows-backed scratch removed.
No install or push. Further visual trigger work: dedicated native
scene/parameter/morph/chain coverage, producer loss and collection
switch consumer probe, measured polling cost.

Soma reference-template follow-up: optional VIS_TEMPLATE=1 mode for the
native visual trigger probe creates a crop-based template watcher through
Soma's real UI, then exercises the unchanged Timeline event consumer.
28/28 initial/restart checks passed with the current Soma build, actual
visibility action, no replay and Studio Mode suspension. Test-only
Timeline change; no new dispatcher or provider contract. Windows-backed
scratch cleaned. No install or push.

OpenCV Soma search integration: VIS_SEARCH=1 native visual-trigger
probe authors a real template-search rule through Soma, then uses the
existing Timeline visibility action and event consumer. All 28
initial/restart checks passed, including no replay and Studio Mode
suspension. No dispatcher changes; test-only integration checkpoint.

VIS_EDIT=1 native visual trigger qualification renames a saved Soma
watcher after Timeline binds its UUID, then verifies that the existing
visibility action still executes on fresh edges, including after OBS
restart. VIS_SEARCH=1 VIS_EDIT=1 passed 30/30. Test-only change.

VIS_HSV=1 VIS_EDIT=1 native visual-trigger probe qualifies actual Soma
HSV authoring, UUID-preserving rename, native visibility action, no
replay and Studio Mode pause across initial/restart (30/30).
Test-only integration; no dispatcher changes.

VIS_HSV=1 VIS_SHAPE=1 VIS_EDIT=1 passed 30/30 native checks for a
rectangle-filtered Soma color watcher, rename, restart and actual action.

VIS_FEATURE=1 VIS_EDIT=1 passed 30/30 native checks for learned ORB
watcher, actual visibility action, rename, Studio Mode and restart.

VIS_FEATURE=1 VIS_EDIT=1 VIS_FLOW=1 passed 32/32 native checks: optical
flow estimate present without an action, actual verified lost edge executes,
rename and restart preserve the rule. Test-only change.

## 2026-12-24: Synapse Browser Link

Source-local OBS event subscription for Overlay Kit and Hitumote via Tools →
Synapse Browser Link. Explicit selected UUID and persisted hashed destination;
no socket/server/configuration, no credentials or control authority. Native
audience and authored music levels independently expire at their original
deadlines. Idle source scan 1 Hz; visible selected sources receive up to 30 Hz.
Final strict CTest 7/7 (43.54s); real isolated OBS UI, Crowd Conductor and
synthetic Browser Source procedure probe 15/15 plus saved link/decoy check.
Actual production Chromium clients pass visual activation, expiry and reduced
motion. Actual CEF mixed-plugin run confirmed selected browser heartbeat and
unlinked decoy; full positive CEF qualification blocked by GPU subprocess crash
in allowlisted mount namespace, and mixed run did not complete. No live
profile changes, installation, push or hardware performance claim.

## 2026-12-24: Droplette current-clock cue import

Native direct analysis import and a shortcut to the sidecar beside the
explicitly bound local audio.wav/audio.mp3 Media Source. Current clock
lattice required; reject outdated/unqualified clocks, preserve previous
cue track, and do not rescale beat times. Only observed beat/accent lanes,
no invented phrase or structural cues. Existing native transport, browser
link, manual authored JSON import and session lifecycle remain intact.
Strict CTest 7/7 (172 Qt passes; no failures/skips); isolated staged OBS
fixture verifies actual importer, scheduler, native cue ABI, two selected
browser-procedure consumers, decoy exclusion, pause/clear, adjacent media
binding and changed-file rejection. Browser sink is a procedure fixture,
not a new CEF rendering qualification. Droplette catalog timing correction
is upstream work; no local OBS install or push.
