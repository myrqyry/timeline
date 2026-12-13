# Native automation triggers

Timeline can consume Chatterino12's versioned native chat event signal inside OBS
without requiring Streamer.bot, a separate bot process, or a network listener. An optional local Streamer.bot input can replace the native signal for one configured room. Supports up to 32 configurable rules per scene collection, using chat commands, native hotkeys, interval timers, channel reward redemptions, OBS lifecycle and media playback events, or Soma visual watcher events. Actions include production look recalls, direct media controls, direct scene switching, explicit show/hide, filter enable/disable, defined parameter values, saved Timeline sequences and integer variable updates. New rules are disabled by default.

## Setup

1. In Chatterino12, select the desired Twitch or Kick channel and enable native
   OBS event sharing for that room. Browser overlay access is not required.
2. Open **Tools > Timeline Automation Triggers**.
3. Select the provider and enter the channel name, the authorized user's
   provider account ID (not their display name), and an exact command such as
   `!hide`. Commands are case-sensitive and accept no arguments.
4. Choose Scene item visibility, select the specific scene-item placement and
   choose Hide or Show; choose Filter enabled to enable or disable an exact source filter; or choose Run saved timeline and browse to a sequence
   JSON file. Enable the command. Duplicate placements are separately selectable.
   Use Add to create another rule, the rule selector to edit existing rules,
   or Remove to delete a rule from the draft. Save commits the entire draft;
   Cancel discards edits. Rules with identical provider/channel/user/command
   combinations are rejected.
5. Send the configured command as the authorized account in the chosen room.
   The target should change visibility or filter enabled state, or the selected sequence should play.
   No chat reply is sent.

Rules are stored in the active OBS scene collection, not global settings.
The historical singleton rule (versions 1–13) and version 2 rule-list
envelope are loaded automatically. New saves use a version 3 envelope
with independent schema-2 rules at the unchanged storage key
`timeline_chat_trigger_v1`. Each rule has a stable UUID, typed trigger,
condition group, primary/alternate actions, optional ordered success and
failure chains, and the existing 1000 ms cooldown. Older builds will not
execute this new envelope. They preserve unreadable rule payloads unless
the operator explicitly replaces them. Unknown legacy metadata is retained
as inert metadata; unknown schema-2 fields are refused. Legacy documents
near the 64 KiB ceiling whose migrated representation would exceed it
remain active in their original storage format until a smaller replacement
is saved. At most 32 rules and 64 KiB of serialized data are admitted.
Renames do not change the scene-item UUID binding; a missing placement is
refused rather than replaced by another source of the same name. The editor
allows disabling a missing target. A malformed, unknown-schema or oversized saved document disables the whole rule set and
is retained byte-for-byte until explicitly replaced. The editor requests confirmation
before overwriting an unreadable document.

### Saved-rule structure

The new collection document stores a single flat rule schema rather than
nested historical version wrappers. For example:

```json
{
  "version": 3,
  "rules": [
    {
      "schema": 2,
      "id": "8bd5a415-953e-4edc-88a3-f5bcbaeb695e",
      "enabled": true,
      "cooldownMs": 1000,
      "trigger": {"kind": "hotkey", "slot": 1},
      "condition": null,
      "actions": {
        "primary": {"kind": "counter", "name": "points", "operation": "add", "amount": 1}
      }
    }
  ]
}
```

A condition group has `mode` (all/any) and one to four `terms`.
The actions object may also contain `alternate`, `onTrueThen`,
`onFalseThen`, `onTrueFailure`, and `onFalseFailure` when supported
by that branch. Empty optional chains are omitted. UUIDs survive
edits to trigger identity or actions; duplicate UUIDs and duplicate
trigger match identities both refuse the whole document. Cooldown
remains fixed at one second in this schema revision.

## Soma visual watcher events

Soma can recognize configured regions without running a language model.
In Soma, use Context & Tools → Perception → Visual to apply a source,
select a live region, save a named color or pattern watcher, and arm it
explicitly. In Timeline's Automation Triggers choose **Soma visual watcher**,
select the saved watcher and either **Pattern or color matched** or
**Match lost**, then configure an existing native action or chain. The
watcher need not be armed while editing. Both modules must be loaded in
the same OBS process; no network listener or model is needed.

