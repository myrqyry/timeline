#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

// Native projection of Droplette's scripts/lib/rhythm-sidecar-contract.mjs.
// Only the current clock is accepted; old data must be repaired upstream.
// Only observed timing is imported. Never infer lyrics, audio intensity, or
// section semantics; never repair an old beat clock by guessing a ratio.
namespace droplette {
inline constexpr int MaxSidecarBytes = 32 * 1024 * 1024;
inline constexpr int MaxCues = 65536;

struct CueImport {
	QJsonArray events;
	QString description;
};

inline bool positive(const QJsonValue &value)
{
	return value.isDouble() && std::isfinite(value.toDouble()) && value.toDouble() > 0;
}

inline bool fingerprint(const QJsonValue &value)
{
	static const QRegularExpression pattern(QStringLiteral("^[a-fA-F0-9]{64}$"));
	return value.isString() && value.toString().size() == 64 && pattern.match(value.toString()).hasMatch();
}

inline std::optional<CueImport> importRhythm(const QJsonObject &raw)
{
	const auto error = raw.value("error");
	if (!error.isUndefined() && !error.isNull() && error != QJsonValue(false) && error != QJsonValue("") &&
	    error != QJsonValue(0))
		return {};
	for (const auto key : {"meta", "analysis", "rhythmic", "rhythmMap", "features", "sidecar"})
		if (raw.contains(key) && !raw.value(key).isObject())
			return {};
	auto meta = raw.value("meta").toObject();
	if (!raw.contains("meta"))
		meta = raw.value("analysis").toObject().value("meta").toObject();
	const auto rhythmic = raw.value("rhythmic").toObject();
	const auto rms = raw.value("features").toObject().value("rms").toObject();
	const auto alternate =
		raw.value("sidecar").toObject().value("features").toObject().value("rhythm_map").toObject();
	const auto durationValue = meta.contains("durationMs") ? meta.value("durationMs")
				   : rms.contains("duration")  ? rms.value("duration")
							       : rhythmic.value("duration");
	const auto tempo = rhythmic.contains("tempo") ? rhythmic.value("tempo") : meta.value("bpm");
	if (!positive(durationValue) || !positive(tempo) ||
	    (meta.contains("bpm") &&
	     (!positive(meta.value("bpm")) || std::abs(meta.value("bpm").toDouble() - tempo.toDouble()) > 1e-8)))
		return {};
	const double seconds = durationValue.toDouble() / (meta.contains("durationMs") ? 1000. : 1.);
	if (seconds <= 0 || seconds > 1e9)
		return {};
	auto timing = [&](const char *key, std::vector<double> &out) {
		bool seen = false;
		for (const auto &alias : {rhythmic, raw.value("rhythmMap").toObject(), alternate}) {
			if (!alias.contains(key))
				continue;
			const auto value = alias.value(key);
			if (!value.isArray())
				return false;
			const auto array = value.toArray();
			if (array.size() > MaxCues || (seen && size_t(array.size()) != out.size()))
				return false;
			double previous = -1;
			for (qsizetype i = 0; i < array.size(); ++i) {
				const auto v = array.at(i);
				const auto t = v.toDouble();
				if (!v.isDouble() || !std::isfinite(t) || t < 0 || t <= previous ||
				    t > seconds + .001 || (seen && std::abs(t - out[size_t(i)]) > 1e-8))
					return false;
				if (!seen)
					out.push_back(t);
				previous = t;
			}
			seen = true;
		}
		return true;
	};
	std::vector<double> beats, downbeats, onsets;
	if (!timing("beats", beats) || !timing("downbeats", downbeats) || !timing("onsets", onsets))
		return {};
	const auto sourceHash = meta.value("sourceAudioSha256");
	if (!sourceHash.isUndefined() && !fingerprint(sourceHash))
		return {};

	bool current = false;
	const auto sr = meta.value("sampleRate"), fps = rms.value("fps");
	if (beats.size() >= 4 && positive(sr) && positive(fps)) {
		const double sampleRate = sr.toDouble();
		const double hop = std::floor(sampleRate / fps.toDouble());
		if (std::isfinite(hop) && hop > 0) {
			auto lattice = [&](double step) {
				return std::all_of(beats.begin(), beats.end(), [&](double t) {
					const double frame = t * sampleRate / step;
					return std::isfinite(frame) && std::abs(frame - std::round(frame)) < 1e-6;
				});
			};
			current = lattice(hop);
		}
	}
	if (!current)
		return {}; // Never consume outdated or unqualified beat clocks.
	if (meta.contains("rhythmClockRepair")) {
		const auto repair = meta.value("rhythmClockRepair").toObject();
		const auto verified = repair.value("verifiedRhythmAudioSha256");
		if (!current || repair.value("method").toString() != "legacy-512-hop-exact-fresh-match-v1" ||
		    !fingerprint(repair.value("sourceSidecarSha256")) || !fingerprint(verified) ||
		    (!sourceHash.isUndefined() &&
		     sourceHash.toString().compare(verified.toString(), Qt::CaseInsensitive)))
			return {};
	}
	// Downbeats and onsets share the accent lane, so de-duplicate identical
	// timestamps. Only the clock-lattice-qualified beats/downbeats are used.
	onsets.insert(onsets.end(), downbeats.begin(), downbeats.end());
	std::sort(onsets.begin(), onsets.end());
	onsets.erase(std::unique(onsets.begin(), onsets.end()), onsets.end());
	if (beats.size() + onsets.size() == 0 || beats.size() + onsets.size() > MaxCues)
		return {};

	CueImport result;
	auto append = [&](const std::vector<double> &times, const QString &kind) {
		for (size_t i = 0; i < times.size(); ++i)
			result.events.append(QJsonObject{{"id", kind + QString::number(i)},
							 {"type", kind},
							 {"timeMs", times[i] * 1000},
							 {"strength", 1.}});
	};
	append(beats, "beat_pulse");
	append(onsets, "accent_hit");
	result.description = QStringLiteral("Droplette · beat and accent cues");
	return result;
}
} // namespace droplette
