#pragma once

#include "event-types.h"
#include "filter-target.h"
#include "media-target.h"
#include "macro-parameter.h"
#include "obs-executor.h"
#include "scene-item-target.h"
#include "scene-target.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace CueTargetRepair {
enum class Family { Unsupported, Scene, Visibility, Filter, Media, Parameter };
inline Family family(const TimelineEvent &cue)
{
	switch (cue.type) {
	case TimelineEventType::SceneSwitch:
	case TimelineEventType::DataConditionalScene:
		return Family::Scene;
	case TimelineEventType::SourceShow:
	case TimelineEventType::SourceHide:
		return Family::Visibility;
	case TimelineEventType::FilterEnable:
	case TimelineEventType::FilterDisable:
		return Family::Filter;
	case TimelineEventType::MediaStart:
	case TimelineEventType::MediaStop:
	case TimelineEventType::MediaPause:
	case TimelineEventType::MediaResume:
	case TimelineEventType::MediaSeekTo:
		return Family::Media;
	case TimelineEventType::SetParameterValue:
		return Family::Parameter;
	default:
		return Family::Unsupported;
	}
}
inline std::optional<MacroParameter::DefinedValue> parameter(const TimelineEvent &cue)
{
	if (auto value = MacroParameter::decodeValue(cue.data.toString()))
		return value;
	if (auto ramp = MacroParameter::decodeRamp(cue.data.toString()))
		return ramp->start;
	return {};
}
inline QString tuple(const QJsonArray &values)
{
	return QString::fromUtf8(QJsonDocument(values).toJson(QJsonDocument::Compact));
}
// Group by stored target identity, not by the editable display name or action.
inline QString groupKey(const TimelineEvent &cue)
{
	const auto payload = cue.data.toString();
	const auto kind = family(cue);
	QJsonArray key{int(kind)};
	switch (kind) {
	case Family::Scene:
		key.append(cue.sourceName);
		break;
	case Family::Visibility:
		key.append(SceneItemTarget::isExplicit(payload) ? payload : tuple({cue.sourceName}));
		break;
	case Family::Filter:
		key.append(FilterTarget::isExplicit(payload) ? payload : tuple({cue.sourceName, cue.filterName}));
		break;
	case Family::Media: {
		const auto media = MediaTarget::decode(payload);
		if (!media.valid || (cue.type == TimelineEventType::MediaSeekTo && media.uuid.isEmpty()))
			return {};
		key.append(media.uuid.isEmpty() ? tuple({cue.sourceName}) : media.uuid);
		break;
	}
	case Family::Parameter:
		if (const auto value = parameter(cue)) {
			key.append(MacroParameter::bindingIdentity(value->binding));
			key.append(int(value->binding.type));
		} else
			return {};
		break;
	default:
		return {};
	}
	return tuple(key);
}
inline QString groupLabel(const TimelineEvent &cue)
{
	switch (family(cue)) {
	case Family::Scene:
		return QStringLiteral("Scene: %1").arg(cue.sourceName);
	case Family::Visibility:
		return QStringLiteral("Scene item: %1").arg(cue.sourceName);
	case Family::Filter:
		return QStringLiteral("Filter: %1 / %2").arg(cue.sourceName, cue.filterName);
	case Family::Media:
		return QStringLiteral("Media: %1").arg(cue.sourceName);
	case Family::Parameter:
		if (const auto value = parameter(cue))
			return QStringLiteral("Parameter: %1 (%2)").arg(cue.sourceName, value->binding.key);
		break;
	default:
		break;
	}
	return {};
}
struct Choice {
	QString label, id;
};
using Choices = QList<Choice>;