Rules bind the watcher UUID, not its name, and are scoped to the current
scene collection. A missing provider or watcher cannot cause an action.
The typed trigger is
`{"kind":"visual","watcherId":"<canonical UUID>","event":"matched"}`
(or `lost`). Older builds that do not recognize this trigger refuse and
preserve the entire saved document.

Timeline polls Soma's `soma_visual_watchers_v1` read-only procedure at
100 ms intervals only while an enabled visual rule exists and automation
is active. It consumes confirmed new edges, never the initial match
baseline, and discards prior history after editor, Studio Mode, collection
or provider suspension, epoch change, or a missed ring interval.
Only events aged at most 1500 ms are eligible. Immediately before queued
dispatch, Timeline rechecks the same collection/generation, watcher ID,
armed state, epoch, latest edge sequence, and current confirmed state.
If a subsequent edge superseded the event, the old action is dropped.
Existing cooldown, exact target validation, conditions, sequence
admission and follow-up behavior still apply; missed or refused events
are not retried. Arming does not persist across restart.

## Optional Streamer.bot input (local host)

The default Chatterino12 path is unchanged. To use Streamer.bot for one
Twitch or Kick room instead, build Chatbus's companion (`pnpm build:companion`
in its checkout with dependencies installed). Launch OBS with these trusted
local environment settings:

- `TIMELINE_STREAMERBOT_NODE`: absolute path to the Node 24 executable.
- `TIMELINE_STREAMERBOT_PIPE`: absolute path to Chatbus's
  `dist/streamerbot-pipe.mjs`.
- `TIMELINE_STREAMERBOT_CONFIG`: JSON containing `platform` (Twitch or Kick,
  lowercase), `channelName` (login), `password`, optional numeric
  `channelId` (string), and optional `url` (defaults to
  `ws://127.0.0.1:8080/`; non-loopback requires WSS). Do not put the actual
  password in shell history, logs, OBS URLs or tracked files.

Configure and enable the matching rule in the same Tools dialog described
above. No extra action endpoint, browser-source connection or persisted
credential is needed. The child starts only when an enabled rule matches
the configured room; editor/collection/Studio Mode suspension retires it.
Timeline refuses native signal events for that reserved room, even when the
external feed is unavailable, rather than silently switching transports.
Other rooms and non-chat triggers retain their native behavior. If the
child exits unexpectedly, re-enter the active automation scope (for example,
open and close the editor) after correcting the problem. The child owns
transient connection retries.

The initial pipe supports Twitch/Kick exact chat commands and Twitch custom
reward redemptions, not YouTube or Kick rewards. It admits only authenticated,
explicitly live events; upstream events lacking an explicit non-test flag
are not accepted. Ordinary chat and reward input text are not forwarded.
All actions still run through the existing local rule engine, never from
arbitrary external action payloads. This is an advanced environment-based
configuration, not a packaged settings UI; Node and Chatbus are not bundled
with Timeline. Avoid configuring a second ingress for the same room.

Verification: `tests/native/run-streamerbot-trigger.sh build_x86_64/timeline.so`
uses a sibling Chatbus checkout (or `CHATBUS_REPO`) with the companion built,
an authenticated controlled WebSocket fixture, and isolated real OBS32.
It verifies Twitch command execution, exact user/room rejection, test and
unknown provenance rejection, duplicate refusal, native signal isolation
and process teardown. Kick commands and Twitch reward delivery use the
same input/rule path but have not been independently exercised through the
complete native OBS fixture. A real Streamer.bot installation is unverified.

## Visual workflow editor

The native editor presents each rule as a connected **Trigger → Condition →
Action** flow. Edit the actual controls directly on each stage; only the
fields relevant to the selected trigger, comparison and action are shown.
The rule selector updates its label as the draft changes, including its
trigger identity, action type and enabled status. Long target names remain
available in the scene-item selector tooltip. At narrow widths the three
stages stack vertically inside a scrolling viewport, with Save and Cancel
remaining outside it. The UI inherits OBS/Qt theme styling.

