#pragma once
/* Optional Timeline-authored music cue snapshot. Same process, caller owned.
 * GUI transport position, not hardware audio sample clock. Worker reads only.
 * Zero levels are meaningful while a loaded track is paused or between cues. */
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#define SYNAPSE_MUSIC_INTENT_FIELDS 8
enum synapse_music_intent_kind {
	SYNAPSE_BEAT_PULSE,
	SYNAPSE_ACCENT_HIT,
	SYNAPSE_VOCAL_PHRASE_START,
	SYNAPSE_LYRIC_EMPHASIS,
	SYNAPSE_CHORUS_POWER,
	SYNAPSE_BREAKDOWN_RELIEF,
	SYNAPSE_TRANSITION_FILL,
	SYNAPSE_SILENCE_TENSION
};
typedef struct synapse_music_intent_v1 {
	uint32_t version, size;
	uint64_t timestamp_ns;
	double position_ms;
	float levels[SYNAPSE_MUSIC_INTENT_FIELDS];
} synapse_music_intent_v1;
typedef bool (*synapse_music_intent_reader_v1)(synapse_music_intent_v1 *, uint32_t);
static inline bool synapse_music_intent_valid(const synapse_music_intent_v1 *s, uint64_t now)
{
	if (!s || s->version != 1 || s->size != sizeof(*s) || !s->timestamp_ns || now < s->timestamp_ns ||
	    now - s->timestamp_ns >= 100000000ULL || !isfinite(s->position_ms) || s->position_ms < 0 ||
	    s->position_ms > 1e12)
		return false;
	for (int i = 0; i < SYNAPSE_MUSIC_INTENT_FIELDS; i++)
		if (!isfinite(s->levels[i]) || s->levels[i] < 0 || s->levels[i] > 1)
			return false;
	return true;
}
#ifdef __cplusplus
static_assert(sizeof(synapse_music_intent_v1) == 56);
#endif
