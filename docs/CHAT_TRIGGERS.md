# Native chat command trigger

Timeline can consume Chatterino12's versioned native chat event signal inside OBS
without Streamer.bot, a separate bot process, or a network listener. Supports up to 32 configurable exact-command rules per scene collection, each
with an explicit show/hide action. New rules are disabled by default.

## Setup

1. In Chatterino12, select the desired Twitch or Kick channel and enable native
   OBS event sharing for that room. Browser overlay access is not required.
2. Open **Tools > Timeline Chat Trigger**.
3. Select the provider and enter the channel name, the authorized user's
   provider account ID (not their display name), and an exact command such as
   `!hide`. Commands are case-sensitive and accept no arguments.
4. Select the specific scene-item placement, choose Hide or Show, enable the
   command. Duplicate placements are separately selectable.
   Use Add to create another rule, the rule selector to edit existing rules,
   or Remove to delete a rule from the draft. Save commits the entire draft;
   Cancel discards edits. Rules with identical provider/channel/user/command
   combinations are rejected.
5. Send the configured command as the authorized account in the chosen room.
   The target should change visibility. No chat reply is sent.

Rules are stored in the active OBS scene collection, not global settings.
The previous single-rule v1 document is loaded as a one-element rule list;
subsequent saves use a v2 envelope at the same storage key. Older builds
will not execute the new envelope.
Renames do not change the scene-item UUID binding; a missing placement is
refused rather than replaced by another source of the same name. The editor
allows disabling a missing target. A malformed or oversized saved document disables the whole rule set and
is retained until explicitly replaced.

## Execution boundary

The consumer listens to `chatterino7_chat_event_v1` without a build-time
Chatterino dependency. It requires the current GUI-thread producer contract,
live message origin, exact provider and receiving room, explicit user ID,
consistent envelope/message identities and a timestamp within the freshness
window (30 seconds old, up to 5 seconds ahead). It never treats a chat message
as an action payload or evaluates arbitrary code. All executable parameters
come from the locally configured rule.

Each rule allows one pending action and has an independent one-second
cooldown (maximum 32 pending actions across the collection). A bounded
512-ID cache keyed by provider, room and message identity limits replay. Editing, collection changes, shutdown and Studio Mode
suppress dispatch. Queued work is invalidated on editing/collection changes.
The native action endpoint rechecks the current collection and exact target
and reads the visibility state back. Logs distinguish applied/refused and
do not log the chat body or account ID. The cache is session/configuration
scoped, not durable exactly-once delivery. This is not a generic workflow
queue, external authorization service or reliable event-delivery protocol.

## Validation

Run `tests/native/run-chat-trigger.sh build_x86_64/timeline.so` on Linux OBS32.
The test stages Timeline and a separate synthetic producer module in a
disposable OBS home. It opens the actual Tools dialog, saves two real rules,
publishes the Chatterino12 signal shape, observes actual libobs scene-item
visibility, verifies independent cooldowns and both saved rules after
restarting OBS, and loads a legacy v1 document in a third launch to verify
backward migration. This verifies
the consumer, not an authenticated Twitch/Kick session or a shipping
Chatterino12 producer. Other OBS versions and platforms are not qualified.

Future work: additional event families, action
selection beyond show/hide, broader role/permission policies, shared execution
queues, history and the visual editor.
