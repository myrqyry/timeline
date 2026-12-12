#include "native-action-api.h"
#include "macro-parameter.h"
#include "filter-target.h"
#include "scene-item-target.h"
#include "scene-target.h"
#include "media-action-target.h"
#include "morph-action-spec.h"
#include "production-morph.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <cmath>

namespace NativeActionApi {
namespace {
QJsonObject error(const char *reason)
{
	return {{"ok", false}, {"error", reason}};
}
QJsonObject value(const QJsonValue &result)
{
	return {{"ok", true}, {"value", result}};
}
// Reuse the live property schema and exact target resolution used by Macro Strip.
QJsonObject parameterAction(const QJsonObject &request, const QString &target, bool mixer)
{
	const auto action = request["action"].toString();
	const bool write = action.endsWith(".set");
	const bool describe = action.endsWith(".describe");
	MacroParameterBinding binding;
	if (target.startsWith("source:v1:")) {
		binding.sourceUuid = target.mid(10);
		if (binding.sourceUuid.isEmpty() || binding.sourceUuid.contains(':'))
			return error("invalid-target");
	} else if (!mixer) {
		FilterTarget::Selection selection;
		if (!FilterTarget::decode(target, selection))
			return error("invalid-target");
		binding.sourceUuid = selection.sourceUuid;
		binding.filterUuid = selection.filterUuid;
	} else {
		return error("invalid-target");
	}
	if (action == "property.list") {
		const auto offsetValue = request["offset"];
		const double offsetNumber = offsetValue.toDouble();
		if (!offsetValue.isUndefined() &&
		    (!offsetValue.isDouble() || !std::isfinite(offsetNumber) || offsetNumber < 0 ||
		     offsetNumber > 1000000 || offsetNumber != std::floor(offsetNumber)))
			return error("invalid-offset");
		OBSSourceAutoRelease source(binding.filterUuid.isEmpty()
						    ? obs_get_source_by_uuid(binding.sourceUuid.toUtf8().constData())
						    : FilterTarget::resolve(target));
		if (!source || obs_source_removed(source))
			return error("target-unavailable");
		const auto specs = MacroParameter::properties(binding);
		const qsizetype offset = qsizetype(offsetNumber);
		if (offset > specs.size())
			return error("invalid-offset");
		QJsonArray properties;
		qsizetype next = offset;
		for (; next < specs.size(); ++next) {
			const auto &spec = specs[next];
			if (!spec.domain.isEmpty() || spec.key.size() > 256 || spec.key.contains(QChar::Null))
				continue;
			const char *type = spec.type == MacroParameterType::Integer   ? "int"
					   : spec.type == MacroParameterType::Float   ? "float"
					   : spec.type == MacroParameterType::Boolean ? "bool"
										      : "text";
			auto candidate = properties;
			candidate.append(QJsonObject{{"key", spec.key},
						     {"type", type},
						     {"min", spec.min},
						     {"max", spec.max},
						     {"step", spec.step},
						     {"multiline", spec.multiline}});
			if (QJsonDocument(candidate).toJson(QJsonDocument::Compact).size() > 3500)
				break;
			properties = candidate;
		}
		return {{"ok", true},
			{"properties", properties},
			{"nextOffset", next < specs.size() ? QJsonValue(double(next)) : QJsonValue(QJsonValue::Null)}};
	}
	const auto key = request["key"].toString();
	if (key.isEmpty() || key.size() > 256 || key.contains(QChar::Null))
		return error("invalid-key");
	QString type = request["type"].toString();
	if (mixer) {
		binding.domain = "mixer";
		if (key == "mute") {
			binding.key = "timeline:mixer:mute";
			type = "bool";
		} else if (key == "volume") {
			binding.key = "timeline:mixer:volume";
			type = "float";
		} else {
			return error("unsupported-parameter");
		}
	} else {
		binding.key = key;
	}
	if (type == "int")
		binding.type = MacroParameterType::Integer;
	else if (type == "float")
		binding.type = MacroParameterType::Float;
	else if (type == "bool")
		binding.type = MacroParameterType::Boolean;
	else if (type == "text")
		binding.type = MacroParameterType::Text;
	else
		return error("invalid-type");

	const auto spec = MacroParameter::describe(binding);
	if (!spec)
		return error("unsupported-parameter");
	if (describe)
		return {{"ok", true},       {"type", type},       {"min", spec->min},
			{"max", spec->max}, {"step", spec->step}, {"multiline", spec->multiline}};

	if (binding.type == MacroParameterType::Text) {
		const auto requested = request["value"];
		if (write) {
			if (!requested.isString() || requested.toString().contains(QChar::Null) ||
			    requested.toString().toUtf8().size() > 512)
				return error("invalid-value");
			if (!MacroParameter::writeText(binding, requested.toString()))
				return error("write-rejected");
		}
		const auto observed = MacroParameter::readText(binding);
		if (!observed)
			return error("target-unavailable");
		if (observed->toUtf8().size() > 512)
			return error("value-too-large");
		if (write && *observed != requested.toString())
			return error("readback-mismatch");
		return value(*observed);
	}

	const bool boolean = binding.type == MacroParameterType::Boolean;
	const auto requested = request["value"];
	double expected = 0;
	if (write) {
		if (boolean ? !requested.isBool() : !requested.isDouble())
			return error("invalid-value");
		const double number = boolean ? (requested.toBool() ? 1.0 : 0.0) : requested.toDouble();
		if (!std::isfinite(number) || number < spec->min || number > spec->max ||
		    (binding.type == MacroParameterType::Integer && number != std::round(number)))
			return error("invalid-value");
		expected = spec->valueAt(spec->indexOf(number));
		if (!MacroParameter::write(binding, number))
			return error("write-rejected");
	}
	const auto observed = MacroParameter::read(binding);
	if (!observed)
		return error("target-unavailable");
	if (write && std::abs(*observed - expected) > spec->step * 0.01)
		return error("readback-mismatch");
	return boolean ? value(*observed != 0.0) : value(*observed);
}
} // namespace
QJsonObject dispatch(const QJsonObject &request, const QString &collection, ProductionMorph *morph)
{
	const auto action = request["action"].toString();
	if (action == "describe")
		return {{"ok", true},
			{"version", 1},
			{"actions",
			 QJsonArray{"scene-item.visibility.get", "scene-item.visibility.set", "transform.get",
				    "transform.set", "filter.enabled.get", "filter.enabled.set", "property.describe",
				    "property.get", "property.set", "property.list", "mixer.get", "mixer.set",
				    "scene.switch", "media.control", "morph.recall"}}};
	if (collection.isEmpty() || !request["collection"].isString() || request["collection"].toString() != collection)
		return error("collection-mismatch");
	const auto target = request["target"].toString();
	if (target.isEmpty() || target.size() > 256 || target.contains(QChar::Null))
		return error("invalid-target");
	if (action == "morph.recall") {
		if (!MorphActionSpec::valid(request))
			return error("invalid-morph-command");
		if (!morph || !morph->recall(request))
			return error("morph-unavailable-or-busy");
		return value("submitted");
	}
	if (action == "media.control") {
		if (!MediaActionSpec::valid(request))
			return error("invalid-media-command");
		OBSSourceAutoRelease source(MediaActionTarget::resolve(target));
		if (!source)
			return error("target-unavailable");
		const auto op = request["operation"].toString();
		if (op == "seek") {
			const auto duration = obs_source_media_get_duration(source);
			const auto ms = request["positionMs"].toInt();
			if (duration <= 0 || ms > duration)
				return error("seek-unavailable");
			obs_source_media_set_time(source, ms);
		} else if (op == "restart") {
			obs_source_media_restart(source);
		} else if (op == "stop") {
			obs_source_media_stop(source);
		} else {
			obs_source_media_play_pause(source, op == "pause");
		}
		// OBS media callbacks return void and may queue decoder work.
		// Admission is not completion or playback-state readback.
		return {{"ok", true}, {"value", "submitted"}};
	}
	if (action == "scene.switch") {
		if (obs_frontend_preview_program_mode_active())
			return error("studio-mode");
		if (!SceneTarget::valid(target))
			return error("invalid-target");
		OBSSourceAutoRelease scene(SceneTarget::resolve(target));
		if (!scene)
			return error("target-unavailable");
		obs_frontend_set_current_scene(scene);
		OBSSourceAutoRelease observed(obs_frontend_get_current_scene());
		if (!observed || SceneTarget::encode(observed) != target)
			return error("readback-mismatch");
		return value(target);
	}
	if (action == "property.describe" || action == "property.get" || action == "property.set" ||
	    action == "property.list")
		return parameterAction(request, target, false);
	if (action == "mixer.get" || action == "mixer.set")
		return parameterAction(request, target, true);
	if (action == "filter.enabled.get" || action == "filter.enabled.set") {
		if (!FilterTarget::isExplicit(target))
			return error("invalid-target");
		const bool write = action.endsWith(".set");
		if (write && !request["value"].isBool())
			return error("invalid-value");
		OBSSourceAutoRelease filter(FilterTarget::resolve(target));
		if (!filter)
			return error("target-unavailable");
		if (write)
			obs_source_set_enabled(filter, request["value"].toBool());
		const bool observed = obs_source_enabled(filter);
		if (write && observed != request["value"].toBool())
			return error("readback-mismatch");
		return value(observed);
	}
	if (!SceneItemTarget::isExplicit(target))
		return error("invalid-target");
	if (action == "scene-item.visibility.get" || action == "scene-item.visibility.set") {
		const bool write = action.endsWith(".set");
		if (write && !request["value"].isBool())
			return error("invalid-value");
		bool observed = false;
		const bool found = SceneItemTarget::withExact(target, [&](obs_sceneitem_t *item) {
			if (write)
				obs_sceneitem_set_visible(item, request["value"].toBool());
			observed = obs_sceneitem_visible(item);
		});
		if (!found)
			return error("target-unavailable");
		if (write && observed != request["value"].toBool())
			return error("readback-mismatch");
		return value(observed);
	}
	if (action == "transform.get" || action == "transform.set") {
		const auto key = request["key"].toString();
		MacroParameterBinding binding{target, {}, key, MacroParameterType::Float, "transform"};
		const auto spec = MacroParameter::describe(binding);
		if (!spec)
			return error("unsupported-parameter");
		const bool write = action.endsWith(".set");
		if (write) {
			const auto requested = request["value"];
			const double number = requested.toDouble();
			if (!requested.isDouble() || !std::isfinite(number) || number < spec->min || number > spec->max)
				return error("invalid-value");
			if (!MacroParameter::write(binding, number))
				return error("target-unavailable");
		}
		const auto observed = MacroParameter::read(binding);
		if (!observed)
			return error("target-unavailable");
		if (write &&
		    std::abs(*observed - spec->valueAt(spec->indexOf(request["value"].toDouble()))) > spec->step * 0.01)
			return error("readback-mismatch");
		return value(*observed);
	}
	return error("unknown-action");
}
} // namespace NativeActionApi