Editor drafts, availability checks, branch editors and the runtime share
the same typed Rule, Trigger, Condition and Action records. Saving commits
the validated draft list atomically; historical version wrappers are
decoded only at the compatibility boundary, not reconstructed by the editor.
The visual layout and supported rule behavior remain unchanged.

The visual flow represents the existing fixed execution model, not arbitrary
graph wiring: one trigger, an optional condition group, a primary action and
an optional false-branch action per rule, each with optional ordered immediate follow-ups. A saved sequence can contain
multiple timed cues. Existing rules migrate automatically; selecting, adding,
removing, saving and canceling rules retain their existing behavior.

Run `tests/native/run-workflow-editor.sh build_x86_64/timeline.so` for actual
OBS UI checks, field switching, wide/narrow layout, draft-label updates and
execution of a saved rule. It captures the wide and narrow editor screenshots
in the disposable test home.

## Ordered immediate actions

For a visibility or integer-variable action, use **Then (in order)** to
configure up to three additional actions on that branch. Both the primary
and optional false branch can have their own ordered chain of up to four
total actions. Visibility actions use exact scene-item identities; filter actions use exact owner/filter identities; parameter actions use the live parameter schema; variable
actions use the existing collection-local integer store. Conditions choose
the branch once before the chain, not after each individual step.

Before any write, the runtime checks every scene, scene-item, filter and parameter target/value and simulates
the ordered variable updates on a copy of the store. An unavailable target,
overflow or capacity violation refuses the chain without applying any of
its actions. Actual writes then run in order on the GUI thread. A changed
collection, invalidated generation or failed write stops remaining actions;
already applied writes are not rolled back. Successful variable mutations
request the usual OBS save while the original scope remains valid.
This is preflight and fail-stop execution, not a transactional rollback.

An immediate chain cannot include saved timeline playback as a later step.
Historical version 10 rule wrappers migrate to typed success chains in the
flat schema. Migration is automatic.

For a saved timeline as the first action, **After playback finishes**
allows up to three immediate follow-ups on either branch. Historical version 11 rules migrate automatically. The shared FIFO owns the continuation: it preflights
the follow-ups at actual sequence start and rechecks their targets and
variable writes at natural playback completion. The active slot stays
reserved through the continuation, so follow-ups complete before the
next queued sequence starts. Cancellation invalidates both the active
player and its pending continuation; expired/refused queued requests
never execute their follow-ups. Conditions are evaluated at sequence
start, not again at completion. A changed condition after start does
not switch branches.

A continuation now requires both natural playback completion and verified
control-state writes for all unmuted cues, including required duration
endings and ramp endpoint samples. A refused write, missing target,
readback mismatch or incomplete (including superseded) ramp suppresses
the continuation; intentionally muted cues do not count as failures.
These completion semantics also apply to migrated historical version 11 rules. Other cues may still run after a failure;
already applied writes are not rolled back. Control-state readback is
not a guarantee of rendered frames, audible output, or future state.
**If playback is incomplete** optionally defines up to three immediate
visibility, filter, parameter or integer-variable recovery actions, independently on either
sequence branch. Only an admitted sequence reaching its natural end with
one or more incomplete cue outcomes selects recovery instead of the
success continuation. Cancellation, queue expiry, busy refusal, invalid
file/target preflight and failed conditions do not run recovery. A failed
success follow-up is also not a sequence failure. The chosen recovery
chain is preflighted at execution and uses the existing generation and
collection fences; the queue slot stays reserved until it returns.
Recovery is not rollback, and successful earlier cues may remain applied.
Historical version 12 recovery wrappers migrate to independent failure
chains. Existing rules without recovery retain their behavior.

No arbitrary asynchronous action chains are provided. Run
`tests/native/run-tail-trigger.sh build_x86_64/timeline.so` for the
completion, cancellation, FIFO, stale target and restart probes. Set
`RECOVERY_PROBE=1` for the additional configured recovery checks.

