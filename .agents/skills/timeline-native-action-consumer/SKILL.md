---
name: timeline-native-action-consumer
description: Use when Timeline invokes optional native OBS source or attached-filter actions, persists action targets, or adds event-driven automation. Not for transform interpolation, generic network commands or implementing another plugin provider.
---

# Timeline native action consumer

1. Read src/source-action.h and the current provider contract. Discovery uses mqr_source_actions_v1; invocation uses mqr_source_action_v1. Accept only supported, bounded manifest shapes; never invent arbitrary command arguments or assume discovery is permission to execute.
2. Bind serialized target identity to its actual public source UUID/type, and to the exact public parent and attached filter identity for filter actions. Reject private/removed objects, attachment changes, wrong type and missing provider; re-read the current manifest before dispatch. Never fall back to display-name matches.
3. Keep admission distinct from execution/completion. Provider owns its work, cancellation and mutation thread. Use existing Timeline cue/executor and collection invalidation mechanisms rather than a new scheduler. Avoid mandatory linkage to provider plugins.
4. Extend tests/main_test.cpp and tests/native/source-action-probe.cpp for missing/malformed manifests, removed or detached target, rejected action, repeated cues and real provider success. Use tests/native/run-source-action.sh with its documented arguments and isolated OBS; inspect the actual action effects, not merely proc return values.
5. For future event-driven orchestration, specify event identity, generation, deduplication, cancellation, capability absence and feedback-loop prevention. Do not claim a generic event bus, completion acknowledgement, or multi-plugin scenario exists until verified.

Done: a persisted cue reaches the intended live provider through the native contract, or fails explicitly without mutating another target. Runtime and provider absence evidence must be separate.

For provenance and designed behavioral cases see SOURCES.md and EVALS.md.
