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
	QString uuid, type, id, label, parentUuid; // parent is required for filter bindings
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
	const auto validUuid = [](const QString &id) {
		return !QUuid(id).isNull() && QUuid(id).toString(QUuid::WithoutBraces) == id;
	};
	return validUuid(b.uuid) && (b.parentUuid.isEmpty() || (validUuid(b.parentUuid) && b.parentUuid != b.uuid)) &&
	       typePattern.match(b.type).hasMatch() && idPattern.match(b.id).hasMatch() &&
	       !b.label.trimmed().isEmpty() && b.label.size() <= 120 &&
	       std::all_of(b.label.cbegin(), b.label.cend(), [](QChar c) { return c.isPrint(); });
}
inline QString encode(const Binding &b)
{
	QJsonObject obj{{"uuid", b.uuid}, {"type", b.type}, {"id", b.id}, {"label", b.label}};
	if (!b.parentUuid.isEmpty())
		obj.insert("parentUuid", b.parentUuid);
	return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}
inline std::optional<Binding> decode(const QString &payload)
{
	if (payload.size() > 2048)
		return {};
	const auto obj = QJsonDocument::fromJson(payload.toUtf8()).object();
	if (obj.contains("parentUuid") && !obj["parentUuid"].isString())
		return {};
	Binding b{obj["uuid"].toString(), obj["type"].toString(), obj["id"].toString(), obj["label"].toString(),
		  obj["parentUuid"].toString()};
	return valid(b) ? std::optional<Binding>(b) : std::nullopt;
}
inline bool filterUsable(obs_source_t *filter)
{
	// Normal OBS filters are private. A public parent is their identity scope.
	return filter && obs_source_get_type(filter) == OBS_SOURCE_TYPE_FILTER && !obs_source_removed(filter);
}
inline bool attached(obs_source_t *parent, obs_source_t *filter)
{
	if (!usable(parent) || !filterUsable(filter))
		return false;
	struct Match {
		obs_source_t *filter;
		bool found = false;
	} match{filter};
	obs_source_enum_filters(
		parent,
		[](obs_source_t *, obs_source_t *candidate, void *p) {
			auto &m = *static_cast<Match *>(p);
			if (candidate == m.filter)
				m.found = true;
		},
		&match);
	return match.found;
}
inline QList<Binding> descriptors(obs_source_t *source, obs_source_t *parent = nullptr)
{
	if (parent ? !attached(parent, source)
		   : (!usable(source) || obs_source_get_type(source) == OBS_SOURCE_TYPE_FILTER))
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
			  obj["label"].toString(), parent ? QString::fromUtf8(obs_source_get_uuid(parent)) : QString()};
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
	obs_enum_all_sources(
		[](void *p, obs_source_t *source) {
			auto &list = *static_cast<QList<Source> *>(p);
			if (usable(source) && (obs_source_get_type(source) == OBS_SOURCE_TYPE_INPUT ||
					       obs_source_get_type(source) == OBS_SOURCE_TYPE_SCENE))
				if (auto *ref = obs_source_get_ref(source))
					list.append(Source(ref, obs_source_release));
			return list.size() < 512;
		},
		&sources);
	QList<Choice> result;
	int remaining = 512;
	auto append = [&](const Source &source, const Source &parent) {
		if (!remaining || result.size() >= 256)
			return;
		--remaining;
		const auto name = QString::fromUtf8(obs_source_get_name(source.get()));
		const auto path = parent ? QString::fromUtf8(obs_source_get_name(parent.get())) + " / " + name : name;
		for (const auto &b : descriptors(source.get(), parent.get())) {
			result.append({path, b});
			if (result.size() >= 256)
				return;
		}
	};
	for (const auto &source : sources) {
		if (!remaining || result.size() >= 256)
			break;
		append(source, {});
		QList<Source> filters;
		struct Inventory {
			QList<Source> *list;
			int limit;
		} inventory{&filters, remaining};
		obs_source_enum_filters(
			source.get(),
			[](obs_source_t *, obs_source_t *filter, void *p) {
				auto &i = *static_cast<Inventory *>(p);
				if (i.list->size() < i.limit && filterUsable(filter))
					if (auto *ref = obs_source_get_ref(filter))
						i.list->append(Source(ref, obs_source_release));
			},
			&inventory);
		// Do not invoke a provider under the parent's filter-list lock.
		for (const auto &filter : filters)
			append(filter, source);
	}
	return result;
}
struct Resolved {
	Source source, parent;
	explicit operator bool() const { return bool(source); }
	obs_source_t *get() const { return source.get(); }
};
inline Resolved resolve(const Binding &b)
{
	if (!valid(b))
		return {};
	Source source, parent;
	if (!b.parentUuid.isEmpty()) {
		parent = Source(obs_get_source_by_uuid(b.parentUuid.toUtf8().constData()), obs_source_release);
		if (!usable(parent.get()))
			return {};
		struct Match {
			const Binding &binding;
			Source result;
		} match{b, {}};
		obs_source_enum_filters(
			parent.get(),
			[](obs_source_t *, obs_source_t *filter, void *p) {
				auto &m = *static_cast<Match *>(p);
				if (!m.result && filterUsable(filter) &&
				    QString::fromUtf8(obs_source_get_uuid(filter)) == m.binding.uuid)
					if (auto *ref = obs_source_get_ref(filter))
						m.result = Source(ref, obs_source_release);
			},
			&match);
		source = std::move(match.result);
	} else {
		source = Source(obs_get_source_by_uuid(b.uuid.toUtf8().constData()), obs_source_release);
		if (!usable(source.get()) || obs_source_get_type(source.get()) == OBS_SOURCE_TYPE_FILTER)
			return {};
	}
	if (!source || QString::fromUtf8(obs_source_get_unversioned_id(source.get())) != b.type)
		return {};
	const auto actions = descriptors(source.get(), parent.get());
	if (std::none_of(actions.cbegin(), actions.cend(),
			 [&](const Binding &a) { return a.id == b.id && a.label == b.label; }))
		return {};
	return {std::move(source), std::move(parent)};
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