Run `tests/native/run-chain-trigger.sh build_x86_64/timeline.so` for the
editor, ordered visibility/counter effects, false-branch execution,
overflow preflight, removed-target refusal and restart persistence checks.

## Direct filter actions

Choose **Filter enabled** in the primary action, alternate action or an
immediate follow-up (including playback completion/recovery). The target
picker shows filters rather than scene items; choose Enable or Disable.
The owner and filter UUIDs identify the actual filter, even when display
names match. Removed or replaced filters are refused, not retargeted by name.
No single-cue timeline file is needed. Older builds do not understand the
new filter action kind; use a current build for collections containing it.
Existing rule formats are still read unchanged.

Run `tests/native/run-filter-action.sh build_x86_64/timeline.so` for the
real OBS editor, direct chain, alternate branch, restart and removed-target
preflight probes.

## Direct parameter actions

Choose **Set parameter value**, then **Define parameter value** in a primary,
alternate or immediate follow-up action. The same parameter editor used by
Timeline cues supplies exact source/filter bindings and the declared type,
range and step. Supported domains are exposed source/filter properties,
scene-item transforms, and mixer volume/mute. Values are configured locally,
not taken from chat input. Text is limited to 512 UTF-8 bytes.

The native action registry revalidates each write against the live schema
and checks readback. Chain preflight checks all parameter targets and values
before applying earlier actions, but later write failures still stop the
chain without rolling back previous changes. Missing targets are not
replaced by name. This is a point action, not a ramp; use a saved timeline
for duration-based automation. Older builds do not understand this action.

Run `tests/native/run-parameter-action.sh build_x86_64/timeline.so` for the
real OBS filter-property editor, primary/follow-up, alternate, restart and
removed-target preflight probes.

## Direct scene switches

Choose **Switch scene** and select an existing scene in the current
collection. Available in primary, alternate and follow-up actions,
including sequence completion/recovery. Scenes are bound by UUID rather
than display name: renaming does not break the binding and replacing a
removed scene with the same name does not redirect the action. The current
OBS transition is used unchanged. Studio Mode remains excluded from
automation; this action does not promise visual transition completion.

Run `tests/native/run-scene-action.sh build_x86_64/timeline.so` for the
editor, primary, alternate, follow-up, rename, restart and stale scene probes.

## Direct media controls

Choose **Control media**, an exact controllable media source and Restart
playback, Pause, Resume, Stop or Seek to position. These commands can be
primary or alternate actions and ordered follow-ups, including sequence
completion/recovery. Seek accepts a locally configured position in seconds
(up to 24 hours, millisecond precision) and is refused at dispatch if the
source duration is unknown or the position exceeds it.

Media commands use the OBS media callbacks, which can queue decoder work
and do not report completion. A successful action means submission, not
verified playback or exact seek readback. Follow-ups proceed after command
submission, not after playback settles or ends; use the separate media
event trigger when waiting for playback start/end. Avoid self-triggering
restart/resume loops. Removed sources never fall back to a name match.

Run `tests/native/run-media-action.sh build_x86_64/timeline.so` for the
isolated FFmpeg media-source editor, playback, pause/resume, seek, stop,
conditional alternate, chain and restart checks.

## Recall production looks

Capture look A or B for a linked Macro Strip control using **Tools →
Timeline Production Morph**. In an automation rule choose **Recall
production look**, select the linked control and look, duration (250–30000
ms), and easing. Primary, alternate, follow-up and recovery actions can
recall these saved looks directly. The saved snapshot is revalidated
against current bindings, schemas and browser identity before admission.
No separate single-cue timeline file or additional snapshot is created.

Morph recalls refuse missing/incompatible looks, conflicting morph ownership, Timeline
playback/recording, Crowd Conductor ownership and Studio Mode. A chain
may submit at most one morph; other immediate actions are not delayed
until the morph completes and conflicting changes can abort the morph.
The existing progress publisher and manual stop behavior are unchanged.
A saved look is referenced by slot: recapturing that slot changes its
destination for future recalls.

