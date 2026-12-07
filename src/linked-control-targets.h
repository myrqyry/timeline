#pragma once
#include "macro-strip-dock.h"
#include "macro-button-model.h"
#include "macro-serialization.h"
#include <obs-frontend-api.h>
#include <util/bmem.h>
#include <QJsonDocument>
#include <QJsonArray>
#include <QHash>
#include <algorithm>

namespace LinkedControl {
inline QString collection()
{
	char *raw = obs_frontend_get_current_scene_collection();
	const QString value = QString::fromUtf8(raw ? raw : "");
	bfree(raw);
	return value;
}
struct Choice {
	QString label, id;
	QJsonObject record;
};
inline QList<Choice> choices(MacroStripDock *dock)
{
	QList<Choice> result;
	if (!dock)
		return result;
	const auto root = dock->toJson();
	auto append = [&](const QJsonObject &strip) {
		const auto name = strip["name"].toString("Macro Strip");
		for (const auto value : strip["buttons"].toArray()) {
			const auto record = value.toObject();
			const auto kind = record["control"].toString();
			if ((kind == "linked-knob" || kind == "linked-slider") && !record["id"].toString().isEmpty())
				result.append(
					{name + " / " + record["label"].toString(), record["id"].toString(), record});
		}
	};
	if (root["version"].toInt() == 2) {
		for (const auto value : root["strips"].toArray())
			append(value.toObject());
		for (const auto value : root["individualStrips"].toArray())
			append(value.toObject());
	} else
		append(root);
	// IDs duplicated across strips must never resolve to an arbitrary control.
	QHash<QString, int> counts;
	for (const auto &entry : result)
		++counts[entry.id];
	result.erase(std::remove_if(result.begin(), result.end(),
				    [&](const auto &entry) { return counts.value(entry.id) != 1; }),
		     result.end());
	return result;
}
inline std::optional<MacroButton> decode(const QJsonObject &record)
{
	MacroButtonModel model;
	if (!MacroSerialization::fromJsonDocument(QJsonDocument(QJsonObject{{"buttons", QJsonArray{record}}}), model) ||
	    model.count() != 1)
		return std::nullopt;
	return model.buttons().first();
}
} // namespace LinkedControl
