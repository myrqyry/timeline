# Shared UI control source

curve_canvas.hpp is byte-identical to HyperDSP
src/ui/controls/curve_canvas.hpp at commit 7f760ac
(myrqyry/hyperdsp). Source-level integration; no link or runtime
dependency on HyperDSP. The header is a generic Qt-only normalized
polyline viewer/editor. Changes should be made in one source and
deliberately synchronized with a new provenance checkpoint.
Timeline supplies normalized samples from the existing rampValue
function; its preview is read-only and does not change playback,
recording, easing serialization or target validation. Macro Strip's
existing one-shot controls remain unchanged.