Run `tests/native/run-morph-action.sh build_x86_64/timeline.so` for the
real OBS saved-look editor, conditional recalls, intermediate values,
exact endpoints, busy refusal, missing-target refusal and restart checks.

## Reusable saved sequences

Author and export a timeline using the existing Timeline editor. A chat rule
can reference that file, and multiple rules can reference the same file.
The unattended sequence loader accepts only an absolute local file path,
an object-format Timeline document with looping explicitly disabled, an end
time of at most 60 seconds, 1–128 uniquely identified cues, and a file size of
at most 256 KiB. Exact scene-item visibility, attached-filter enable/disable and single
Set Parameter Value cues are accepted. Visibility/filter duration endings
must be valid and within the timeline. Parameter cues use the existing typed
MacroParameter binding and live schema, including transform, mixer and
supported scalar/text source or attached-filter properties. Values must be
within the live range; text is bounded to 512 UTF-8 bytes. Up to eight numeric ramps per document
are allowed, using the existing interpolation and easing settings. Both
endpoints must fit the live schema at admission and throughout the ramp.
A refused ramp stops writing for the rest of its cue; other cues continue.
Point cues are checked again at execution. Out-of-range values are rejected
rather than deliberately clamped. Cancellation leaves the last applied value. Legacy name-based targets, nested timelines, media,
hotkeys and arbitrary actions are refused. The document is validated at
configuration and again at each start; edits to the local file take effect
on the next invocation if still valid. The exact validated snapshot is played
by the existing headless Timeline scheduler and executor, not another scheduler.

Only one sequence may run at a time across all automation rules. In the editor,
**When sequence busy** defaults to Refuse if busy (also the behavior of
older saved rules). Wait in shared queue opts into FIFO admission with at
most eight waiting requests. Waiting requests expire after 30 seconds
using a monotonic clock; expired requests are pruned on admission/drain.
A queued request is not a guarantee of execution: the configured file is
read and validated when its turn begins, and invalid or stale requests are
skipped. Requests are scoped to the current collection, not persisted
across restarts. Chat, hotkeys, timers, reward rules and OBS lifecycle rules share this queue. The ordinary
single visibility actions retain their independent rule behavior. Opening
the trigger editor, switching collection, entering Studio Mode or shutting
down stops active sequence playback and clears waiting requests. Cancellation does not undo already
executed cues. Admission and natural playback end remain distinct from verified cue
completion. Missing targets and refused or mismatched control-state writes
are recorded as incomplete; the queue still drains, but success
follow-ups are suppressed and any configured recovery runs instead.

## Native OBS hotkeys

Choose **OBS hotkey** as the rule's Trigger, then select one of eight
automation slots. Assign a physical key or combination in OBS Settings >
Hotkeys under **Timeline Automation: Slot 1** through **Slot 8**.
These are normal OBS frontend hotkeys with stable registration names;
the key assignments are OBS-managed, while the slot-to-rule association
is stored with the active scene collection. Reordering rules does not
reassign a slot. A slot can have at most one configured rule per collection,
including disabled rules. Unassigned and disabled slots do nothing.

Hotkeys use the same direct visibility actions, saved sequences, FIFO,
integer variables and conditions as chat. The native hotkey callback
only accepts press notifications, bounds pending callbacks to one per
slot, and queues onto the GUI thread before reading rule data. A generation
fence drops notifications spanning editor/collection/Studio Mode changes.
Existing per-rule cooldowns also apply. No Chatterino12 session is needed
for hotkey rules. Historical version 4 hotkey rules migrate automatically.

## Interval timers

Choose **Interval timer** as the Trigger, give it a unique identifier and
select a repeat interval from 2 seconds to 24 hours. The timer name is
collection-local and case-sensitive. Timers share the existing visibility,
sequence, variable, condition and busy-policy dispatch path. Enable the
rule and save; the first firing occurs after one full interval.

