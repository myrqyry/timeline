#pragma once
#include "shared-synapse/audience_envelope_v1.hpp"
#include "music-intent-v1.h"
#include <obs.hpp>
#include <QByteArray>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <cstring>

namespace synapse {
inline constexpr const char *browserSignalEvent = "synapseBrowserSignalV1";
inline constexpr const char *browserLinkKey = "timeline_synapse_browser_link_v1";

// Persist a destination fingerprint, not the URL (which can contain secrets).
inline QString browserSignalIdentity(obs_source_t *source)
{
	if (!source || obs_source_removed(source) ||
	    std::strcmp(obs_source_get_unversioned_id(source), "browser_source") != 0)
		return {};
	OBSDataAutoRelease settings(obs_source_get_settings(source));
	const bool local = obs_data_get_bool(settings, "is_local_file");
	const auto path = QByteArray(obs_data_get_string(settings, local ? "local_file" : "url"));
	if (path.isEmpty() || path.size() > 16384)
		return {};
	return QString::fromLatin1(QCryptographicHash::hash((local ? QByteArray("file:") : QByteArray("url:")) + path,
							    QCryptographicHash::Sha256)
					   .toHex());
}
inline bool browserSignalLinked(obs_source_t *source)
{
	const auto identity = browserSignalIdentity(source);
	if (identity.isEmpty())
		return false;
	OBSDataAutoRelease data(obs_source_get_private_settings(source));
	return identity == QString::fromUtf8(obs_data_get_string(data, browserLinkKey));
}
inline bool setBrowserSignalLink(obs_source_t *source, const QString &expected, bool linked)
{
	if (expected.isEmpty() || browserSignalIdentity(source) != expected)
		return false;
	OBSDataAutoRelease data(obs_source_get_private_settings(source));
	obs_data_set_string(data, browserLinkKey, linked ? expected.toLatin1().constData() : "");
	return true;
}

// Translate each observation's original monotonic age, not polling time.
// Rounding up avoids extending validity. No IDs, rooms, or settings writes.
inline QByteArray browserSignalPayload(const AudienceEnvelopeV1 &a, const synapse_music_intent_v1 &m,
				       uint64_t monotonic, qint64 wall)
{
	auto translated = [&](uint64_t timestamp) {
		return wall - qint64((monotonic - timestamp + 999999) / 1000000);
	};
	QJsonObject result{{"version", 1},
			   {"timestamp", double(wall)},
			   {"audience", QJsonValue::Null},
			   {"music", QJsonValue::Null}};
	if (valid_audience_v1(a, monotonic))
		result["audience"] = QJsonObject{{"level", double(a.level)},
						 {"participants", int(a.participants)},
						 {"timestamp", double(translated(a.timestamp_ns))}};
	if (synapse_music_intent_valid(&m, monotonic)) {
		QJsonArray levels;
		for (float level : m.levels)
			levels.append(double(level));
		result["music"] = QJsonObject{{"levels", levels}, {"timestamp", double(translated(m.timestamp_ns))}};
	}
	return QJsonDocument(result).toJson(QJsonDocument::Compact);
}
inline bool dispatchBrowserSignal(obs_source_t *source, const QByteArray &payload)
{
	if (!browserSignalLinked(source) || payload.isEmpty() || payload.size() > 2048)
		return false;
	calldata_t data;
	calldata_init(&data);
	calldata_set_string(&data, "eventName", browserSignalEvent);
	calldata_set_string(&data, "jsonString", payload.constData());
	const bool sent = proc_handler_call(obs_source_get_proc_handler(source), "javascript_event", &data);
	calldata_free(&data);
	return sent;
}
} // namespace synapse
