# In-process native action API (v1)

Timeline optionally exposes an action endpoint to other trusted native OBS
plugins. It does not start a server, run a workflow, install a separate app or
require Streamer.bot. This is an independently implemented interface using
Timeline's existing exact target resolvers and typed transform bindings.

## Calling contract

Resolve `timeline_native_action_v1` from the loaded Timeline module through
`obs_get_module("timeline")`, `obs_get_module_lib` and `os_dlsym`. A missing
module or export means the capability is unavailable. Do not retain a
function pointer beyond the module's lifetime.

```cpp
using NativeActionV1 = bool (*)(const char *request, size_t requestSize,
                                char *response, size_t responseCapacity);
```

- Call only on the OBS GUI thread, after frontend loading and outside scene
  collection transitions. Queue work from other threads to an owning GUI
  object; never wait synchronously from an OBS rendering or audio callback.
- Provide a UTF-8 JSON object (1–4096 bytes, excluding an optional terminator).
  Provide a distinct caller-owned response buffer with at least 4096 bytes.
  All successful transport responses are NUL-terminated JSON. No allocation
  crosses the module boundary.
- A false C return means the API refused admission (e.g. not ready, wrong
  thread, reentrant call or inadequate buffer). Do not interpret old buffer
  contents or automatically retry. True means a structured response was
  delivered; inspect its `ok` field.
- `describe` requires no collection or target. All other actions require an
  exact current collection name and an exact target identity. Resolve them
  when authoring, revalidate at invocation, and invalidate queued work across
  collection switches. This API is not a permission check for external input;
  consumers must independently authorize any event-triggered action.
- Except for media.control and morph.recall, success for setters means the requested/quantized value was read back
  synchronously. It does not prove later rendering, persistence, or that a
  third-party plugin won't subsequently change it. Failure after a setter
  attempt does not guarantee that no mutation occurred. Do not automatically
  repeat a failed action.

## Discovery and actions

Request: `{"action":"describe"}`. Response: `{"ok":true,"version":1,"actions":[...]}`.

| Action | Target format | Other fields |
| --- | --- | --- |
| scene-item.visibility.get | scene-item:v1:owner-uuid:item-id:source-uuid | none |
| scene-item.visibility.set | same | value: JSON boolean |
| transform.get | same | key: transform field |
| transform.set | same | key: transform field; value: finite number |
| filter.enabled.get | filter:v1:parent-uuid:filter-uuid | none |
| filter.enabled.set | same | value: JSON boolean |
| property.list | source:v1:source-uuid or filter:v1:parent-uuid:filter-uuid | optional offset (integer, default 0) |
| property.describe | same | key, type |
| property.get | same | key, type |
| property.set | same | key, type, value |
| mixer.get | source:v1:source-uuid | key: mute or volume |
| mixer.set | same | key: mute or volume; value |
| scene.switch | scene:v1:scene-uuid | none |
| media.control | media:v1:source-uuid | operation: restart, pause, resume, stop, seek; positionMs (seek only) |
| morph.recall | morph:v1:linked-control-id | look: a or b; durationMs: 250–30000 integer; easing: linear, ease-in, ease-out, ease-in-out |


Exact scene-item identities distinguish duplicate placements of the same
source. Filter identities include the actual owner and reject detachment
or reparenting. There is no display-name fallback. Both get and set return
`{"ok":true,"value":...}` on success. Failures return
`{"ok":false,"error":"..."}` (e.g. collection-mismatch, invalid-target,
invalid-value, unsupported-parameter, target-unavailable, readback-mismatch).

Scene switches accept only frontend-listed scenes in the current collection,
use the current OBS transition, and refuse Studio Mode. Successful readback
confirms the current scene identity, not completion of the visual transition.

Media control resolves only exact controllable source UUIDs. Seek requires
a known positive duration and an integral positionMs from zero through the
duration (maximum 86400000). Other operations reject a positionMs field.
Success returns `{"ok":true,"value":"submitted"}`: OBS media callbacks
return void and may enqueue decoder work. There is no synchronous playback
or seek completion guarantee.

Morph recalls use the existing collection-bound saved A/B look and
Production Morph engine. A native-only morph may retarget another look on the
same exact linked control; repeated destination requests do not restart it.
Other busy controls, browser-bound handoffs, unavailable or incompatible
looks, Studio Mode and conflicting ownership are refused. Success returns
`{"ok":true,"value":"submitted"}`, not a completion guarantee. Use the
existing morph progress interface to observe progress and terminal state.

Transform keys and their ranges are owned by MacroParameter:
position-x / position-y (±16384 px, 0.5 px step), rotation (±3600°, 0.1°
step), scale-x / scale-y (±16, 0.001 step). Invalid ranges are rejected;
in-range values are quantized according to the existing controls. No
unrelated transform fields are intentionally overwritten.

Example (substitute actual collection and scene-item identity):

```json
{"action":"transform.set","collection":"My collection","target":"scene-item:v1:OWNER_UUID:42:SOURCE_UUID","key":"rotation","value":90}
```

### Typed properties and mixer
Property lists contain live, visible, enabled scalar properties from the existing
MacroParameter schema. Follow nextOffset until null; pagination is a live
snapshot, not a stable catalog across configuration changes. Descriptions
include type, minimum, maximum, step and multiline. Supported types are int,
float, bool and text; booleans require JSON booleans, integers must be integral,
and text is bounded to 512 UTF-8 bytes. Invalid ranges, unsupported properties
and stale parent/filter pairs are refused. Property text excludes password
controls; path, color, list and other unsupported OBS property types are not
automatically exposed. Numeric writes quantize to the live schema. Mixer
volume uses the native logarithmic fader position (0–100), not a decibel or
linear gain value. Mute requires a JSON boolean. These are trusted in-process
operations, not a public or remote permission boundary.

## Qualification

`tests/native/run-action-registry.sh build_x86_64/timeline.so` stages the exact
module and a separate consumer module under a disposable HOME and drives
real libobs scene items and attached filters in OBS32 under Xvfb. It checks
discovery, invalid transport admission, collection mismatch, visibility,
rotation, duplicate placements, deleted targets, filter enablement and
reparenting, property discovery, real color source width and text source updates, filter contrast and mixer mute/fader readback. The normal OBS profile is not touched. Existing Qt/libobs
regressions remain a separate gate.

Not yet provided: a general action registry across all modules, event
routing, persistent variables, action queues, a visual editor, arbitrary
settings or scripts, a remote API, or an actual shipping consumer in another
plugin. Other OBS majors and operating systems require qualification.
