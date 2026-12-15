#include "timeline-serialization.h"
#include <QFile>
#include <QSaveFile>
#include <QSet>

namespace {
const QSet<QString> &knownRootKeys()
{
	static const QSet<QString> keys{"schemaVersion", "events", "settings"};
	return keys;
}
const QSet<QString> &knownSettingsKeys()
{
	static const QSet<QString> keys{"loop",
					"endTime",
					"snap",
					"snapIntervalMs",
					"bpm",
					"gridToBpm",
					"noteLengthBeats",
					"centerControls",
					"alternatingBg",
					"compactMode",
					"showEndTimeOnDock",
					"showRecordButton",
					"currentTimeMs",
					"zoomPixelsPerSecond"};
	return keys;
}
QJsonObject unknownKeys(const QJsonObject &source, const QSet<QString> &known)
{
	QJsonObject result;
	for (auto it = source.constBegin(); it != source.constEnd(); ++it)
		if (!known.contains(it.key()))
			result[it.key()] = it.value();
	return result;
}
} // namespace

QJsonObject TimelineSerialization::toJsonObject(const TimelineModel &model, bool loop, double endTimeSeconds, bool snap,
						double snapIntervalMs, double bpm, bool gridToBpm,
						double noteLengthBeats, bool centerControls, bool alternatingBg,
						bool compactMode, bool showEndTimeOnDock, double currentTimeMs,
						double zoomPixelsPerSecond, bool showRecordButton,
						const QJsonObject &preservedRoot, const QJsonObject &preservedSettings)
{
	QJsonObject root;
	// Unknown future keys from a newer document survive a round-trip.
	for (auto it = preservedRoot.constBegin(); it != preservedRoot.constEnd(); ++it)
		if (!knownRootKeys().contains(it.key()))
			root[it.key()] = it.value();
	root["schemaVersion"] = 1;
	root["events"] = model.toJson();

	QJsonObject settings;
	settings["loop"] = loop;
	settings["endTime"] = endTimeSeconds;
	settings["snap"] = snap;
	settings["snapIntervalMs"] = snapIntervalMs;
	settings["bpm"] = bpm;
	settings["gridToBpm"] = gridToBpm;
	settings["noteLengthBeats"] = noteLengthBeats;
	settings["centerControls"] = centerControls;
	settings["alternatingBg"] = alternatingBg;
	settings["compactMode"] = compactMode;
	settings["showEndTimeOnDock"] = showEndTimeOnDock;
	settings["showRecordButton"] = showRecordButton;
	settings["currentTimeMs"] = currentTimeMs;
	settings["zoomPixelsPerSecond"] = zoomPixelsPerSecond;
	for (auto it = preservedSettings.constBegin(); it != preservedSettings.constEnd(); ++it)
		if (!knownSettingsKeys().contains(it.key()))
			settings[it.key()] = it.value();
	root["settings"] = settings;
	return root;
}

bool TimelineSerialization::fromJsonDocument(const QJsonDocument &doc, TimelineModel &model,
					     TimelineDocument &outDocument, QString *errorMessage)
{
	if (doc.isArray()) {
		// Legacy format
		model.fromJson(doc.array());
		outDocument.events = doc.array();
		return true;
	}

	if (!doc.isObject()) {
		if (errorMessage) {
			*errorMessage = "Timeline JSON must be an array or object";
		}
		return false;
	}

	const QJsonObject root = doc.object();
	if (!root["events"].isArray()) {
		if (errorMessage)
			*errorMessage = "Timeline JSON requires an events array";
		return false;
	}
	// Explicit schema marker: absent = legacy (0). A future version this
	// build cannot interpret must not silently drop its unknown fields.
	const auto versionValue = root["schemaVersion"];
	if (!versionValue.isUndefined() &&
	    (!versionValue.isDouble() || versionValue.toDouble() != versionValue.toInt(-1) ||
	     versionValue.toInt(-1) < 1 || versionValue.toInt(-1) > 1000000)) {
		if (errorMessage)
			*errorMessage = "Timeline JSON has an invalid schemaVersion";
		return false;
	}
	outDocument.schemaVersion = versionValue.isUndefined() ? 0 : versionValue.toInt();
	outDocument.preservedRoot = unknownKeys(root, knownRootKeys());
	const QJsonArray events = root["events"].toArray();
	model.fromJson(events);

	outDocument.events = events;
	const QJsonObject settings = root["settings"].toObject();
	outDocument.preservedSettings = unknownKeys(settings, knownSettingsKeys());
	outDocument.loop = settings["loop"].toBool(false);
	outDocument.endTimeSeconds = settings["endTime"].toDouble(0.0);
	outDocument.snap = settings["snap"].toBool(false);
	outDocument.snapIntervalMs = settings["snapIntervalMs"].toDouble(500.0);
	outDocument.bpm = settings["bpm"].toDouble(120.0);
	outDocument.gridToBpm = settings["gridToBpm"].toBool(false);
	outDocument.noteLengthBeats = settings["noteLengthBeats"].toDouble(1.0);
	outDocument.centerControls = settings["centerControls"].toBool(true);
	outDocument.alternatingBg = settings["alternatingBg"].toBool(false);
	outDocument.compactMode = settings["compactMode"].toBool(false);
	outDocument.showEndTimeOnDock = settings["showEndTimeOnDock"].toBool(true);
	outDocument.showRecordButton = settings["showRecordButton"].toBool(true);
	outDocument.currentTimeMs = settings["currentTimeMs"].toDouble(0.0);
	outDocument.zoomPixelsPerSecond = settings["zoomPixelsPerSecond"].toDouble(100.0);
	return true;
}

bool TimelineSerialization::saveToFile(const QString &filePath, const QJsonObject &root, QString *errorMessage)
{
	QSaveFile file(filePath);
	if (!file.open(QIODevice::WriteOnly)) {
		if (errorMessage) {
			*errorMessage = "Failed to open file for writing: " + file.errorString();
		}
		return false;
	}

	const QJsonDocument doc(root);
	const QByteArray json = doc.toJson();
	if (file.write(json) != json.size()) {
		if (errorMessage) {
			*errorMessage = "Failed to write timeline JSON";
		}
		return false;
	}

	if (!file.commit()) {
		if (errorMessage) {
			*errorMessage = "Failed to commit and finalize save: " + file.errorString();
		}
		return false;
	}

	return true;
}

bool TimelineSerialization::loadFromFile(const QString &filePath, QJsonDocument &outDoc, QString *errorMessage)
{
	QFile file(filePath);
	if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
		if (errorMessage) {
			*errorMessage = "Failed to open timeline file";
		}
		return false;
	}

	QJsonParseError parseError;
	outDoc = QJsonDocument::fromJson(file.readAll(), &parseError);
	file.close();
	if (parseError.error != QJsonParseError::NoError) {
		if (errorMessage) {
			*errorMessage = parseError.errorString();
		}
		return false;
	}

	return true;
}
