# Timeline Automation Inspector

Open **Tools → Timeline Automation Inspector** in OBS. The modeless
read-only window updates every 500 ms while open; selecting text holds the
display for copying. Unlike the rule editor it does not suspend automation.
Closing it does not stop the runtime or erase observations.

Counts are session-local (across scene collections), not persisted. The
current readiness and enabled-rule counts describe the active collection.
Social input counts observe only the existing GUI-thread Chatterino event
signal. They distinguish paused/no-rules, invalid or unsupported/stale,
non-live, unmatched and duplicate input. Rule dispatch counts also include
native hotkey, timer, lifecycle and media triggers. Viewer updates count
individual applied/refused/cancelled updates, not viewers or monetary value.

Action applied means the existing executor returned success or the variable
update succeeded; it is not a visual output measurement. Sequence admission
and queueing are separate from the completion callback. Expired, invalidated
or cancelled sequence requests do not necessarily produce completion
callbacks; the inspector is not an exhaustive sequence lifecycle journal.
Rule cancellation counts only pending dispatches retired by existing gates.
The last 100 noteworthy outcomes are kept with monotonic session timestamps.
Unmatched routine events are aggregated without consuming recent-outcome slots.
No user IDs, command strings, message bodies, file paths or raw payloads
are retained by this inspector. No new event sources, automation authority,
persistent logs, network listener or cross-process bridge are introduced.

Native regression checks: tests/native/run-viewer-counter.sh and
tests/native/run-chat-trigger.sh with the built timeline.so. Both use
isolated OBS and generated normalized events rather than live accounts.