inline std::optional<TimelineEvent> rebind(const TimelineEvent &cue, const QString &id)
{
	TimelineEvent next = cue;
	switch (family(cue)) {
	case Family::Scene: {
		OBSSourceAutoRelease scene(SceneTarget::resolve(id));
		if (!scene || !obs_source_is_scene(scene))
			return {};
		// Existing scene cues store a name and transition/condition payload.
		next.sourceName = QString::fromUtf8(obs_source_get_name(scene));
		break;
	}
	case Family::Visibility:
		if (!SceneItemTarget::withExact(id, [&](obs_sceneitem_t *item) {
			    next.sourceName = QString::fromUtf8(obs_source_get_name(obs_sceneitem_get_source(item)));
		    }))
			return {};
		next.data = id;
		break;
	case Family::Filter: {
		FilterTarget::Selection selection;
		if (!FilterTarget::decode(id, selection))
			return {};
		OBSSourceAutoRelease owner(obs_get_source_by_uuid(selection.sourceUuid.toUtf8().constData()));
		OBSSourceAutoRelease filter(FilterTarget::resolveOwned(owner, selection.filterUuid));
		if (!filter)
			return {};
		next.sourceName = QString::fromUtf8(obs_source_get_name(owner));
		next.filterName = QString::fromUtf8(obs_source_get_name(filter));
		next.data = id;
		break;
	}
	case Family::Media: {
		const auto old = MediaTarget::decode(cue.data.toString());
		if (!old.valid || (cue.type == TimelineEventType::MediaSeekTo && old.uuid.isEmpty()) || id.isEmpty())
			return {};
		OBSSourceAutoRelease source(MediaTarget::resolve({}, {id, 0, true}));
		if (!source)
			return {};
		next.sourceName = QString::fromUtf8(obs_source_get_name(source));
		next.data = MediaTarget::encode(id, old.positionMs);
		break;
	}
	case Family::Parameter: {
		const auto old = parameter(cue);
		const auto ids = QJsonDocument::fromJson(id.toUtf8()).array();
		if (!old || ids.size() != 2 || !ids[0].isString() || !ids[1].isString())
			return {};
		auto binding = old->binding;
		binding.sourceUuid = ids[0].toString();
		binding.filterUuid = ids[1].toString();
		if (binding.filterUuid.isEmpty() != old->binding.filterUuid.isEmpty() ||
		    SceneItemTarget::isExplicit(binding.sourceUuid) != (binding.domain == "transform"))
			return {};
		const auto spec = MacroParameter::describe(binding);
		if (!spec)
			return {};
		if (binding.type != MacroParameterType::Text) {
			auto fits = [&](double v) {
				return std::isfinite(v) && v >= spec->min && v <= spec->max;
			};
			if (!fits(old->value.toDouble()))
				return {};
			if (const auto ramp = MacroParameter::decodeRamp(cue.data.toString()); ramp && !fits(ramp->end))
				return {};
		}
		// Only rewrite the binding identity. Keep the exact original values,
		// curve, and any other existing payload metadata.
		auto payload = QJsonDocument::fromJson(cue.data.toString().toUtf8()).object();
		payload["sourceUuid"] = binding.sourceUuid;
		payload["filterUuid"] = binding.filterUuid;
		next.data = QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact));
		break;
	}
	default:
		return {};
	}
	return ObsExecutor::hasMissingTarget(next) ? std::nullopt : std::optional<TimelineEvent>(next);
}

// Single collection-wide inventory, shared with the Macro Strip catalog.
inline Choices choices(Family family, const QList<MacroParameter::Target> &targets)
{
	Choices result;
	if (family == Family::Scene) {
		obs_frontend_source_list scenes{};
		obs_frontend_get_scenes(&scenes);
		for (size_t i = 0; i < scenes.sources.num; ++i) {
			auto *scene = scenes.sources.array[i];
			if (scene && !obs_source_removed(scene))
				result.append(
					{QString::fromUtf8(obs_source_get_name(scene)), SceneTarget::encode(scene)});
		}
		obs_frontend_source_list_free(&scenes);
		return result;
	}
	for (const auto &target : targets) {
		const bool item = SceneItemTarget::isExplicit(target.sourceUuid);
		const bool filter = !target.filterUuid.isEmpty();
		if (family == Family::Visibility && item)
			result.append({target.label, target.sourceUuid});
		else if (family == Family::Filter && filter)
			result.append({target.label, FilterTarget::encode(target.sourceUuid, target.filterUuid)});
		else if (family == Family::Media && !item && !filter) {
			OBSSourceAutoRelease source(MediaTarget::resolve({}, {target.sourceUuid, 0, true}));
			if (source)
				result.append({target.label, target.sourceUuid});
		} else if (family == Family::Parameter)
			result.append({target.label, tuple({target.sourceUuid, target.filterUuid})});
	}
	return result;
}
} // namespace CueTargetRepair