The timer scheduler uses one GUI-thread single-shot timer and monotonic
deadlines for all enabled interval rules. Late ticks deliver at most one
event per due rule and restart that rule's interval from the current tick.
There is no catch-up burst or persisted wall-clock deadline. Editing,
collection changes, Studio Mode and shutdown suspend timers and invalidate
pending work; resuming starts a fresh interval. Timer configurations are
stored in the scene collection, not active deadlines. Disabled rules do
not arm a timer. Historical version 5 timer rules migrate automatically.

Run `tests/native/run-timer-trigger.sh build_x86_64/timeline.so` on Linux
OBS32 to verify repeated actual visibility changes, suppression while
editing, fresh-interval resumption and restart persistence.

## Channel reward redemptions

Choose **Channel reward redemption** as Trigger, select Twitch or Kick,
enter the channel and exact provider reward ID (not its title), then
configure a visibility action, sequence or variable update and enable
the rule. Reward rules authorize **any viewer** redeeming that configured
reward in that channel; they do not require a chat command or user-ID match.
A provider/channel/reward ID combination can have only one rule.

Chatterino12 must publish native events for the configured channel. Twitch
custom redemption EventSub requires broadcaster authorization; Kick events
without stable redemption and reward IDs cannot be used. Timeline does not
create rewards, alter redemption status, or consume viewer-supplied input
as commands. Automatic rewards and Bits power-ups are excluded by this
initial consumer. An event must have live origin, a matching envelope ID
and data.redemptionId, provider-consistent user identity, and a timestamp
inside the freshness window. Canceled or unknown explicit statuses are
rejected. The existing one-second per-rule cooldown, bounded deduplication
cache and queue limits apply; redemption bursts may be dropped and no
exactly-once or guaranteed redemption fulfillment is promised.

Reward rules are collection-local; historical version 6 rules migrate automatically. Run
`tests/native/run-reward-trigger.sh build_x86_64/timeline.so` for isolated
OBS integration coverage of synthetic Twitch and Kick reward envelopes,
exact-ID matching, duplicate/stale/malformed/canceled refusal, automatic
reward refusal and restart persistence. Authenticated provider delivery
and reward-triggered sequences/variable updates are not independently
qualified by that probe.

## OBS lifecycle events

Choose **OBS lifecycle event** as Trigger and select Streaming started/stopped,
Recording started/stopped, or Replay buffer started/stopped. Each of the six
event types can have one rule per scene collection. These use completed native
OBS frontend notifications, not start/stop requests or polled state. They
dispatch through the same deferred, generation-fenced rule execution path
as other inputs, including conditions, variables and the sequence FIFO.

There is no initial state replay when a rule is enabled, loaded or resumed.
Notifications during editing, collection invalidation, before frontend readiness,
after exit invalidation or in Studio Mode are suppressed, not caught up later. Existing per-rule cooldowns apply.
The supported actions do not start or stop outputs, which avoids direct
output lifecycle feedback loops. Historical version 7 rules migrate automatically.

Run `tests/native/run-lifecycle-trigger.sh build_x86_64/timeline.so` for
isolated OBS tests using actual local recordings and scene-item mutations,
restart persistence and editing suspension. Streaming and replay-buffer
notifications use the same native mapping but have not been independently
qualified by this probe; it never starts a network stream.

## Persistent variables and conditions

Select **Update integer variable** as the action type. Enter a case-sensitive
variable name (letters, digits and underscores, starting with a letter or
underscore), choose Set or Add, and enter an integer. Add initializes a
missing name to zero before applying the delta. For example, a command
`!count` can add 2 to `points`; a different command can run a sequence only
if `points >= 2`. To reset a counter, configure a Set action with value 0.

Any rule can use the **Condition** stage to select a comparison (==, !=, >=,
<=, >, <), or Always to disable gating. Missing or invalid variables never
satisfy a comparison, including !=. Direct actions and variable mutations
evaluate their condition when dispatched. Sequence requests evaluate at
actual start, including after waiting in the FIFO; changing a variable
while a request waits can prevent it from running. Conditions are not
continuously evaluated after playback begins.

