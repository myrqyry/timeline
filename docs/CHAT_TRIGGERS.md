# Native chat command trigger

Timeline can consume Chatterino12's versioned native chat event signal inside OBS
without Streamer.bot, a separate bot process, or a network listener. This initial
slice supports one configurable exact command per scene collection and one
explicit show/hide action. It is disabled by default.

## Setup

1. In Chatterino12, select the desired Twitch or Kick channel and enable native
   OBS event sharing for that room. Browser overlay access is not required.
2. Open **Tools > Timeline Chat Trigger**.
3. Select the provider and enter the channel name, the authorized user's
   provider account ID (not their display name), and an exact command such as
   `!hide`. Commands are case-sensitive and accept no arguments.
4. Select the specific scene-item placement, choose Hide or Show, enable the
   command and save. Duplicate placements are separately selectable.
5. Send the configured command as the authorized account in the chosen room.
   The target should change visibility. No chat reply is sent.

The rule is stored in the active OBS scene collection, not global settings.
Renames do not change the scene-item UUID binding; a missing placement is
refused rather than replaced by another source of the same name. The editor
allows disabling a missing target. A malformed saved rule is disabled and
retained until explicitly replaced.

## Execution boundary

The consumer listens to `chatterino7_chat_event_v1` without a build-time
Chatterino dependency. It requires the current GUI-thread producer contract,
live message origin, exact provider and receiving room, explicit user ID,
consistent envelope/message identities and a timestamp within the freshness
window (30 seconds old, up to 5 seconds ahead). It never treats a chat message
as an action payload or evaluates arbitrary code. All executable parameters
come from the locally configured rule.

One queued action may be pending; a one-second cooldown and bounded 512-ID
cache limit repetition. Editing, collection changes, shutdown and Studio Mode
suppress dispatch. Queued work is invalidated on editing/collection changes.
The native action endpoint rechecks the current collection and exact target
and reads the visibility state back. Logs distinguish applied/refused and
do not log the chat body or account ID. The cache is session/configuration
scoped, not durable exactly-once delivery. This is not a generic workflow
queue, external authorization service or reliable event-delivery protocol.

## Validation

Run `tests/native/run-chat-trigger.sh build_x86_64/timeline.so` on Linux OBS32.
The test stages Timeline and a separate synthetic producer module in a
disposable OBS home. It opens the actual Tools dialog, saves a real rule,
publishes the Chatterino12 signal shape, observes actual libobs scene-item
visibility, and verifies the rule again after restarting OBS. This verifies
the consumer, not an authenticated Twitch/Kick session or a shipping
Chatterino12 producer. Other OBS versions and platforms are not qualified.

Future work: multiple configurable rules, additional event families, action
selection beyond show/hide, broader role/permission policies, shared execution
queues, history and the visual editor.
