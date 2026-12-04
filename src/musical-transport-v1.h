#pragma once
/* SPDX-License-Identifier: GPL-2.0-or-later
 * Optional Timeline transport ABI v1. Caller-owned snapshot, same process.
 * Monotonic time uses libobs os_gettime_ns(). No callbacks into consumers.
 * Resolve timeline_musical_transport_v1 while Timeline is loaded.
 * Read on a worker/control path, not the audio or render callback.
 * No guarantee of hardware sample clock or external MIDI synchronization.
 */
#include <stdint.h>
#include <stdbool.h>
#include <math.h>

#define MQR_TRANSPORT_MAX_AGE_NS UINT64_C(100000000)
typedef struct mqr_musical_transport_v1 {
	uint64_t timestamp_ns;
	double position_ms;
	double end_ms;
	double bpm;
	uint32_t playing;
	uint32_t frozen;
	uint32_t beats_per_bar;
	uint32_t reserved;
} mqr_musical_transport_v1;
typedef bool (*mqr_musical_transport_v1_fn)(mqr_musical_transport_v1 *, uint32_t size);

/* Validated bounded prediction; a stopped/frozen clock retains its phase. */
static inline bool mqr_transport_phases(const mqr_musical_transport_v1 *s, uint64_t now_ns, double *beat, double *bar)
{
	if (!s || !beat || !bar || !s->timestamp_ns || now_ns < s->timestamp_ns ||
	    now_ns - s->timestamp_ns >= MQR_TRANSPORT_MAX_AGE_NS || !isfinite(s->position_ms) || s->position_ms < 0 ||
	    s->position_ms > 1e12 || !isfinite(s->end_ms) || s->end_ms < 0 || s->end_ms > 1e12 || !isfinite(s->bpm) ||
	    s->bpm < 10 || s->bpm > 300 || s->playing > 1 || s->frozen > 1 || s->reserved || s->beats_per_bar < 1 ||
	    s->beats_per_bar > 32)
		return false;
	double pos = s->position_ms;
	if (s->playing && !s->frozen)
		pos += (double)(now_ns - s->timestamp_ns) / 1e6;
	if (s->end_ms > 0 && pos > s->end_ms)
		pos = s->end_ms;
	const double beats = pos * s->bpm / 60000.0;
	*beat = fmod(beats, 1.0);
	*bar = fmod(beats / s->beats_per_bar, 1.0);
	return true;
}