Use **Comparisons** to choose one to four comparisons. With more than one,
**Match** selects All (AND) or Any (OR). Each comparison can use a different
integer variable, operator and threshold. Every referenced value must be
available and valid before either branch may run: a missing value makes the
whole group indeterminate, even if another comparison is already true or
false. Groups are flat (no nested or mixed operators). A queued sequence
rechecks the entire condition group under the same policy as a single
comparison. Historical compound and alternate-branch rules (versions 8–9)
migrate into the same flat condition structure.

For a configured comparison, the **If false** section offers Skip (the
default) or scene switching, scene-item visibility, filter enabled state, defined parameter value, saved
sequence or integer variable update. The primary action is the true branch.
An unavailable/invalid variable is indeterminate, not false: neither branch
runs. A rule with an alternate action chooses exactly one branch at deferred
dispatch. If that branch is a queued sequence, its original comparison
result must still hold at actual start; a changed or unavailable result
refuses the queued request rather than switching to the other action.
Existing rules without an alternate retain their prior gate-at-start
sequence behavior. Failed actions do not fall through to the other branch.

Alternate actions are structurally validated and both enabled branches'
targets/files must be available when saving. The editor also rejects saved rule documents exceeding the
existing 64 KiB loader limit instead of saving a document it cannot reload.

Run `tests/native/run-branch-trigger.sh build_x86_64/timeline.so` for
isolated OBS tests of the actual branch editor, missing/false/true decisions,
alternate action dispatch, queue recheck and restart persistence.


Variables are shared by rules in the active scene collection, not by
all collections or individual viewers. At most 128 names and integer
values between -1,000,000,000 and 1,000,000,000 are supported. Overflow
and excess new names are refused without modifying the existing store.
Successful writes request OBS scene-collection saving; this is normal OBS
persistence, not a separately durable transactional database. Invalid
stored variable documents are preserved and variable operations fail
closed. Historical version 3 gated and variable rules migrate automatically.
Existing ungated rule documents remain compatible with this build. No chat-supplied text is used as a variable name or value.

## Execution boundary

The consumer listens to `chatterino7_chat_event_v1` without a build-time
Chatterino dependency. It requires the current GUI-thread producer contract,
live origin, exact provider and receiving room, consistent event identities
(and an explicit user ID for chat commands) and a timestamp within the freshness
window (30 seconds old, up to 5 seconds ahead). It never treats a chat message
as an action payload or evaluates arbitrary code. All executable parameters
come from the locally configured rule.

Each rule allows one pending action and has an independent one-second
cooldown (maximum 32 pending actions across the collection). A bounded
512-ID cache keyed by event type, provider, room and event identity limits replay. Editing, collection changes, shutdown and Studio Mode
suppress dispatch. Queued work is invalidated on editing/collection changes.
The native action endpoint rechecks the current collection and exact target
and reads the visibility or filter enabled state back for direct actions. Logs distinguish
applied/refused and sequence admission/finish, and
do not log the chat body or account ID. The cache is session/configuration
scoped, not durable exactly-once delivery. This is not an external authorization service or reliable event-delivery protocol.

## Validation

Run `tests/native/run-chat-trigger.sh build_x86_64/timeline.so` on Linux OBS32.
Successful runs of these native automation probes remove their temporary
evidence folders. Failures keep the folder shown in the output; set
`OBS_TEST_KEEP_EVIDENCE=1` to keep evidence from a successful run as well.
The test stages Timeline and a separate synthetic producer/probe module in a
disposable OBS home. It opens the actual Tools dialog, saves direct, variable, gated and sequence rules,
publishes the Chatterino12 signal shape, observes actual libobs scene-item
visibility, verifies independent cooldowns, timed sequence cues and
cancellation, rejects modified loop/name-target files, verifies FIFO order, default refusal, cancellation of waiting work,
file and condition revalidation at dequeue, persistent counters and saved rules after restarting OBS, and loads a legacy v1 document in a third launch to verify
backward migration. It also drives OBS native routed hotkey callbacks,
checks visibility, cross-producer FIFO execution and editing cancellation.
Physical OS key capture is not independently verified. This verifies
the consumer, not an authenticated Twitch/Kick session or a shipping
Chatterino12 producer. Other OBS versions and platforms are not qualified.

