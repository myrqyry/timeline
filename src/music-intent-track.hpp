#pragma once
#include "music-intent-v1.h"
#include "droplette-rhythm.hpp"
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QStringList>
#include <algorithm>
#include <array>
#include <vector>
#include <cmath>

// Immutable sorted cue lanes. No event backlog or replay on seek:
// evaluate at the current transport position, regardless of past ticks.
class MusicIntentTrack {
	struct Cue {
		double time, duration, strength;
	};
	std::array<std::vector<Cue>, SYNAPSE_MUSIC_INTENT_FIELDS> lanes;
	size_t count = 0;
	QString sourceDescription;

public:
	size_t size() const { return count; }
	void clear() { *this = MusicIntentTrack{}; }
	QString description() const { return sourceDescription; }
	bool load(const QByteArray &raw)
	{
		if (raw.isEmpty() || raw.size() > 8 * 1024 * 1024)
			return false;
		auto doc = QJsonDocument::fromJson(raw);
		if (!doc.isArray())
			return false;
		return loadEvents(doc.array());
	}

	bool loadImported(const QByteArray &raw)
	{
		if (raw.isEmpty() || raw.size() > droplette::MaxSidecarBytes)
			return false;
		const auto doc = QJsonDocument::fromJson(raw);
		if (doc.isArray())
			return raw.size() <= 8 * 1024 * 1024 && loadEvents(doc.array());
		if (!doc.isObject())
			return false;
		const auto imported = droplette::importRhythm(doc.object());
		if (!imported || !loadEvents(imported->events))
			return false;
		sourceDescription = imported->description;
		return true;
	}

private:
	bool loadEvents(const QJsonArray &events)
	{
		if (events.isEmpty() || events.size() > 65536)
			return false;
		static const QStringList types{"beat_pulse",      "accent_hit",          "vocal_phrase_start",
					       "lyric_emphasis",  "chorus_power_moment", "breakdown_relief",
					       "transition_fill", "silence_tension"};
		MusicIntentTrack next;
		QSet<QString> ids;
		for (const auto v : events) {
			if (!v.isObject())
				return false;
			auto e = v.toObject();
			auto id = e.value("id").toString();
			int kind = types.indexOf(e.value("type").toString());
			auto time = e.value("timeMs"), strength = e.value("strength"), duration = e.value("durationMs");
			if (id.isEmpty() || id.size() > 256 || ids.contains(id) || kind < 0 || !time.isDouble() ||
			    !strength.isDouble() || !std::isfinite(time.toDouble()) || time.toDouble() < 0 ||
			    time.toDouble() > 1e12 || !std::isfinite(strength.toDouble()) || strength.toDouble() < 0 ||
			    strength.toDouble() > 1)
				return false;
			if (!duration.isUndefined() && !duration.isNull() &&
			    (!duration.isDouble() || !std::isfinite(duration.toDouble()) || duration.toDouble() < 0 ||
			     duration.toDouble() > 60000))
				return false;
			// Beat/accent impulses use a fixed bounded 250 ms decay.
			// Other lanes use their authored duration, or the same default.
			double span = kind <= SYNAPSE_ACCENT_HIT ? 250 : duration.toDouble(250);
			if (span <= 0)
				span = 250;
			next.lanes[kind].push_back({time.toDouble(), span, strength.toDouble()});
			ids.insert(id);
			++next.count;
		}
		for (auto &lane : next.lanes)
			std::stable_sort(lane.begin(), lane.end(),
					 [](const Cue &a, const Cue &b) { return a.time < b.time; });
		*this = std::move(next);
		return true;
	}

public:
	std::array<float, SYNAPSE_MUSIC_INTENT_FIELDS> levels(double position, bool playing) const
	{
		std::array<float, SYNAPSE_MUSIC_INTENT_FIELDS> result{};
		if (!playing || !std::isfinite(position) || position < 0)
			return result;
		for (size_t i = 0; i < lanes.size(); i++) {
			const auto &lane = lanes[i];
			auto it = std::upper_bound(lane.begin(), lane.end(), position,
						   [](double t, const Cue &c) { return t < c.time; });
			if (it == lane.begin())
				continue;
			--it;
			result[i] = float(it->strength * std::max(0.0, 1 - (position - it->time) / it->duration));
		}
		return result;
	}
};
