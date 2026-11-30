#pragma once

#include <obs.h>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <memory>
#include <optional>

namespace NativeSourceAction {
struct Binding {
	QString uuid, type, id, label;
};
struct Choice {
	QString name;
	Binding binding;
};
using Source = std::shared_ptr<obs_source_t>;
inline bool usable(obs_source_t *source)
{
	return source && !obs_obj_is_private(source) && !obs_source_removed(source);
}
inline bool valid(const Binding &b)
{
	static const QRegularExpression idPattern("^[a-z][a-z0-9_.-]{0,63}$");
	static const QRegularExpression typePattern("^[a-zA-Z0-9_.-]{1,160}$");
	return !QUuid(b.uuid).isNull() && QUuid(b.uuid).toString(QUuid::WithoutBraces) == b.uuid &&
	       typePattern.match(b.type).hasMatch() && idPattern.match(b.id).hasMatch() &&
	       !b.label.trimmed().isEmpty() && b.label.size() <= 120 &&
	       std::all_of(b.label.cbegin(), b.label.cend(), [](QChar c) { return c.isPrint(); });
}
inline QString encode(const Binding &b)
{
	return QString::fromUtf8(
		QJsonDocument(QJsonObject{{"uuid", b.uuid}, {"type", b.type}, {"id", b.id}, {"label", b.label}})
			.toJson(QJsonDocument::Compact));
}
inline std::optional<Binding> decode(const QString &payload)
{
	if (payload.size() > 2048)
		return {};
	const auto obj = QJsonDocument::fromJson(payload.toUtf8()).object();
	Binding b{obj["uuid"].toString(), obj["type"].toString(), obj["id"].toString(), obj["label"].toString()};
	return valid(b) ? std::optional<Binding>(b) : std::nullopt;
}
inline QList<Binding> descriptors(obs_source_t *source)
{
	if (!usable(source))
		return {};
	calldata_t call;
	calldata_init(&call);
	QByteArray payload;
	if (proc_handler_call(obs_source_get_proc_handler(source), "mqr_source_actions_v1", &call)) {
		const char *raw = calldata_string(&call, "json");
		if (raw) {
			int n = 0;
			while (n <= 8192 && raw[n])
				++n;
			if (n <= 8192)
				payload = QByteArray(raw, n);
		}
	}
	calldata_free(&call);
	const auto doc = QJsonDocument::fromJson(payload);
	if (!doc.isArray() || doc.array().size() > 32)
		return {};
	QList<Binding> result;
	QSet<QString> seen;
	for (const auto value : doc.array()) {
		const auto obj = value.toObject();
		Binding b{QString::fromUtf8(obs_source_get_uuid(source)),
			  QString::fromUtf8(obs_source_get_unversioned_id(source)), obj["id"].toString(),
			  obj["label"].toString()};
		if (!valid(b) || seen.contains(b.id))
			return {};
		seen.insert(b.id);
		result.append(b);
	}
	return result;
}
inline QList<Choice> choices()
{
	QList<Source> sources;
	obs_enum_sources(
		[](void *p, obs_source_t *source) {
			auto &list = *static_cast<QList<Source> *>(p);
			if (usable(source))
				if (auto *ref = obs_source_get_ref(source))
					list.append(Source(ref, obs_source_release));
			return list.size() < 512;
		},
		&sources);
	QList<Choice> result;
	for (const auto &source : sources) {
		for (const auto &b : descriptors(source.get())) {
			result.append({QString::fromUtf8(obs_source_get_name(source.get())), b});
			if (result.size() >= 256)
				return result;
		}
	}
	return result;
}
inline Source resolve(const Binding &b)
{
	if (!valid(b))
		return {};
	Source source(obs_get_source_by_uuid(b.uuid.toUtf8().constData()), obs_source_release);
	if (!usable(source.get()) || QString::fromUtf8(obs_source_get_unversioned_id(source.get())) != b.type)
		return {};
	const auto actions = descriptors(source.get());
	if (std::none_of(actions.cbegin(), actions.cend(),
			 [&](const Binding &a) { return a.id == b.id && a.label == b.label; }))
		return {};
	return source;
}
inline bool available(const Binding &b)
{
	return bool(resolve(b));
}
inline bool dispatch(const Binding &b)
{
	auto source = resolve(b);
	if (!source)
		return false;
	calldata_t call;
	calldata_init(&call);
	const auto id = b.id.toUtf8();
	calldata_set_string(&call, "id", id.constData());
	const bool accepted =
		proc_handler_call(obs_source_get_proc_handler(source.get()), "mqr_source_action_v1", &call) &&
		calldata_bool(&call, "accepted");
	calldata_free(&call);
	return accepted;
}
} // namespace NativeSourceAction