Future work: additional event families, more sequence cue types, broader role/permission policies, additional queue policies and producers, history and the visual editor.


## Linux native qualification environment

The automation and action-registry probes launch real OBS with a disposable
HOME. By default they also use Bubblewrap to mount a small allowlisted
system-plugin directory over the normal system module path **inside the
test process only**. This keeps unrelated installed third-party plugins
out of the run. It requires working user namespaces and `bwrap`;
`OBS_TEST_SYSTEM_PLUGIN_TARGET` can select the actual system module directory
on a non-default Linux install. The required OBS built-in modules must be
installed. The production plugin directory is not modified. The scripts
verify the actual loaded-module inventory and fail on missing test modules,
unexpected modules, duplicated modules or incomplete inventory. The
inventory guard has its own test: `tests/native/test-automation-runtime.sh`.

For intentional mixed-plugin integration testing, set
`OBS_TEST_ALLOW_SYSTEM_PLUGINS=1`. This disables module isolation and inventory
qualification but retains the test assertions and exit-code checks. Treat
mixed-plugin results separately; a disposable HOME alone does not prevent
system modules from loading. The isolated test does not qualify interaction
with other plugins or the full production configuration.

A recorded mixed-plugin reward probe on 2026-12-03 passed all behavioral
checks but aborted during shutdown; the saved core reported the failing
free in `vertical-canvas.so`'s unload path (not proof of the original
corruption site). Both isolated reward launches exited cleanly with no
reported OBS allocations leaked. The underlying production heap issue
remains unresolved; no installed module has been changed.

Timeline's exit handlers now respect OBS's frontend API lifetime. On
`OBS_FRONTEND_EVENT_EXIT`, the dock stops playback, cancels nested work,
commits an armed recording and saves synchronously; queued playback
hotkeys cannot restart it. Trigger owners remain alive until unload,
and skip frontend callback removal if they observed EXIT, because OBS
retires its registry immediately afterward. Early destruction still
unregisters callbacks normally. The transport heartbeat is stopped and
its published snapshot invalidated at EXIT.

The isolated reward regression formerly logged eight late frontend
callback removals. A diagnostic interposer tracing calls without
suppressing them confirmed the one remaining late event removal is from
the OBS executable (offset 0x25a548 in this installed build), not Timeline
or its probe. The Linux qualification guard now rejects any late save
removal or more than one late event removal, retaining that known host
warning in the log. This is a host-version-specific warning budget, not
a general proof of callback ownership or memory safety.

Soma's reusable reference-template watchers (including optional binary
masks) retain the same pattern event contract. To qualify crop-based
templates end to end, run the native visual trigger probe with
`VIS_TEMPLATE=1` and the current Soma module/data arguments.

With an OpenCV-enabled Soma module, use `VIS_SEARCH=1` on the same
native probe to qualify the search-watcher path. It shares the existing
pattern edge contract; optional bounding boxes do not change dispatch.

Soma's Edit watcher dialog preserves the UUID and existing Timeline
binding when changing the name, thresholds, confirmation count or
nominal search dimensions. Re-arm explicitly after edits. Add
`VIS_EDIT=1` to the native probe to test a rename after binding.

The optional OpenCV HSV connected-color detector publishes existing
color edges, with optional location boxes. `VIS_HSV=1 VIS_EDIT=1`
qualifies its native trigger and identity preservation on rename/restart.

Use `VIS_HSV=1 VIS_SHAPE=1 VIS_EDIT=1` to qualify the contour-filtered
color watcher path. The event contract is unchanged.

Use `VIS_FEATURE=1 VIS_EDIT=1` to qualify learned-feature pattern
events across a real OBS restart. No consumer contract change.

Optional optical flow estimates update the location only; no new event
is emitted from an estimate. Qualify with `VIS_FEATURE=1 VIS_EDIT=1 VIS_FLOW=1`.
