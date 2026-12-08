# Media playback automation

In OBS, open Tools → Timeline Automation Triggers. Select **Media playback event**, choose a controllable media source, then select **Playback started** or **Playback ended**. Configure the action and enable the rule. For example, Playback ended → Scene item visibility → Hide the clip item. No duration or delay calculation is required.

The rule stores the source UUID, not its name. A rename does not invalidate it. Missing sources remain unavailable; reconnect or edit the rule after restoring the source. Native media signals are queued to the GUI thread, with one bounded pending event per rule, collection/editor/Studio Mode fencing and the existing one-second per-rule cooldown. The source must still exist and report PLAYING or ENDED at dispatch. A manual stop, error, unrelated source, or obsolete state cannot qualify as completion. There is no initial state replay or catch-up. Very short or rapidly replaced clips can be dropped rather than act on obsolete state.

This is a source-scoped notification, not a per-file playback transaction. Sources must implement the OBS media lifecycle signals and report matching state. The built-in FFmpeg media source is covered by native playback and restart tests. Streaming Media Source is independently qualified for public YouTube video with auto-advance and recovery disabled. Automatic queue advancement has also been observed in an isolated YouTube-to-YouTube run: the completion rule fired and the next queued video played. This is not a guarantee for every timing or rapid transition. Other providers, audio-only playback and recovery are not independently qualified. No guaranteed delivery for rapid or looping playback is claimed.

The media rule extends the version-7 trigger format; older Timeline builds refuse unknown trigger rules rather than reinterpret them. Conditions, branches and chains use the existing automation path.

Run `tests/native/run-media-event.sh build_x86_64/timeline.so` for isolated native OBS qualification using a generated local clip. Failed runs retain evidence; successful runs clean up unless OBS_TEST_KEEP_EVIDENCE=1.

For real network integration, run `tests/native/run-streaming-media-event.sh <timeline.so> <obs-streaming-media.so> <streaming-module-data-dir> [public-youtube-url]`. The staged OBS instance uses disposable settings and checks actual start, stop, restart, near-end playback and natural completion.

Set `STREAMING_MEDIA_PROBE_NEXT` to a second public YouTube URL to additionally check automatic queue advancement and delivery of the preceding completion event.
