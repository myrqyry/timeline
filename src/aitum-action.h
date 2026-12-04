// Optional native, in-process Aitum vendor interface. Never fall back to a
// broad canvas/outputs request when an explicit target has disappeared.
#pragma once
#include "plugin-integrations.h"
#include <obs.h>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSet>
#include <optional>
#if OBS_TIMELINE_HAS_WEBSOCKET
#include <obs-websocket-api.h>
#endif
namespace AitumAction {
struct Binding {
	QString operation, target, type, canvas, scene;
};
struct Choice {
	QString label;
	Binding binding;
};
inline bool validText(const QString &s)
{
	return !s.isEmpty() && s.size() <= 256 && !s.contains(QChar(0)) && s == s.trimmed();
}
inline bool groupAction(const QString &op)
{
	return op == "start_all_streams" || op == "stop_all_streams" || op == "start_all_recordings" ||
	       op == "stop_all_recordings";
}
inline bool outputAction(const QString &op)
{
	return op == "start_output" || op == "stop_output" || op == "save_backtrack";
}
inline bool valid(const Binding &b)
{
	if (groupAction(b.operation))
		return b.target.isEmpty() && b.type.isEmpty() && b.canvas.isEmpty() && b.scene.isEmpty();
	if (outputAction(b.operation))
		return validText(b.target) && validText(b.type) && b.canvas.isEmpty() && b.scene.isEmpty();
	if (b.operation == "switch_dock_mode")
		return validText(b.target) && b.type.isEmpty() && b.canvas.isEmpty() && b.scene.isEmpty();
	if (b.operation == "switch_scene")
		return b.target.isEmpty() && b.type.isEmpty() && validText(b.canvas) && validText(b.scene);
	return false;
}
inline QString encode(const Binding &b)
{
	if (!valid(b))
		return {};
	return QString::fromUtf8(QJsonDocument(QJsonObject{{"version", 1},
							   {"operation", b.operation},
							   {"target", b.target},
							   {"type", b.type},
							   {"canvas", b.canvas},
							   {"scene", b.scene}})
					 .toJson(QJsonDocument::Compact));
}
inline std::optional<Binding> decode(const QString &text)
{
	if (text.isEmpty() || text.size() > 4096)
		return {};
	auto doc = QJsonDocument::fromJson(text.toUtf8());
	if (!doc.isObject())
		return {};
	auto o = doc.object();
	if (o["version"].toInt() != 1)
		return {};
	for (auto key : {"operation", "target", "type", "canvas", "scene"})
		if (!o[key].isString())
			return {};
	Binding b{o["operation"].toString(), o["target"].toString(), o["type"].toString(), o["canvas"].toString(),
		  o["scene"].toString()};
	if (!valid(b))
		return {};
	return b;
}
inline std::optional<QJsonObject> request(const QString &operation, const QJsonObject &args = {})
{
#if OBS_TIMELINE_HAS_WEBSOCKET
	if (!PluginIntegrations::instance().actionAvailable(TimelineEventType::AitumAction))
		return {};
	auto bytes = QJsonDocument(QJsonObject{{"vendorName", "aitum-stream-suite"},
					       {"requestType", operation},
					       {"requestData", args}})
			     .toJson(QJsonDocument::Compact);
	auto *data = obs_data_create_from_json(bytes.constData());
	if (!data)
		return {};
	auto *response = obs_websocket_call_request("CallVendorRequest", data);
	obs_data_release(data);
	if (!response)
		return {};
	std::optional<QJsonObject> result;
	if (response->status_code == 100 && response->response_data) {
		auto json = QJsonDocument::fromJson(response->response_data).object().value("responseData").toObject();
		if (json.value("success").toBool(false))
			result = json;
	}
	obs_websocket_request_response_free(response);
	return result;
#else
	Q_UNUSED(operation);
	Q_UNUSED(args);
	return {};
#endif
}
inline std::optional<QJsonObject> unique(const QJsonArray &items, const QString &key, const QString &value)
{
	std::optional<QJsonObject> match;
	for (const QJsonValue v : items) {
		auto o = v.toObject();
		if (o.value(key).toString() != value)
			continue;
		if (match)
			return {};
		match = o;
	}
	return match;
}
inline QList<Choice> choices()
{
	QList<Choice> list;
	auto add = [&](QString name, Binding b) {
		if (valid(b) && list.size() < 512)
			list.append({std::move(name), std::move(b)});
	};
	if (auto outputs = request("get_outputs")) {
		auto array = outputs->value("outputs").toArray();
		for (const QJsonValue v : array) {
			auto o = v.toObject();
			auto name = o["name"].toString(), type = o["type"].toString();
			if (!unique(array, "name", name))
				continue;
			add("Start " + name, {"start_output", name, type, {}, {}});
			add("Stop " + name, {"stop_output", name, type, {}, {}});
			if (type == "backtrack")
				add("Save replay: " + name, {"save_backtrack", name, type, {}, {}});
		}
		for (auto p : {qMakePair(QString("Start all configured streams"), QString("start_all_streams")),
			       qMakePair(QString("Stop all configured streams"), QString("stop_all_streams")),
			       qMakePair(QString("Start all configured recordings"), QString("start_all_recordings")),
			       qMakePair(QString("Stop all configured recordings"), QString("stop_all_recordings"))})
			add(p.first, {p.second, {}, {}, {}, {}});
	}
	if (auto modes = request("get_dock_modes")) {
		auto a = modes->value("modes").toArray();
		for (const QJsonValue v : a) {
			auto name = v.toObject()["name"].toString();
			if (unique(a, "name", name))
				add("Workspace: " + name, {"switch_dock_mode", name, {}, {}, {}});
		}
	}
	if (auto canvases = request("get_canvas")) {
		int visited = 0;
		auto a = canvases->value("canvas").toArray();
		for (const QJsonValue v : a) {
			auto c = v.toObject();
			auto id = c["uuid"].toString();
			if (c["type"] != "extra" || !validText(id) || !unique(a, "uuid", id))
				continue;
			if (++visited > 16)
				break;
			if (auto scenes = request("get_scenes", {{"canvas", id}})) {
				auto sa = scenes->value("scenes").toArray();
				for (auto scene : sa) {
					auto o = scene.toObject();
					auto uuid = o["uuid"].toString();
					if (unique(sa, "uuid", uuid))
						add(c["name"].toString() + ": " + o["name"].toString(),
						    {"switch_scene", {}, {}, id, uuid});
				}
			}
		}
	}
	return list;
}
inline bool dispatch(const Binding &b)
{
	if (!valid(b) || !PluginIntegrations::instance().actionAvailable(TimelineEventType::AitumAction))
		return false;
	QJsonObject args;
	if (outputAction(b.operation)) {
		auto outputs = request("get_outputs");
		if (!outputs)
			return false;
		auto row = unique(outputs->value("outputs").toArray(), "name", b.target);
		if (!row || row->value("type").toString() != b.type ||
		    (b.operation == "save_backtrack" && b.type != "backtrack"))
			return false;
		args["output"] = b.target;
	} else if (groupAction(b.operation)) {
		if (!request("get_outputs"))
			return false;
	} else if (b.operation == "switch_dock_mode") {
		auto modes = request("get_dock_modes");
		if (!modes || !unique(modes->value("modes").toArray(), "name", b.target))
			return false;
		args["mode"] = b.target;
	} else if (b.operation == "switch_scene") {
		auto canvases = request("get_canvas");
		if (!canvases)
			return false;
		auto canvas = unique(canvases->value("canvas").toArray(), "uuid", b.canvas);
		if (!canvas || canvas->value("type") != "extra")
			return false;
		auto scenes = request("get_scenes", {{"canvas", b.canvas}});
		if (!scenes)
			return false;
		auto scene = unique(scenes->value("scenes").toArray(), "uuid", b.scene);
		if (!scene || !validText(scene->value("name").toString()))
			return false;
		args["canvas"] = b.canvas;
		args["scene"] = scene->value("name").toString();
	}
	return request(b.operation, args).has_value();
}
} // namespace AitumAction
